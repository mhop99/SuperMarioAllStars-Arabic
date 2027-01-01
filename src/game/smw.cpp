#include "game/smw.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

// RAM (bank $7E) used here:
//   $0100      game mode ($14: a level being played)
//   $1A / $1C  layer 1's X / Y (the camera); $1E / $20 layer 2's
//   $5B        bit 0: a vertical level (layer 1)
//   $5D        the level's screens
//   $0FBE      Map16 pointers: each block's four tilemap entries, in bank $0D
//   $C800      the level's blocks (and $7FC800 their high bytes)
namespace {
constexpr uint16_t kMode = 0x0100, kCamX = 0x001a, kCamY = 0x001c, kLayout = 0x005b, kScreens = 0x005d;
constexpr uint16_t kMap16Ptr = 0x0fbe;
constexpr uint32_t kBlocksLo = 0xc800, kBlocksHi = 0x1c800;
constexpr int kLevelH = 27 * 16;  // a horizontal level's height (px)
constexpr int kHudRows = 37;      // the status bar's lines (IRQ at line 36, its scroll changed during line 37)
}  // namespace

namespace {
size_t fileOf(uint32_t snesAdr) { return ((snesAdr >> 16) & 0x7f) * 0x8000 + (snesAdr & 0x7fff); }
}  // namespace

// Sprites (the game's ranges, each relative to the camera, widened by the
// margin while a level is shown wide):
//  - level sprites are loaded from the column at $02:A7F6 (low) / $A7F9
//    (high) past the camera, by the scroll's direction ($55: 0 left, -$30;
//    2 right, +$120);
//  - SubOffscreen (banks 1-3: $01:AC11, $02:D007, $03:B83F; low bytes, then
//    high) erases a sprite past its limit, even entries the right one, odd
//    the left, four sets;
//  - GetDrawInfo (banks 1-3) draws a sprite only if its X is in [-$40, $140)
//    of the camera ($15C4): ADC #$0040 / CMP #$0180;
//  - FinishOAMWrite ($01:B7B3) gives each tile X bit 8 when it's off the 256
//    px, never hiding one sideways: a tile further out than the PPU can tell
//    apart (see onExec) is hidden.
SmwEngine::SmwEngine(Snes& snes) : snes_(snes) {
  findPlayerGfx();
  addTablePatch(0x02a7f6, 0x02a7f9, kLeftOut);  // spawn column, scrolling left
  addTablePatch(0x02a7f8, 0x02a7fb, kRight);    // ... right
  for (uint32_t t : {0x01ac11u, 0x02d007u, 0x03b83fu})
    for (int i = 0; i < 8; i++) addTablePatch(t + i, t + 8 + i, (i & 1) ? kLeftOut : kRight);
  for (uint32_t g : {0x01a37fu, 0x02d392u, 0x03b77au}) {
    addWordPatch(g + 7, kLeftIn);  // ADC #$0040: the left reach
    addWordPatch(g + 10, kBoth);   // CMP #$0180: both
  }
  // Boo rings ($02:FAD2): gone once their middle is past [-$80, $180) of the
  // camera; each Boo drawn ($02:FC9B) in [-$40, $140), its X bit 8 its own
  addWordPatch(0x02fad2 + 5, kLeftIn);
  addWordPatch(0x02fad2 + 8, kBoth);
  addWordPatch(0x02fc9b + 5, kSafeLeft);
  addWordPatch(0x02fc9b + 8, kSafeWidth, 0x40);
  // The brown swinging platform ($5F, $01:C9EC) carries Mario only while its
  // platform is in [-$10, $110) of the camera: ADC #$0010 / CMP #$0120 (one
  // swung into the margin let him through)
  addWordPatch(0x01c9f9 + 1, kLeftIn);
  addWordPatch(0x01c9fc + 1, kBoth);
  // The sprites loaded as a horizontal level starts ($02:ACA1): 32 columns
  // from the camera - $60 (SBC #$60 at $ACAC, CMP #$20 at $ACD3), short of
  // the left's widened column; from the margin's edge, as many more columns
  addBytePatch(0x02acac + 1, kByteLeft);
  addBytePatch(0x02acd3 + 1, kByteColumns);
  // Generators placing what they make just off the 256 px: the Bullet Bills,
  // Super Koopas and bubbles from the sides ($02:B0B5, B1F2, B239: the camera
  // + $FFE0 / $0110), dolphins, Eeries, the statue's flame
  // ($02:B06A: + $00FF, ADC #$FF / ADC #$00); see also onExec ($02:B14C)
  addTablePatch(0x02b1b8, 0x02b1ba, kLeftOut);
  addTablePatch(0x02b1b9, 0x02b1bb, kRight);
  addTablePatch(0x02b06d + 1, 0x02b073 + 1, kRight);
  addTablePatch(0x02b25e, 0x02b260, kRight);    // dolphins from the right ($02:B2B7, generator 5: + $0110)
  addTablePatch(0x02b25f, 0x02b261, kLeftOut);  // ... from the left (6: + $FFE0)
  addTablePatch(0x02b2d0, 0x02b2d2, kLeftOut);  // Eeries ($02:B309: + $FFF0)
  addTablePatch(0x02b2d1, 0x02b2d3, kRight);    // ... (+ $00FF)
}

void SmwEngine::addTablePatch(uint32_t lo, uint32_t hi, int per) {
  const std::vector<uint8_t>& rom = snes_.rom;
  const size_t a = fileOf(lo), b = fileOf(hi);
  if (b >= rom.size()) return;
  patches_.push_back({(uint32_t)a, (int16_t)(rom[a] | (rom[b] << 8)), (int16_t)per, false, (uint32_t)b, 0});
}

void SmwEngine::addBytePatch(uint32_t at, int per) {
  const std::vector<uint8_t>& rom = snes_.rom;
  const size_t a = fileOf(at);
  if (a >= rom.size()) return;
  patches_.push_back({(uint32_t)a, (int16_t)rom[a], (int16_t)per, false, kNoHigh, 0});
}

void SmwEngine::addWordPatch(uint32_t at, int per, int aux) {
  const std::vector<uint8_t>& rom = snes_.rom;
  const size_t a = fileOf(at);
  if (a + 1 >= rom.size()) return;
  patches_.push_back({(uint32_t)a, (int16_t)(rom[a] | (rom[a + 1] << 8)), (int16_t)per, true, 0, (int16_t)aux});
}

// (A vertical level's loader takes rows by the same table, $02:A7F6, from
// the camera's Y ($1C): widened by the side margins, its row came that much
// above or below the view, past SubOffscreen's vertical range, the sprite
// erased as it came and never loaded again: Vanilla Secret 1's Paratroopas,
// some never seen (user). There the game's own rows: the margins are at the
// sides only. The two patches the constructor adds first.)
void SmwEngine::applyRanges(int l, int r, bool vertical) {
  if (l == rangeL_ && r == rangeR_ && vertical == rangeV_) return;
  rangeL_ = l;
  rangeR_ = r;
  rangeV_ = vertical;
  std::vector<uint8_t>& rom = snes_.rom;
  const int split = 256 + r + std::max(0, 256 - l - r) / 2;  // (see Ppu: 9-bit X placed in [split - 512, split))
  for (size_t i = 0; i < patches_.size(); i++) {
    const RomPatch& p = patches_[i];
    int v;
    if (vertical && i < 2) {
      v = p.orig;  // (the loader's rows, see above)
    } else if (p.per == kSafeLeft) {
      v = std::max<int>(p.orig, std::min(p.orig + l, 512 - split));
    } else if (p.per == kSafeWidth) {
      const int left = std::max<int>(p.aux, std::min(p.aux + l, 512 - split));
      const int right = std::max<int>(p.orig - p.aux, std::min(p.orig - p.aux + r, split));
      v = left + right;
    } else if (p.per == kByteLeft) {
      v = std::min(p.orig + l, 0xff);
    } else if (p.per == kByteColumns) {
      v = p.orig + (l + r + 15) / 16;
    } else {
      v = p.orig + (p.per == kLeftOut ? -l : p.per == kLeftIn ? l : p.per == kRight ? r : l + r);
    }
    rom[p.at] = (uint8_t)(v & 0xff);
    if (p.hiAt != kNoHigh) rom[p.word ? p.at + 1 : p.hiAt] = (uint8_t)((v >> 8) & 0xff);
  }
}

const SmwEngine::Gate SmwEngine::kGates[] = {
    {0x02a1be, 0x171f, 0x1733, 1, 0},         // extended sprites (Mario's fireballs, ...)
    {0x029ead, 0x171f, 0x1733, 1, 0},         // ... more of them
    {0x029d0e, 0x171f, 0x1733, 3, 0x029d1d},  // ... and more (their sprite picked after the test)
    {0x028c7e, 0x1808, 0x18ea, 1, 0},         // minor extended sprites (brick pieces, ...)
    {0x028d0f, 0x1808, 0x18ea, 1, 0},
    {0x028fed, 0x1808, 0x18ea, 1, 0},
    {0x02b3d6, 0x179b, 0x17a3, 0, 0},         // cannons (Bullet Bills): fire on screen only
    {0x02b486, 0x179b, 0x17a3, 0, 0},         // ... torpedo launchers
    {0x019e6d, 0, 0, 2, 0},                   // a sprite's wings (Paratroopas, winged blocks)
    {0x02b98d, 2, 0, 0, 0},                   // a puff of smoke, made on screen only
    // a Chuck's baseball ($02:A271): BEQ to its drawing when on the 256 px,
    // else erased (moving away) or not drawn; its sprite at $0200 + $A153,X
    {0x02a27e, 0x171f, 0x1733, 3, 0x02a28c, 0x02a287},
    // a Volcano Lotus's pollen (extended sprite $0C, $02:9B51): erased off the 256 px
    {0x029b61, 0x171f, 0x1733, 1, 0},
    // minor extended sprites erased off the 256 px: air bubbles (7, $02:8D4F; their
    // sprite at $8D9B, its X from the low byte, see kLowSites) and fire specks (4, $02:8F2F)
    {0x028d59, 0x1808, 0x18ea, 0, 0},
    {0x028f39, 0x1808, 0x18ea, 3, 0x028f56},
};

// Sprites drawn from an X's low byte alone (see LowDraw), where their screen
// X has just been worked out: the low byte in A, X the object's slot, Y its
// first sprite. Smoke ($02:96E3 a puff, $9797 a hit's star, $9927 skid dust;
// each type's two ways, the $0200 table's and a boss room's $0300 one's), a
// block's coin ($02:99F1, its sprites $0200 + $99E9,X) and sparkles (minor
// extended sprites 2 and 5, $02:8ED2: a star's round the player, a coin's
// glitter; their X's high byte, $18EA, never written for them). The test
// past (CMP / BCS to the erase, off the 256 px's edge) let through on the
// wide view, and the erase taken past it, with Widescreen Enemies (as kGates).
namespace {
enum LowKind : uint8_t { kLowSmoke, kLowCoin, kLowSparkle, kLowMinorHi };
struct LowSite {
  uint32_t pc;
  LowKind kind;
  uint16_t table;
  uint8_t n;
  uint16_t passPc, erasePc;  // (0: no test here, the sprite's written)
};
const LowSite kLowSites[] = {
    {0x02970a, kLowSmoke, 0x0300, 1, 0x970e, 0x96df}, {0x029753, kLowSmoke, 0x0200, 1, 0x9757, 0x9793},
    {0x0297ba, kLowSmoke, 0x0200, 4, 0x97be, 0x9793}, {0x029840, kLowSmoke, 0x0300, 4, 0x9844, 0x98be},
    {0x029975, kLowSmoke, 0x0200, 1, 0, 0},           {0x0299a8, kLowSmoke, 0x0300, 1, 0, 0},
    {0x029a2f, kLowCoin, 0x0200, 2, 0x9a33, 0x99e3},  {0x028eea, kLowSparkle, 0x0200, 1, 0x8eee, 0x8ed7},
    // a hatched egg's shell pieces (minor extended sprite 3, $02:8E7E; its X's high byte not written either)
    {0x028eaa, kLowSparkle, 0x0200, 1, 0x8eae, 0x8ed7},
    // an air bubble (minor extended sprite 7, $02:8D4F): its X's high byte kept, $18EA; drawn
    // from the low byte with a wobble added
    {0x028d97, kLowMinorHi, 0x0200, 1, 0x8d9b, 0x8d62},
    // a sleeping sprite's Z (minor extended sprites 6, 8, 9, $02:8DDB; made at
    // $02:C108 with the low byte alone): kept from 8 to $FB on the 256 px
    {0x028e29, kLowSparkle, 0x0200, 1, 0x8e31, 0x8e76},
};
// (the sprite table sent in the vblank, $00:8449-8469: see pipeRimsSend)
constexpr uint32_t kOamSend = 0x008449, kOamSent = 0x00846a;
// (the screen X with this low byte nearest to an object's whole X's)
int nearestRel(int low, int want) {
  int rel = low;
  while (want - rel > 128) rel += 256;
  while (rel - want > 128) rel -= 256;
  return rel;
}
}  // namespace

void SmwEngine::onLowWrite(uint32_t adr, uint8_t v, uint32_t pc) {
  const bool smoke = adr >= 0x7e17c8 && adr <= 0x7e17cb;
  const int slot = (int)(adr - (smoke ? 0x7e17c8 : 0x7e1808));
  if (slot < 0 || slot > (smoke ? 3 : 11)) return;
  // The whole X with this low byte nearest to what it was made from: a
  // coin's glitter its coin's (X its slot, $02:9AF6), a glitter's sparkle
  // its glitter's ($02:990F, $1698 its slot), a cannon's puff as it fires
  // its cannon's ($02:B513, $15E9 its slot: one in the margin had its puff
  // drawn a screen away, on the 256 px); else the sprite in X, the player,
  // the block hit, the extended sprite in X; else the 256 px's.
  const CpuRegs& r = snes_.cpu.r;
  const int x = r.x & 0xff;
  auto near = [&](int lo) { return std::abs((int)(int8_t)(uint8_t)(v - lo)) < 48; };
  int ref = ram16(kCamX) + 128;
  const int g = ram(0x1698);
  // (moved by its speed, $02:B5C8 with X its slot + 12: from where it was)
  // (a hatched egg's shell pieces, $01:F7FF: the egg's slot pushed at $F7DA)
  const int egg = ram((uint16_t)((r.sp + 1) & 0x1fff));
  if (!smoke && pc == 0x02b5e8 && (minorKnown_ & (1 << slot))) ref = minorX_[slot];
  else if (!smoke && pc == 0x01f7ff && egg < 12) ref = ram(0x00e4 + egg) | ram(0x14e0 + egg) << 8;
  else if (pc == 0x029af6 && x < 4) ref = ram(0x17e0 + x) | ram(0x17ec + x) << 8;
  else if (pc == 0x02990f && g < 4 && (smokeKnown_ & (1 << g))) ref = smokeX_[g];
  else if (pc == 0x02b513 && ram(0x15e9) < 8) ref = ram(0x179b + ram(0x15e9)) | ram(0x17a3 + ram(0x15e9)) << 8;
  else if (x < 12 && ram(0x14c8 + x) && near(ram(0x00e4 + x))) ref = ram(0x00e4 + x) | ram(0x14e0 + x) << 8;
  else if (near(ram(0x0094))) ref = ram16(0x0094);
  else if (near(ram(0x009a))) ref = ram16(0x009a);
  else if (x < 10 && ram(0x170b + x) && near(ram(0x171f + x))) ref = ram(0x171f + x) | ram(0x1733 + x) << 8;
  const int whole = (ref & ~0xff) + nearestRel(v, ref & 0xff);
  if (smoke) {
    smokeX_[slot] = whole;
    smokeKnown_ |= (uint8_t)(1 << slot);
  } else {
    minorX_[slot] = whole;
    minorKnown_ |= (uint16_t)(1 << slot);
  }
}

bool SmwEngine::onLowSite(uint32_t pc) {
  if (!(extL_ | extR_) || ram(kMode) != 0x14) return false;
  CpuRegs& r = snes_.cpu.r;
  if (!r.mf || !r.xf) return false;
  const int x = r.x & 0xff, low = r.a & 0xff;
  for (const LowSite& s : kLowSites) {
    if (pc != s.pc) continue;
    int rel = low, first;
    if (s.kind == kLowCoin) {
      if (x > 3) return false;
      // (Y: its layer's camera, $1A or $1E)
      rel = (int16_t)(uint16_t)((ram(0x17e0 + x) | ram(0x17ec + x) << 8) - ram16(0x001a + (r.y & 0xff)));
      const size_t f = fileOf(0x0299e9) + x;
      if (f >= snes_.rom.size()) return false;
      first = snes_.rom[f] >> 2;
    } else {
      // (as the 256 px has it when not known)
      if (s.kind == kLowSmoke && x < 4 && (smokeKnown_ & (1 << x))) rel = nearestRel(low, smokeX_[x] - ram16(kCamX));
      if (s.kind == kLowSparkle && x < 12 && (minorKnown_ & (1 << x))) rel = nearestRel(low, minorX_[x] - ram16(kCamX));
      if (s.kind == kLowMinorHi && x < 12) rel = nearestRel(low, (ram(0x1808 + x) | ram(0x18ea + x) << 8) - ram16(kCamX));
      first = (s.table == 0x0300 ? 64 : 0) + ((r.y & 0xff) >> 2);
    }
    if (lowN_ < kMaxLowDraws) lowDraws_[lowN_++] = {(int16_t)rel, (uint8_t)first, s.n};
    if (!s.passPc || !active_) return false;
    const bool onView = rel >= -extL_ - 16 && rel < 256 + extR_;
    if (onView && rel >= 0 && rel < 256 && low < (s.kind == kLowCoin ? 0xf8 : 0xf0)) return false;  // (as it was)
    r.pc = onView ? s.passPc : s.erasePc;
    return true;
  }
  return false;
}

void SmwEngine::lowPack() {
  uint8_t* w = snes_.wram;
  for (int i = 0; i < lowN_; i++) {
    const LowDraw& d = lowDraws_[i];
    for (int k = 0; k < d.n && d.entry + k < 128; k++) {
      const int e = d.entry + k, a = 0x0200 + e * 4;
      if (w[a + 1] == 0xf0) continue;
      const int rel = d.rel + (int8_t)(uint8_t)(w[a] - (d.rel & 0xff));
      if (rel < 0 || rel >= 256) hiBit_[e] = true;
    }
  }
  lowN_ = 0;
}

// Behaviour the game keeps to sprites on the screen: $15A0 (set by
// GetDrawInfo: X's high byte off the camera's, so the 256 px) read as
// "off screen" by these, a sprite in the margin left out (Mario touching it
// ($01:A7F0, co-op's other brother in the margin), the Chucks' throws and
// the like, sparks and smoke made, the "is it off screen" helpers of banks
// 1-3: $01:80CB, $02:849F, $02:D0C9, $03:B8FB). Read here as off the wide
// view. (The reads that give a tile its X bit 8, $01:9DCC, $9F51, $BF0F,
// and the one that leaves out a tile written to a fixed sprite, $01:E95E,
// keep the flag.)
const SmwEngine::OffRead SmwEngine::kOffReads[] = {
    {0x00faaa, 0, true},  {0x0180cb, 0, false}, {0x018f07, 0, false}, {0x0199a6, 0, false}, {0x01a7f0, 1, false},
    {0x01aec8, 0, false}, {0x01bc5a, 0, false}, {0x01bddb, 0, false}, {0x01be8d, 1, false}, {0x01d015, 0, false},
    {0x01e2ec, 0, false}, {0x01f3fe, 0, false}, {0x02849f, 0, false}, {0x02c0dc, 0, false}, {0x02c27b, 0, false},
    {0x02cf5c, 1, false}, {0x02d0c9, 0, false}, {0x02da9d, 1, false}, {0x02dd57, 0, false}, {0x02ded6, 0, false},
    {0x02e079, 0, false}, {0x02e1b1, 0, false}, {0x02e459, 2, false}, {0x02e6c2, 0, false}, {0x02e87a, 1, false},
    {0x0388e4, 0, false}, {0x039f57, 0, false}, {0x03b0e6, 0, true},  {0x03b8fb, 0, false}, {0x03c44e, 0, false},
};

// A sprite's "the player's near" tests by the low byte of his distance alone
// (SubHorzPos's $0F: LDA $0F / CLC / ADC #a / CMP #b, inside when under b):
// right on the 256 px, where the two are never 256 apart, but a sprite in
// the margins, awake there (see kOffReads), took a player some 256 px away
// as beside it (the Thwomps ahead came down a screen early). For a sprite
// off the 4:3 screen the whole distance decides: outside the window, the
// test left with the carry set as the CMP would. One on the 4:3 screen is
// left to the game's own test.
static const uint32_t kNearTests[] = {0x018ed3, 0x01a7fa, 0x01aed7, 0x01aee5, 0x01be33, 0x01d208, 0x01e2e3,
                                      0x01f771, 0x01f903, 0x01f914, 0x02c363, 0x02c609, 0x02e146, 0x02e450,
                                      0x02e882, 0x02e975, 0x0388ec, 0x039251, 0x039491, 0x039f62};

bool SmwEngine::onNearTest(uint32_t pc) {
  CpuRegs& r = snes_.cpu.r;
  if (!r.mf || !r.xf) return false;
  const int i = r.x & 0xff;
  if (i >= 12) return false;
  const int sx = ram(0x00e4 + i) | ram(0x14e0 + i) << 8;
  const int rel = (int16_t)(uint16_t)(sx - ram16(kCamX));
  if (rel >= -16 && rel < 256) return false;  // (on the 4:3 screen: as the game has it)
  // (the player's X as the helper took it: bank 1's from $D1, the others' $94)
  const int px = (pc >> 16) == 1 ? ram16(0x00d1) : ram16(0x0094);
  const int d = (int16_t)(uint16_t)(px - sx) + snes_.peek(pc + 4);
  if (d >= 0 && d < 256) return false;  // (the low byte tells the truth)
  r.a = (uint16_t)((r.a & 0xff00) | (d & 0xff));
  r.c = true;
  r.pc = (uint16_t)(r.pc + 7);
  return true;
}

bool SmwEngine::onOffRead(const OffRead& o) {
  CpuRegs& r = snes_.cpu.r;
  if (!r.mf || !r.xf) return false;  // (as the game reads it: 8-bit)
  const int i = (o.byY ? r.y : r.x) & 0xff;
  if (i >= 12) return false;
  const int rel = (int16_t)(uint16_t)((ram(0x00e4 + i) | ram(0x14e0 + i) << 8) - ram16(kCamX));
  const uint8_t off = rel < -extL_ || rel >= 256 + extR_ ? 1 : 0;
  uint8_t v;
  if (o.op == 2) {
    r.y = (uint16_t)((r.y & 0xff00) | off);
    v = off;
  } else {
    v = (uint8_t)(o.op == 1 ? (r.a & 0xff) | off : off);
    r.a = (uint16_t)((r.a & 0xff00) | v);
  }
  r.z = v == 0;
  r.n = (v & 0x80) != 0;
  r.pc = (uint16_t)(r.pc + 3);
  return true;
}

void SmwEngine::markExec() {
  for (const OffRead& o : kOffReads) snes_.markExec(o.pc, true);
  for (uint32_t pc : kNearTests) snes_.markExec(pc, true);
  snes_.markExec(0x02cf7b, true);  // (a wall springboard's contact: see onExec)
  coopMarkExec();
  snes_.markExec(0x01b80b, true);
  snes_.markExec(0x01c955, true);  // (the swinging platform's own copy of it: see onExec)
  snes_.markExec(0x008494, true);  // (the sprite table packed: the X bits set)
  snes_.markExec(0x02b14c, true);  // (Bullet Bills from round the screen)
  snes_.markExec(0x02a800, true);  // (the sprite loader's idle frames: see spawnRetry)
  snes_.markExec(0x02a936, true);  // (a level sprite turned away: see spawnRefused)
  snes_.markExec(0x02a8e4, true);  // (a level sprite about to be given a slot: see spawnHold)
  snes_.markExec(0x02a928, true);  // (the goal tape taking a live sprite's slot: see goalTapeSlot)
  for (uint32_t pc : {0x02a971u, 0x02aca1u, 0x02ace0u, 0x0180acu}) snes_.markExec(pc, true);  // (a level sprite in its slot: see earlyLoad)
  snes_.markExec(0x02af33, true);  // (the rotating platforms' group loaded: see groupSlots)
  snes_.markExec(0x02af9d, true);  // (the eeries' group)
  snes_.markExec(0x02f011, true);  // (a Wiggler's path buffer picked: see kSpares)
  snes_.markExec(0x05d8b5, true);  // (the map's level picked: see requestWarp)
  snes_.markExec(0x00a1a3, true);  // (a file's progress loaded: see warpFill)
  snes_.markExec(0x008374, true);  // (the IRQ handler: at the console's speed, see onExec)
  snes_.markExec(0x0083b2, true);
  snes_.markExec(0x05d7d2, true);  // (a pipe's or door's exit: its level's high bit, see there)
  snes_.markExec(0x00f5b7, true);  // (the player hurt: see applyCheats)
  for (uint32_t pc : {0x019775u, 0x01bf27u, 0x02f552u}) snes_.markExec(pc, true);  // (see kYoung)
  for (const Gate& g : kGates) {
    snes_.markExec(g.pc, true);
    if (g.deferPc) snes_.markExec(g.deferPc, true);
  }
  for (const LowSite& s : kLowSites) snes_.markExec(s.pc, true);
  snes_.markExec(kOamSend, true);  // (the sprite table sent: see pipeRimsSend)
  snes_.markExec(kOamSent, true);
  snes_.markExec(0x01a3f4, true);  // (a tile above or below the screen: see onExec)
  snes_.markExec(0x0199ab, true);  // (a shell against a block's side: see onExec)
  snes_.markExec(0x02c288, true);  // (a charging Chuck against one)
  for (uint32_t p : {0x02df83u, 0x02bb5cu, 0x01b178u}) snes_.markExec(p, true);  // (see onExec)
  snes_.markExec(0x01a406, true);
  snes_.markExec(0x02b1a2, true);  // (the jumping fish generator: see onExec)
  snes_.markExec(0x01f433, true);  // (Yoshi's tongue: see onExec)
  snes_.markExec(0x0cd433, true);  // (a castle's rubble past the right edge: see onExec)
}

bool SmwEngine::onGate(const Gate& g) {
  CpuRegs& r = snes_.cpu.r;
  if ((r.a & 0xff) == 0) return false;  // (on the 256 px: as it was)
  const int i = r.x & 0xff;
  int x;
  if (g.lo == 0 || g.lo == 2) {
    // (A: the screen X's high byte, the low byte's borrow taken)
    const int low = g.lo == 0 ? snes_.wram[0x0300 + (r.y & 0xff)] : (snes_.wram[(r.dp + 2) & 0x1fff] - ram(kCamX)) & 0xff;
    x = (int8_t)(r.a & 0xff) * 256 + low;
  } else {
    x = (int16_t)(uint16_t)((snes_.wram[g.lo + i] | (snes_.wram[g.hi + i] << 8)) - ram16(kCamX));
  }
  if (x < -extL_ - 16 || x >= 256 + extR_) return false;  // (past the wide view: off screen, as the game has it)
  if (g.oam == 1) hiBit_[(r.y & 0xff) >> 2] = true;
  else if (g.oam == 2) hiBit_[64 + ((r.y & 0xff) >> 2)] = true;
  else if (g.oam == 3) deferGate_ = (int)(&g - kGates);
  const int gi = (int)(&g - kGates);
  if (gi < kMaxGates) gatePass_[gi]++;
  r.pc = (uint16_t)(g.passPc ? g.passPc : g.pc + 2);  // (the branch not taken, or its target for a BEQ)
  return true;
}

bool SmwEngine::onExec(uint32_t pc) {
  if (pc == 0x0cd433) {
    // A castle's end (see frameStart), the rubble flying off ($0C:D429: X
    // $0B50,Y, a byte; below $50 it's come round, past the 256 px, and not
    // drawn, BCC): gone in mid-air at that edge. Drawn there.
    CpuRegs& r = snes_.cpu.r;
    if (!castle_ || extR_ <= 0 || (r.a & 0xff) >= 0x50) return false;
    hiBit_[(r.x >> 2) & 127] = true;
    r.pc = 0xd435;
    return true;
  }
  if (pc == 0x01a3f4 || pc == 0x01a406) {
    // A 2-tile sprite's tile above or below the screen ($01:A3DF, by $186C:
    // a Koopa's or Paratroopa's): hidden as X $180, past the 256 px's right
    // edge. A vertical level's view kept inside it, one margin wider than
    // 112 (see frameStart), shows X $180: its left one as -128 (see Ppu:
    // 9-bit X past the split), its right as 384; the tile showed there, its
    // Y come round (a red Paratroopa above the view, at its bottom, in the
    // rock). Its Y the table's empty too, $F0.
    if (active_ && (extL_ > 112 || extR_ > 112)) snes_.wram[0x0301 + snes_.cpu.r.x + (pc == 0x01a406 ? 4 : 0)] = 0xf0;
    return false;
  }
  if (pc == 0x008494) {
    lowPack();
    for (int i = 0; i < 128; i++)
      if (hiBit_[i]) snes_.wram[0x0420 + i] |= 1, hiBit_[i] = false;
    if (active_) hideWrapped();
    if (lavaBoss_ && extL_ + extR_ > 0) lavaRow();
    if (castle_ && extL_ > 0) castleTools();
    extraPack();
    firePack();
    pipeRimsPack();
    coopPack();
    return false;
  }
  if (pc == 0x0180af || pc == 0x0180b2) {
    extraTurn(pc == 0x0180af);  // (a sprite's turn: see kSpares)
    if (pc == 0x0180b2) earlyTurn(false);  // (... one the wide view has up early: see earlyLoad)
  }
  if (pc == 0x0180ac) earlyTurn(true);  // (before its timers count, $01:80D2)
  if (pc == 0x02aca1 || pc == 0x02ace0) levelScan_ = pc == 0x02aca1;  // (a level's start: all in reach loaded, as on the console)
  if (pc == 0x02a971) earlyLoad();
  if (pc == 0x0180af) {
    // (its OAM entries' start, as the game gave it: see hideWrapped)
    const int x = snes_.cpu.r.x & 0xff;
    if (x < 12) turnOam_[x] = snes_.wram[0x15ea + x], turnSeen_ |= (uint16_t)(1u << x);
  }
  if ((pc == 0x019775 || pc == 0x01bf27 || pc == 0x02f552) && spareOwned_ && spareYoung(pc)) return true;
  if (pc == 0x02f011) {
    // (TXA / AND #$03 / TAY: a Wiggler in a spare slot, see spareWigglerBuffer)
    CpuRegs& r = snes_.cpu.r;
    if (r.mf && r.xf && spareHeld(r.x & 0xff) && ram(0x009e + (r.x & 0xff)) == 0x86) {
      const int b = spareWigglerBuffer(r.x & 0xff);
      r.a = (uint16_t)((r.a & 0xff00) | b);
      r.y = (uint16_t)b;
      r.z = false;
      r.n = false;
      r.pc = 0xf015;
      return true;
    }
  }
  // The IRQ handler (the status bar's split, a boss's mode 7 lines) at the
  // console's own speed: it waits for a horizontal blank and then counts a
  // delay loop ($00:843B) to change the scroll in line 37, after the status
  // bar's last line; the CPU at twice its speed (co-op, the wide view's
  // enemies: see SmasGame::beforeFrame) changed it a line early, in line
  // 37's picture, and the reserve item box lost its bottom edge. All its
  // ways out go by $00:83B2.
  if (pc == 0x008374) {
    irqFast_ = snes_.cpuFast();
    snes_.setCpuFast(false);
    return false;
  }
  if (pc == 0x0083b2) {
    if (irqFast_) snes_.setCpuFast(true);
    irqFast_ = false;
    return false;
  }
  if (pc == 0x00a1a3 && warpTl_ >= 0 && !warpArmed_) {
    warpFill();  // (the file's progress just copied in, $00:A195; the map's paths drawn from it next)
    return false;
  }
  if (pc == 0x05d8b5 && (warpArmed_ || warpHold_ >= 0)) {
    // (the level entered from the map, $141A 0 ($05:D7AB; a door's exit,
    // $141A on, takes the other way, both joining at $D8B7): $13BF the
    // tile's translevel, $0E the level's low byte, $00-$24 itself, the rest
    // $24 less, $17BB too; STA $0F here, 1 on a submap. The level select's
    // instead, as if from its own tile; and so again until the map's back: a
    // castle's or ghost house's front scene reloads it from the tile.)
    const int tl = warpArmed_ ? warpTl_ : warpHold_;
    warpHold_ = tl;
    uint8_t* w = snes_.wram;
    w[0x13bf] = (uint8_t)tl;
    w[0x0e] = w[0x17bb] = (uint8_t)(tl < 0x25 ? tl : tl - 0x24);
    CpuRegs& r = snes_.cpu.r;
    r.a = (uint16_t)((r.a & 0xff00) | (tl < 0x25 ? 0 : 1));
    warpArmed_ = false;
    warpTl_ = -1;
    return false;
  }
  if (pc == 0x05d7d2) {
    // (an exit inside the level, a pipe or door, $05:D7B3: the room's high bit
    // ($0F) from the submap the player is on, $1F11. Picked from the level
    // select, he's still on the map he was on (Yoshi's Island's): Donut
    // Plains 2's pipe went to $1E9, a ghost house's room, not $0E9. The
    // level's own instead, from its translevel $13BF as the pick sets it at
    // $05:D8B5 (the main map's $00-$24, a submap's the rest: the same as the
    // game's own wherever the player came in from his map; and so in a state
    // saved before this, the level select's pick not in it).)
    CpuRegs& r = snes_.cpu.r;
    r.a = (uint16_t)((r.a & 0xff00) | (ram(0x13bf) < 0x25 ? 0 : 1));
    return false;
  }
  if (pc == 0x00f5b7 && (cheats_ & 4) && ram(kMode) == 0x14) {
    snes_.cpu.r.pc = 0xf628;  // (Invincibility: unhurt, the hurt routine's RTL; its kills, pits and lava, still kill)
    return true;
  }
  if (pc >= 0x009e00 && pc < 0x009ea0 && titleExec(pc)) return true;
  if (pc >= 0x028d97 && pc <= 0x029a2f && onLowSite(pc)) return true;  // (see kLowSites)
  if (pc == kOamSend || pc == kOamSent) {
    pipeRimsSend(pc == kOamSent);
    if (pc == kOamSent && hallBoss_ && extL_ + extR_ > 0) hallWall();  // (the PPU's table, the game's sent)
    if (pc == kOamSent) snes_.ppu.wideObjCount = 0;
    if (pc == kOamSent && roofBoss_ && extL_ + extR_ > 0) bowserRoof();
    return false;
  }
  if ((pc == 0x00e9a1 || pc == 0x00e9b1 || pc == 0x00e9c5) && !coop_ && active_ && ram(kMode) == 0x14 &&
      !(ram(kLayout) & 1) && !ram(0x1411))
    return wideEdges(pc);  // (a room the camera doesn't scroll in: Mario to the wide view's edges)
  if (coop_ && coopExec(pc)) return true;
  if (!active_) return false;
  for (const OffRead& o : kOffReads)
    if (pc == o.pc) return onOffRead(o);
  if (pc == 0x02b1a2) {
    // The jumping fish generator ($02:B15B, level $02D): a fish from the
    // screen's bottom 16-40 px in from a side of the 256 px, leaping inward.
    // On the wide view that was in the middle of the picture, out of nowhere
    // (user): as far in from the view's sides instead.
    const CpuRegs& r = snes_.cpu.r;
    const int i = r.x & 0xff;
    if (!active_ || extL_ + extR_ == 0 || i >= 12) return false;
    const int x = ram(0x00e4 + i) | ram(0x14e0 + i) << 8;
    const int rel = (int16_t)(uint16_t)(x - ram16(kCamX));
    const int nx = (x + (rel < 128 ? -extL_ : extR_)) & 0xffff;
    snes_.wram[0x00e4 + i] = (uint8_t)nx;
    snes_.wram[0x14e0 + i] = (uint8_t)(nx >> 8);
    return false;
  }
  if (pc == 0x01f433) {
    // Yoshi's tongue ($01:F3FE): five tiles from his mouth, each X the low
    // byte alone and its X bit 8 written 0, the row ended where a tile's X
    // carries past the 256 px. A Yoshi in the margin (awake there: see
    // kOffReads; co-op, his rider at the view's side) had his tongue 256 px
    // to the side, in the air by the other brother (user). On the wide view
    // the tiles are placed here from his whole X, to the view's edges.
    CpuRegs& r = snes_.cpu.r;
    const int i = r.x & 0xff;
    if (!active_ || extL_ + extR_ == 0 || !r.mf || !r.xf || i >= 12) return false;
    uint8_t* w = snes_.wram;
    const int left = ram(0x157c + i) & 1;
    const int mouth = (int16_t)(uint16_t)((ram(0x00e4 + i) | ram(0x14e0 + i) << 8) - ram16(kCamX)) +
                      (int8_t)w[(r.dp + 0x0d) & 0x1fff];
    const int step = left ? -(ram(0x151c + i) >> 2) : ram(0x151c + i) >> 2;
    const uint8_t y = w[(r.dp + 0x01) & 0x1fff];
    const uint8_t attr = (uint8_t)((left ? 0x09 : 0x49) | ram(0x0064));
    int k = 0;
    for (; k < 5; k++) {
      const int x = mouth + k * step, e = 3 + k;
      if (x < -extL_ - 8 || x >= 256 + extR_) break;
      w[0x0200 + 4 * e] = (uint8_t)x;
      w[0x0201 + 4 * e] = y;
      w[0x0202 + 4 * e] = k < 4 ? 0x76 : 0x66;
      w[0x0203 + 4 * e] = attr;
      w[0x0420 + e] = (uint8_t)((x >> 8) & 1);
    }
    // (its scratch as it leaves it)
    w[(r.dp + 0x00) & 0x1fff] = (uint8_t)(mouth + k * step);
    w[(r.dp + 0x05) & 0x1fff] = (uint8_t)step;
    w[(r.dp + 0x06) & 0x1fff] = (uint8_t)(4 - k);
    w[(r.dp + 0x07) & 0x1fff] = (uint8_t)ram(0x157c + i);
    r.pc = 0xf4b1;  // (its RTS)
    return true;
  }
  if ((pc == 0x02df83 || pc == 0x02bb5c || pc == 0x01b178) && extL_ + extR_ > 0) {
    // Things kept to the 256 px by their X's high byte against the camera's
    // (A: the difference, the low bytes' borrow taken; BNE past them):
    // $02:DF83, a Sumo Bro's lightning's flames (cluster sprites 6, slot Y)
    // made only there; $02:BB5C, Yoshi's extra tile ($02:BB23, its X's low
    // byte in its sprite, Y) not drawn; $01:B178, a sprite's glitter ($01:B14E,
    // its X's low byte at $02) not made. On the wide view instead.
    CpuRegs& r = snes_.cpu.r;
    if (!r.mf || !r.xf || (r.a & 0xff) == 0) return false;
    const int y = r.y & 0xff;
    int rel;
    if (pc == 0x02df83) {
      if (y >= 20) return false;
      rel = (int16_t)(uint16_t)((ram(0x1e16 + y) | ram(0x1e3e + y) << 8) - ram16(kCamX));
    } else {
      const int low = pc == 0x02bb5c ? snes_.wram[0x0200 + y] : (ram(0x0002) - ram(kCamX)) & 0xff;
      rel = (int8_t)(r.a & 0xff) * 256 + low;
    }
    if (rel < -extL_ - 16 || rel >= 256 + extR_) return false;  // (past the wide view: as it was)
    if (pc == 0x02bb5c) hiBit_[y >> 2] = true;
    r.pc = (uint16_t)((pc & 0xffff) + 2);
    return true;
  }
  if (pc == 0x02c288 && extL_ + extR_ > 0) {
    // (the same band for a Chuck charging into a turn or throw block's side,
    // $02:C274: smashed only from 8 to 236 on the 256 px; the wide view's
    // edges instead)
    CpuRegs& r = snes_.cpu.r;
    if (!r.mf || !r.xf) return false;
    const int i = r.x & 0xff;
    if (i >= 12) return false;
    const int rel = (int16_t)(uint16_t)((ram(0x00e4 + i) | ram(0x14e0 + i) << 8) - ram16(kCamX));
    r.pc = rel >= -extL_ + 8 && rel < 256 + extR_ - 20 ? 0xc294 : 0xc2e4;
    return true;
  }
  if (pc == 0x0199ab && extL_ + extR_ > 0) {
    // A thrown sprite (a shell) against a block's side ($01:999E): the block
    // hit only away from the screen's edges, by its X's low byte (LDA $E4,X /
    // SBC $1A / ADC #$14 / CMP #$1C: on the 256 px from 8 to 236). With the
    // wide view those bands sat inside it, round the 4:3 edges, where a shell
    // went through a ? block or turn block doing nothing. The wide view's
    // own edges instead.
    CpuRegs& r = snes_.cpu.r;
    if (!r.mf || !r.xf) return false;
    const int i = r.x & 0xff;
    if (i >= 12) return false;
    const int rel = (int16_t)(uint16_t)((ram(0x00e4 + i) | ram(0x14e0 + i) << 8) - ram16(kCamX));
    r.pc = rel >= -extL_ + 8 && rel < 256 + extR_ - 20 ? 0x99b7 : 0x99d2;
    return true;
  }
  if (pc == 0x02cf7b && extL_ + extR_ > 0) {
    // A wall springboard's piece against the player ($02:CF52): by their
    // screen X's low bytes, the player's on the 256 px ($7F 0). A board in a
    // margin, drawn and awake there, took a player a screen's width from it
    // as on it: he bounced on nothing (a vertical level's left half in view
    // beside the right one). A piece off the 256 px: no contact (its RTS).
    const int i = ram(0x15e9);
    if (i < 12) {
      const int rel = (int16_t)(uint16_t)((ram(0x00e4 + i) | ram(0x14e0 + i) << 8) - ram16(kCamX));
      const int x = rel + (int8_t)ram(0x0008);
      if (x < 0 || x >= 256) {
        snes_.cpu.r.pc = 0xcffd;
        return true;
      }
    }
    return false;
  }
  if (pc >= 0x018ed3 && pc <= 0x039f62 && extL_ + extR_ > 0)
    for (uint32_t t : kNearTests)
      if (pc == t) return onNearTest(pc);
  if (pc == 0x02b14c) {
    // The Bullet Bills from round the screen ($02:B115): entry X ($0D) at the
    // camera + $B0FA,X / $B103,X, the 256 px's edges and corners: those at
    // the side edges moved out by the margin, the corners' (diagonal) along
    // their line
    const CpuRegs& r = snes_.cpu.r;
    const int e = r.x & 0xff, slot = r.y & 0xff;
    const std::vector<uint8_t>& rom = snes_.rom;
    const size_t tx = fileOf(0x02b0fa) + e, ty = fileOf(0x02b103) + e;
    if (e < 9 && slot < 12 && ty < rom.size()) {
      const int dx = rom[tx] == 0x00 ? -extL_ : rom[tx] == 0xf0 ? extR_ : 0;
      const int dy = !dx ? 0 : rom[ty] == 0x00 ? -std::abs(dx) : rom[ty] == 0xe0 ? std::abs(dx) : 0;
      uint8_t* w = snes_.wram;
      const int x = (w[0x00e4 + slot] | w[0x14e0 + slot] << 8) + dx, y = (w[0x00d8 + slot] | w[0x14d4 + slot] << 8) + dy;
      w[0x00e4 + slot] = (uint8_t)x, w[0x14e0 + slot] = (uint8_t)(x >> 8);
      w[0x00d8 + slot] = (uint8_t)y, w[0x14d4 + slot] = (uint8_t)(y >> 8);
    }
    return false;
  }
  if (pc == 0x02a800) return spawnRetry();
  if (pc == 0x02a936) return spawnRefused();
  if (pc == 0x02a8e4) return spawnHold();
  if (pc == 0x02a928) return goalTapeSlot();
  if (pc == 0x02af33) return groupSlots(3, 0xaf86);
  if (pc == 0x02af9d) return groupSlots(5, 0xaffd);
  for (const Gate& g : kGates) {
    if (pc == g.pc) return onGate(g);
    if (pc == g.deferPc && deferGate_ == (int)(&g - kGates)) {
      deferGate_ = -1;
      hiBit_[(snes_.cpu.r.y & 0xff) >> 2] = true;
      return false;
    }
  }
  if (pc == 0x01b80b || pc == 0x01c955) {
    // FinishOAMWrite, a tile's X just worked out ($04: its level X): past
    // what the PPU's 9-bit X can place (see Ppu: [split - 512, split)), hidden.
    // (The brown swinging platform ($5F) finishes its chain and platform with
    // its own copy, $01:C92A-C97C: its chain reaching from a pivot past the
    // view's left drew its balls at the right edge, wrapped.)
    const CpuRegs& r = snes_.cpu.r;
    const uint16_t dp = r.dp;
    const int lx = snes_.wram[(dp + 4) & 0x1fff] | (snes_.wram[(dp + 5) & 0x1fff] << 8);
    const int x = (int16_t)(uint16_t)(lx - ram16(kCamX));
    const int split = 256 + extR_ + std::max(0, 256 - extL_ - extR_) / 2;
    if (x < split - 512 || x >= split) snes_.wram[0x0301 + (r.y & 0xff)] = 0xf0;
  }
  return false;
}

// The loader ($02:A7FC) takes, every other frame, the level sprites in the
// one column at the edge of its range, each into a free slot of the range
// its kind has ($02:A8E4: by the sprite memory setting $1692), else turns it
// away ($02:A936), never to try again unless that column comes round once
// more. The widened despawn range keeps more alive, and filled a range: in
// Yoshi's Island 3 (setting 1) the brown swinging platforms have slots 6 and
// 7 only, and the third came into range with the other two still held, so
// never appeared. One turned away is tried again here, its column checked on
// the loader's idle (odd) frames while it stays in range; and the slot of
// one the game would have erased by now (past the original range, on the
// far side) is given to it.
bool SmwEngine::spawnRetry() {
  if ((ram(0x0013) & 1) == 0 || (ram(kLayout) & 1) || retryN_ == 0) return false;
  const uint32_t list = ram(0x00ce) | ram(0x00cf) << 8 | ram(0x00d0) << 16;
  const int cam = ram16(kCamX);
  const int lo = cam - 0x30 - extL_ - 16, hi = cam + 0x120 + extR_ + 16;
  while (retryN_ > 0) {
    // (in turn, the longest waiting first: one turned away again goes to the
    // back, see spawnRefused)
    const SpawnRetry r = retry_[0];
    for (int i = 1; i < retryN_; i++) retry_[i - 1] = retry_[i];
    retryN_--;
    // (gone: loaded since, out of the range, or another level's)
    if (r.list != list || ram(0x1938 + r.idx) || r.col < lo || r.col > hi) {
      if (r.list == list && !ram(0x1938 + r.idx)) spawnLostN_++;
      continue;
    }
    spawnRetryN_++;
    // (the loader from its column's test: $00 the column's low byte, A its high)
    CpuRegs& c = snes_.cpu.r;
    snes_.wram[0x0000] = (uint8_t)(r.col & 0xf0);
    c.a = (uint16_t)((c.a & 0xff00) | (r.col >> 8));
    c.pc = 0xa828;
    return true;
  }
  return false;
}

// A level sprite the wide view loads before the 256 px would: its column past
// the console's loading line (cam + $120 going right, cam - $30 left). Awake
// from then on, it was out of step with the level by the time the player met
// it (user's tester: "instead of going left they go right, others appear
// earlier so they fell where they shouldn't"): walked off its ledge, turned at
// a wall, a Super Koopa's swoop done far ahead of him, a saw well along its
// rail (a run through every level, K:/smas_qa/beh: one sprite in four not as
// at 4:3 as it came onto the 256 px). So till that line reaches its column it
// keeps to its start, drawn and moving, and from there it's as on the console:
//  - on foot ($157C its way): in step on the spot while the screen comes on
//    at a walk or a run (not seen, the screen moving 2 px and more to its
//    half); with the line a second and more away, or the screen still, it
//    walks to and fro by its start, no further than kBeat (less with the line
//    near), nor over an edge. One with no ground under its start (layer 2's
//    or none: it lands further on): its start held, stepping;
//  - in hops or waves: its start held, or with time to spare its hops its own,
//    its X kept;
//  - on a rail: along it and back, as far as kRailMax frames;
//  - Super Koopas, parachutes, sliding Koopas, rolling rocks: their start held
//    (with time to spare, a sliding Koopa down on the ground);
//  - a Chuck about to charge: with time to spare he looks about where he
//    stands, his start put back for his time;
//  - those going to and fro by themselves: held too, but with the screen
//    still.
// Others (those that stay about their place, chase, or wait for the player)
// as they were. The player or his brother beside one: awake at once.
namespace {
enum EarlyKind : uint8_t { kAsIs, kWalk, kHop, kPark, kSlide, kChuck, kRail, kDrift };
EarlyKind earlyKind(uint8_t num) {
  switch (num) {
    case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:  // Koopas
    case 0x0d: case 0x0f: case 0x11: case 0x13:              // Bob-omb, Goomba, Buzzy Beetle, Spiny
    case 0x30: case 0x31: case 0x32:                         // Dry Bones, Bony Beetle
    case 0x6e: case 0x6f: case 0x70:                         // Dino Rhino, Dino Torch, Pokey
    case 0xab: case 0xb4: case 0xbf: return kWalk;           // Rex, ground Grinder, Mega Mole
    case 0x08: case 0x09: case 0x0c: case 0x10:              // winged Koopas, winged Goomba
    case 0x1d: case 0xc2: return kHop;                       // hopping flame, Blurp
    case 0x3f: case 0x40: case 0x48:                         // parachutes, a Chuck's rock
    case 0x71: case 0x72: case 0x73:                         // Super Koopas
    case 0x9d: return kPark;                                 // bubble
    case 0xbd: return kSlide;                                // sliding Koopa
    case 0x91: return kChuck;                                // Chargin' Chuck
    case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: case 0x68: return kRail;
    case 0x0a: case 0x0b: case 0x15:                         // red winged Koopas, Cheep Cheep going across
    case 0x9b: case 0x9c: return kDrift;                     // Hammer Brother, his blocks
  }
  return kAsIs;
}
// (a sprite's own state, 12 bytes each: its place, speed, timers; not its
// picture, nor what its drawing works out each turn)
constexpr uint16_t kEarlyRam[] = {0x00e4, 0x14e0, 0x14f8, 0x00d8, 0x14d4, 0x14ec, 0x157c, 0x00b6, 0x00aa, 0x1588,  // (kEarlyPlace)
                                  0x00c2, 0x1504, 0x1510, 0x151c, 0x1528, 0x1534, 0x1540, 0x154c, 0x1558, 0x1564, 0x1570,
                                  0x1594, 0x15ac, 0x15d0, 0x160e, 0x1626, 0x163e, 0x187b, 0x1fd6, 0x1fe2};
enum { kEX, kEXHi, kEXSub, kEY, kEYHi, kEYSub, kEDir, kEXSpd, kEYSpd, kETouch };
constexpr int kEState = 10, kEFuse = 16;  // ($C2's, $1540's place in the list)
static_assert(kEarlyRam[kEState] == 0x00c2 && kEarlyRam[kEFuse] == 0x1540);
constexpr int kEarlyFrames = 20;  // ($1570's: a walker's steps)
static_assert(kEarlyRam[kEarlyFrames] == 0x1570);
constexpr int kBeat = 24;       // (px to and fro)
constexpr int kEarlySoon = 64;  // (frames to the line: back at its start by then)
}  // namespace

void SmwEngine::earlyLoad() {
  static_assert(sizeof(kEarlyRam) / sizeof(kEarlyRam[0]) == kEarlyVars);
  const int x = snes_.cpu.r.x & 0xff;
  if (x >= 12) return;
  early_[x].side = 0;
  if (!active_ || (ram(kLayout) & 1)) return;
  const int col = ram(0x00e4 + x) | ram(0x14e0 + x) << 8, cam = ram16(kCamX);
  // (a level's start, $02:ACA1: all from 96 px behind the camera to 400 px on,
  // which the camera's own place moves along for; those past the 256 px's
  // range are gone the frame they start, to be loaded again as their column
  // comes: which, seen as they start, see earlyTurn)
  const int side = levelScan_ ? kEarlyScan : col > ((cam + 0x120) & ~15) ? 1 : col < ((cam - 0x30) & ~15) ? -1 : 0;
  if (!side) return;
  early_[x] = EarlySprite{(int8_t)side, ram(0x0002), 0, 0, 0, 0, (uint16_t)col, (uint16_t)col};
  railN_[x] = 0;
}

// (each frame: how fast the camera goes, px in 16 frames)
void SmwEngine::earlyFrame() {
  const int cam = ram16(kCamX);
  if (!active_ || (ram(kLayout) & 1) || std::abs(cam - camHist_[camHistAt_]) > 32) {
    camHistN_ = 0;
    if (!active_)
      for (EarlySprite& e : early_) e.side = 0;
  }
  camHistAt_ = (camHistAt_ + 1) & 15;
  if (camHistN_ == 16) camSpeed_ = (int16_t)(cam - camHist_[camHistAt_]);
  else camHistN_++;
  camHist_[camHistAt_] = cam;
}

void SmwEngine::earlyTurn(bool start) {
  const int x = snes_.cpu.r.x & 0xff;
  if (start) earlyAt_ = -1;
  if (x >= 12 || !early_[x].side) return;
  EarlySprite& e = early_[x];
  uint8_t* w = snes_.wram;
  const auto at = [&](int k) -> uint8_t& { return w[kEarlyRam[k] + x]; };
  const auto turnRound = [&]() {
    at(kEDir) ^= 1;
    at(kEXSpd) = (uint8_t)-at(kEXSpd);
    if (!w[0x15ac + x]) w[0x15ac + x] = 8;
  };
  const auto posX = [&]() { return at(kEX) | at(kEXHi) << 8; };
  if (start) {
    const uint8_t st = w[0x14c8 + x];
    if (!active_ || w[0x161a + x] != e.idx || (st != 1 && st != 8)) {
      e.side = 0;
      return;
    }
    earlyAt_ = x;
    earlySt_ = st;
    const int cam = ram16(kCamX), sx = posX();
    if (e.side == kEarlyScan) {
      e.side = e.col >= cam + 0x130 ? 1 : e.col < cam - 0x40 ? -1 : 0;
      if (!e.side) {
        earlyAt_ = -1;
        return;
      }
    }
    if (st == 1) return;  // (its start being set up)
    const int px[2] = {ram16(0x0094), coop_ && p2Valid_ ? (p2_[29] << 8 | p2_[28]) : ram16(0x0094)};
    const bool due = e.side > 0 ? ((cam + 0x120) & ~15) >= e.col : ((cam - 0x30) & ~15) <= e.col;
    if (due && !w[0x009d]) e.due++;
    if (e.due > 3 || std::abs(sx - px[0]) < 0x50 || std::abs(sx - px[1]) < 0x50) {
      // (its time - the console sets its start up first, two frames - off as
      // it would start)
      const EarlyKind kind = earlyKind(w[0x009e + x]);
      if (kind == kWalk && at(kEDir) != e.dir) turnRound();
      if (kind == kChuck && st == 8 && railN_[x] == 1)
        for (int k = 0; k < kEarlyVars; k++) at(k) = rail_[x][0][k];
      e.side = 0;
      earlyAt_ = -1;
      return;
    }
    for (int k = 0; k < kEarlyVars; k++) earlyWas_[k] = at(k);
    earlyNum_ = w[0x009e + x];
    return;
  }
  if (earlyAt_ != x) return;  // (co-op runs a turn again: this again too)
  if (w[0x14c8 + x] != 8 || (earlySt_ == 8 && w[0x009e + x] != earlyNum_)) {
    e.side = 0;  // (hit, gone)
    return;
  }
  const EarlyKind kind = earlyKind(w[0x009e + x]);
  if (earlySt_ == 1) {
    e.x0 = (uint16_t)posX();
    e.dir = at(kEDir);
    if (kind == kAsIs) e.side = 0;
    // (ground, a page 1 block, at its feet or in the two rows under)
    const int by = (at(kEY) | at(kEYHi) << 8) / 16 + 1;
    e.air = 1;
    for (int k = 0; k < 3 && e.air; k++)
      for (int dx : {4, 12})
        if (block((e.x0 + dx) >> 4, by + k) >= 0x100) e.air = 0;
    return;
  }
  if (w[0x009d]) return;  // (all held)
  const auto back = [&](int from, int to) {
    for (int k = from; k < to; k++) at(k) = earlyWas_[k];
  };
  // (the frames till the line is at its column, as the camera goes)
  const int away = e.side > 0 ? e.col - (ram16(kCamX) + 0x120) : ram16(kCamX) - 0x30 - e.col;
  const int speed = e.side > 0 ? camSpeed_ : -camSpeed_;
  const int left = speed > 0 ? std::max(away, 0) * 16 / speed : 0x7fff;
  switch (kind == kWalk && e.air ? kPark : kind) {
    case kWalk: {
      if (w[0x009e + x] == 0x0d) w[0x1540 + x] = earlyWas_[kEFuse];  // (a Bob-omb's fuse not lit yet)
      const int was = (int16_t)(uint16_t)((earlyWas_[kEX] | earlyWas_[kEXHi] << 8) - e.x0);
      const int now = (int16_t)(uint16_t)(posX() - e.x0);
      if (left < kEarlySoon) {
        if (std::abs(was) <= 1 || (was < 0) != (now < 0)) {
          // (at its start, on the spot, its way the one it starts with; its
          // steps and its fall to the ground its own)
          for (int k = kETouch + 1; k < kEarlyVars; k++)
            if (k != kEarlyFrames) at(k) = earlyWas_[k];
          at(kEX) = (uint8_t)e.x0;
          at(kEXHi) = (uint8_t)(e.x0 >> 8);
          at(kEXSub) = 0;
          at(kEXSpd) = earlyWas_[kEDir] == e.dir ? earlyWas_[kEXSpd] : (uint8_t)-earlyWas_[kEXSpd];
          at(kEDir) = e.dir;
        } else if (at(kEDir) != (was > 0 ? 1 : 0)) {
          turnRound();  // (home)
        }
        break;
      }
      const bool wasOn = (earlyWas_[kETouch] & 4) != 0, isOn = (at(kETouch) & 4) != 0;
      if (wasOn && !isOn && (int8_t)at(kEYSpd) >= 0) {
        back(0, kEYSpd + 2);  // (an edge: not over it)
        turnRound();
      } else {
        const int beat = std::clamp(away / 4, kBeat / 2, kBeat);
        if (now >= beat ? at(kEDir) == 0 : now <= -beat && at(kEDir) == 1) turnRound();
      }
      break;
    }
    case kHop:
      if (left < kEarlySoon) {
        back(0, kEarlyVars);
        break;
      }
      back(kEX, kEXSub + 1);
      back(kEDir, kEXSpd + 1);
      break;
    case kSlide:
      if (left < kEarlySoon) {
        back(0, kEarlyVars);
        break;
      }
      back(kEX, kEXSub + 1);
      back(kEDir, kEXSpd + 1);
      break;
    case kChuck: {
      // (his start kept, in the rails' room: put back with the line near)
      if (railN_[x] != 1) {
        std::memcpy(rail_[x][0], earlyWas_, kEarlyVars);
        railN_[x] = 1;
      }
      if (left < kEarlySoon) std::memcpy(earlyWas_, rail_[x][0], kEarlyVars);
      const bool looks = left >= kEarlySoon && at(kEState) == earlyWas_[kEState];
      back(0, looks ? kEYSpd + 1 : kEarlyVars);
      if (!looks && left >= kEarlySoon) at(kEFuse) = 0x78;  // (off he would go: another look)
      break;
    }
    case kRail: {
      // (out along it with time to spare, each frame's state kept; back the
      // same way at the end or the line near)
      int& n = railN_[x];
      if (n > kRailMax) n = 0;
      const bool out = left > kEarlySoon + n;
      if (out && !e.back && n < std::clamp(away / 3, 8, kRailMax)) {
        std::memcpy(rail_[x][n++], earlyWas_, kEarlyVars);
        break;
      }
      e.back = n > 0;
      if (n > 0) std::memcpy(earlyWas_, rail_[x][--n], kEarlyVars);
      back(0, kEarlyVars);
      break;
    }
    case kDrift:
      if (left > 2 * kEarlySoon) break;
      [[fallthrough]];
    default:
      if (kind == kWalk) earlyWas_[kEarlyFrames] = at(kEarlyFrames);  // (its steps its own)
      back(0, kEarlyVars);
      break;
  }
}

// A line-guided chainsaw, Grinder or Fuzzy ($65-$68) on an even column (X's
// bit 4 clear) starts $140 to the left of its spot ($01:D6ED): the loader
// takes it at the range's right edge, so on the 256 px it starts off the
// screen's left edge, out of sight, and rides in. The wide range takes it
// sooner, and that start fell inside the view: the saw appeared from nothing
// (user). Held back while its start would be in the view: turned away and
// tried again (see spawnRetry), loaded once the start is out past the left
// margin.
bool SmwEngine::spawnHold() {
  if (!active_ || (ram(kLayout) & 1)) return false;
  const uint8_t kind = ram(0x0005);
  const int col = ram(0x0000) | ram(0x0001) << 8;
  if (kind < 0x65 || kind > 0x68 || (col & 0x10)) return false;
  const int rel = col - 0x140 - ram16(kCamX);
  if (rel <= -extL_ - 40 || rel >= 256 + extR_) return false;
  holdSpawn_ = true;
  snes_.cpu.r.pc = 0xa936;  // (turned away, see spawnRefused)
  return true;
}

// Sprites the game never erases for being off screen, whose X isn't a place
// in the level (the Layer 3 Smash keeps layer 3's offset there, $FF80-$FFBF
// plus the camera's moves: far left of any view) or that work the whole room
// (the side exit, the dark room's light, the bosses): never the one a slot is
// taken from. (The Smash gone, its pillar stayed stuck to the screen.)
static bool keepsSlot(uint8_t num) {
  switch (num) {
    case 0x88: case 0x89: case 0x8c: case 0xc6: case 0x29: case 0xa0: case 0xa9: case 0xc5: return true;
  }
  return false;
}

// The growing pipe's end ($49, Chocolate Island 5): its pipe's blocks stay
// when it goes, a pipe with no top, and it isn't loaded again till its column
// comes round the loader's edge. Never the one a slot is taken from while it's
// in the wide view (user: a pipe cut off by the midway gate); out past the
// view's side it goes as any other, back before it's seen.
static bool sceneryInView(uint8_t num, int rel, int extL, int extR) {
  return num == 0x49 && rel > -extL - 0x20 && rel < 256 + extR + 0x10;
}

// The goal tape ($7B), its range full, takes a live sprite's slot: the first
// from the top not kept ($167A bit 1; $02:A922). On the 4:3 screen the range
// is seldom full there; the wide range keeps more alive, and it took the slot
// of one in plain view: Donut Plains 1's last Volcano Lotus vanished as the
// tape came in (user; the rest there, in view, or far behind and kept, $C7).
// Wide, it takes one out of the view to the side, the furthest out (loaded
// again when its spot comes round, as if gone off screen): one the game would
// have taken first, else a kept one (not one that works the whole room, see
// keepsSlot); none, the game's own pick. (Not by height: a key above the view
// may be flown up to.)
bool SmwEngine::goalTapeSlot() {
  if (!active_ || (!extL_ && !extR_) || (ram(kLayout) & 1)) return false;
  const int cam = ram16(kCamX);
  const int top = ram(0x000f), floor = ram(0x0006);
  int best = -1, bestFar = 0;
  for (int pass = 0; pass < 2 && best < 0; pass++)
    for (int x = top; x != floor && x >= 0 && x < 12; x = (x - 1) & 0xff) {
      const uint8_t st = ram(0x14c8 + x), num = ram(0x009e + x);
      if ((pass == 0 && (ram(0x167a + x) & 2)) || keepsSlot(num) || spareHeld(x) || st == 0x0b || num == 0x35) continue;
      const int rel = (int16_t)(uint16_t)((ram(0x00e4 + x) | ram(0x14e0 + x) << 8) - cam);
      const int far = std::max(-extL_ - 0x20 - rel, rel - (256 + extR_ + 0x10) + 1);
      if (far > bestFar) best = x, bestFar = far;
    }
  if (best < 0) return false;
  const uint8_t li = ram(0x161a + best);
  if (li != 0xff) snes_.wram[0x1938 + li] = 0;
  CpuRegs& c = snes_.cpu.r;
  c.x = (uint16_t)((c.x & 0xff00) | best);
  c.pc = 0xa93c;
  return true;
}

// The loader's groups, the three grey platforms on chains round a block
// ($E0: $02:AF33, three $A3) and the five eeries ($DE: $02:AF9D), each one
// into a free slot of the range ($02:A9E4), as many as are free, the rest
// never loaded; the group's entry marked loaded all the same ($1938), not
// tried again till the first leaves. Wide, the range kept fuller: in Donut
// Plains 3 (setting $0E, slots 7 down to 0) the block came with fewer than
// three platforms or none, nothing to stand on (user). Wide, the group's
// slots made first: those of sprites out of the view, the furthest out
// first, then of ones in a margin the game would have erased by now (past
// its range, on the side away from the group; not beside a player, nor with
// a tile on the 4:3 screen), as the game, freed; not enough, the group turned away whole and tried again (see
// spawnRetry), loaded once the range has room.
bool SmwEngine::groupSlots(int need, uint16_t rts) {
  if (!active_ || (!extL_ && !extR_) || (ram(kLayout) & 1)) return false;
  const int set = ram(0x1692);
  const int top = snes_.peek(0x02a773 + set), floor = (int8_t)snes_.peek(0x02a7ac + set);
  int free = 0;
  for (int x = top; x > floor && x >= 0; x--) free += ram(0x14c8 + x) == 0;
  if (free >= need) return false;
  const int cam = ram16(kCamX), camY = ram16(kCamY);
  const int px[2] = {ram16(0x0094), coop_ && p2Valid_ ? (p2_[29] << 8 | p2_[28]) : ram16(0x0094)};
  const bool ahead = (ram(0x0000) | ram(0x0001) << 8) >= cam + 128;  // (the group's side)
  int cand[12], key[12], n = 0;
  for (int x = top; x > floor && x >= 0 && x < 12; x--) {
    const uint8_t num = ram(0x009e + x);
    if (ram(0x14c8 + x) != 8 || (ram(0x167a + x) & 4) || keepsSlot(num) || spareHeld(x) || num == 0x35) continue;
    const int sx = ram(0x00e4 + x) | ram(0x14e0 + x) << 8;
    const int rel = (int16_t)(uint16_t)(sx - cam);
    const int sy = (int16_t)(uint16_t)((ram(0x00d8 + x) | ram(0x14d4 + x) << 8) - camY);
    const int far = std::max({-extL_ - 0x20 - rel, rel - (256 + extR_ + 0x10) + 1, -0x40 - sy, sy - (224 + 0x10) + 1});
    if (sceneryInView(num, rel, extL_, extR_)) continue;
    int k;
    if (far > 0) {
      k = 0x10000 + far;  // (out of the view)
    } else {
      if (std::abs(sx - px[0]) < 0x40 || std::abs(sx - px[1]) < 0x40 || drawnOnCore(x) == 1) continue;
      if (ahead ? rel >= -0x40 : rel < 0x130) continue;
      k = rel < 0 ? -rel : rel;  // (in the margin away from the group, past the original range)
    }
    int i = n++;
    for (; i > 0 && key[i - 1] < k; i--) cand[i] = cand[i - 1], key[i] = key[i - 1];
    cand[i] = x, key[i] = k;
  }
  CpuRegs& c = snes_.cpu.r;
  if (free + n < need) {
    const uint8_t idx = ram(0x0002);
    const int col = ram(0x0000) | ram(0x0001) << 8;
    const uint32_t list = ram(0x00ce) | ram(0x00cf) << 8 | ram(0x00d0) << 16;
    snes_.wram[0x1938 + idx] = 0;
    spawnRefusedN_++;
    bool queued = false;
    for (int i = 0; i < retryN_; i++) queued = queued || (retry_[i].idx == idx && retry_[i].list == list);
    if (!queued && retryN_ < kRetryMax) retry_[retryN_++] = {idx, (uint16_t)col, list};
    c.pc = rts;
    return true;
  }
  for (int i = 0; i < need - free; i++) {
    const int x = cand[i];
    snes_.wram[0x14c8 + x] = 0;
    const uint8_t li = ram(0x161a + x);
    if (li != 0xff) snes_.wram[0x1938 + li] = 0;
    spawnEvictN_++;
  }
  return false;
}

bool SmwEngine::spawnRefused() {
  if (ram(kLayout) & 1) return false;
  const uint8_t idx = ram(0x0002);
  if (holdSpawn_) {
    // (held back, see spawnHold: just tried again later, no slot made for it)
    holdSpawn_ = false;
    const int col = ram(0x0000) | ram(0x0001) << 8;
    const uint32_t list = ram(0x00ce) | ram(0x00cf) << 8 | ram(0x00d0) << 16;
    for (int i = 0; i < retryN_; i++)
      if (retry_[i].idx == idx && retry_[i].list == list) return false;
    if (retryN_ < kRetryMax) retry_[retryN_++] = {idx, (uint16_t)col, list};
    return false;
  }
  const int col = ram(0x0000) | ram(0x0001) << 8;
  const int cam = ram16(kCamX);
  // (a slot of its range, $0F down to $06 not included, whose sprite the
  // game would have erased, past the original range, and that's out of the
  // wide view, on the far side)
  const int top = ram(0x000f), floor = ram(0x0006);
  const bool right = col >= cam + 128;
  // (and the spare slots its range has, those holding one: see kSpares)
  const uint8_t kind = ram(0x0005);
  int cand[24], nc = 0;
  for (int x = top; x != floor && x >= 0 && x < 12 && nc < 12; x = (x - 1) & 0xff) cand[nc++] = x;
  for (int x = 0; x < 12; x++)
    if (spareHeld(x) && spareFits(x, kind, top)) cand[nc++] = x;
  int best = -1, bestFar = 0;
  for (int k = 0; k < nc; k++) {
    const int x = cand[k];
    if (ram(0x14c8 + x) != 8 || (ram(0x167a + x) & 4) || keepsSlot(ram(0x009e + x))) continue;
    const int sx = ram(0x00e4 + x) | ram(0x14e0 + x) << 8;
    const int rel = (int16_t)(uint16_t)(sx - cam);
    int far;
    if (ram(0x009e + x) == 0x5f) {
      // (the swinging platform: SubOffscreen set 2 ($01:C773), its pivot $50
      // left of its X, its platform ($C2: the low byte; 64 px wide) swung
      // round it)
      const int pivot = sx - 0x50;
      int plat = (pivot & ~0xff) | ram(0x00c2 + x);
      if (plat - pivot > 0x80) plat -= 0x100;
      else if (pivot - plat > 0x80) plat += 0x100;
      const int pr = (int16_t)(uint16_t)(plat - cam);
      far = right ? std::min(-0x10 - rel, -extL_ - 0x20 - pr) : std::min(rel - 0x1a0 + 1, pr - 0x20 - 256 - extR_ + 1);
    } else {
      far = right ? std::min(-0x40, -extL_ - 0x20) - rel : rel - std::max(0x130, 256 + extR_ + 0x10) + 1;
      // (or past the original range and above or below the view: hidden as well)
      const int sy = (int16_t)(uint16_t)((ram(0x00d8 + x) | ram(0x14d4 + x) << 8) - ram16(kCamY));
      if (sy < -0x40 || sy >= 224 + 0x10) far = std::max(far, right ? -0x40 - rel : rel - 0x130 + 1);
    }
    if (far > bestFar) best = x, bestFar = far;
  }
  if (best < 0) {
    // (none gone from view: a spare slot, the loader's own way in, $02:A93C)
    const int xs = spareFor(kind, top);
    if (xs >= 0) {
      spawnExtraN_++;
      spareOwned_ |= (uint16_t)(1u << xs);
      CpuRegs& c = snes_.cpu.r;
      c.x = (uint16_t)((c.x & 0xff00) | xs);
      c.pc = 0xa93c;
      return true;
    }
  }
  spawnRefusedN_++;
  const int colRel = col - cam;
  const bool core = colRel >= -0x10 && colRel < 0x110;
  const int px[2] = {ram16(0x0094), coop_ && p2Valid_ ? (p2_[29] << 8 | p2_[28]) : ram16(0x0094)};
  // (its spot come into the view, the slots all taken by ones still in it, so
  // it would show up late, well inside: the slot of one on the side away from
  // it that the game would have erased by now, past its range; or, its spot
  // on the 4:3 screen, of one anywhere off the 4:3 screen on that side. The
  // furthest out goes, at the margin's edge, where the 4:3 game had it gone.
  // Not one with a tile on the 4:3 screen, nor beside a player, who may be on
  // it.)
  if (best < 0 && colRel > -extL_ - 24 && colRel < 256 + extR_ + 8) {
    for (int k = 0; k < nc; k++) {
      const int x = cand[k];
      if (ram(0x14c8 + x) != 8 || (ram(0x167a + x) & 4) || keepsSlot(ram(0x009e + x)) || ram(0x009e + x) == 0x5f) continue;
      const int sx = ram(0x00e4 + x) | ram(0x14e0 + x) << 8;
      if (std::abs(sx - px[0]) < 0x40 || std::abs(sx - px[1]) < 0x40) continue;
      const int rel = (int16_t)(uint16_t)(sx - cam);
      if (sceneryInView(ram(0x009e + x), rel, extL_, extR_)) continue;
      const bool past = right ? rel < -0x40 : rel >= 0x130;
      const bool off = right ? rel <= -0x10 : rel >= 0x100;
      const int drawn = drawnOnCore(x);
      if (drawn == 1 || !(past || (core && off && drawn == 0))) continue;
      const int far = right ? -rel : rel - 0xff;
      if (far > bestFar) best = x, bestFar = far;
    }
    if (best >= 0) spawnTrailN_++;
  }
  // (its column come into the 4:3 screen, where the game would have it: the
  // slot of the sprite furthest out in the margins, if none is past its
  // range, so it's one seen at the view's edge that goes, never one ahead;
  // not one beside a player, nor one with a tile on the 4:3 screen)
  if (best < 0 && core) {
    for (int k = 0; k < nc; k++) {
      const int x = cand[k];
      if (ram(0x14c8 + x) != 8 || (ram(0x167a + x) & 4) || keepsSlot(ram(0x009e + x))) continue;
      const int sx = ram(0x00e4 + x) | ram(0x14e0 + x) << 8;
      if (std::abs(sx - px[0]) < 0x40 || std::abs(sx - px[1]) < 0x40) continue;
      const int rel = (int16_t)(uint16_t)(sx - cam);
      if (sceneryInView(ram(0x009e + x), rel, extL_, extR_)) continue;
      const int far = rel < 0 ? -0x30 - rel : rel - 0x130 + 1;
      if (far > bestFar && drawnOnCore(x) != 1) best = x, bestFar = far;
    }
  }
  if (best >= 0) {
    spawnEvictN_++;
    snes_.wram[0x14c8 + best] = 0;
    const uint8_t li = ram(0x161a + best);
    if (li != 0xff) {
      snes_.wram[0x1938 + li] = 0;  // (loaded again when its column comes round)
      // (and tried again from now, as one turned away: its column, a level
      // list's entry's (3 bytes after its header: Y, X, number), may still be
      // in view, and the loader only takes those at the view's edges: a
      // bridge, a platform gone where it's seen, back when a slot is free)
      const uint32_t list = ram(0x00ce) | ram(0x00cf) << 8 | ram(0x00d0) << 16;
      const uint32_t at = list + 1 + 3u * li;
      const uint8_t b1 = snes_.peek(at), b2 = snes_.peek(at + 1);
      const int ecol = ((b2 >> 4) | (((b2 & 0x0f) | ((b1 & 2) << 3)) << 4)) * 16;
      // (only one still where it started, a bridge or a platform at rest:
      // back as it was; not one past where the 4:3 game would have erased it,
      // gone as there; not one that moved, its start elsewhere now)
      const int vx = ram(0x00e4 + best) | ram(0x14e0 + best) << 8;
      const int vrel = (int16_t)(uint16_t)(vx - cam);
      bool queued = li == idx || vrel < -0x40 || vrel >= 0x130 || (vx & ~15) != ecol;
      for (int i = 0; i < retryN_ && !queued; i++) queued = retry_[i].idx == li && retry_[i].list == list;
      if (!queued && retryN_ < kRetryMax) retry_[retryN_++] = {li, (uint16_t)ecol, list};
    }
    CpuRegs& c = snes_.cpu.r;
    if (spareHeld(best) || ((spareOwned_ >> best) & 1)) {
      c.x = (uint16_t)((c.x & 0xff00) | best);
      c.pc = 0xa93c;  // (a spare slot freed: taken, still a spare)
    } else {
      c.x = (uint16_t)((c.x & 0xff00) | top);
      c.pc = 0xa916;  // (the slot search again)
    }
    return true;
  }
  const uint32_t list = ram(0x00ce) | ram(0x00cf) << 8 | ram(0x00d0) << 16;
  for (int i = 0; i < retryN_; i++)
    if (retry_[i].idx == idx && retry_[i].list == list) return false;
  if (retryN_ < kRetryMax) retry_[retryN_++] = {idx, (uint16_t)col, list};
  return false;
}

// Cheats, each frame (bits: see SmasGame::cheatList, ids 32 on): lives
// $0DBE (one less than shown), the star's timer $1490 (started as a star does,
// $01:C580: its music $0D, $0DDA's top bit), Invincibility at the hurt
// routine (see onExec), the form $19 (2 the cape), the timer's frame count
// $0F30 held so it never ticks, the P-meter $13E4 ($70 full), the item box
// $0DC2 (4 a feather).
void SmwEngine::applyCheats(uint32_t mask) {
  cheats_ = mask;
  if (!mask) return;
  uint8_t* w = snes_.wram;
  const bool level = ram(kMode) == 0x14;
  if ((mask & 1) && w[0x0dbe] < 9 && w[0x0dbe] != 0xff) w[0x0dbe] = 9;
  if (level && !ram(0x009d) && !ram(0x0071) && !ram(0x1493)) {
    if (mask & 2) {
      if (!w[0x1490]) {
        w[0x1490] = 0xff;
        w[0x1dfb] = 0x0d;
        w[0x0dda] |= 0x80;
      } else if (w[0x1490] < 0x40) {
        w[0x1490] = 0xff;
      }
    }
    if ((mask & 8) && w[0x0019] < 2) w[0x0019] = 2;
    if (mask & 0x10) w[0x0f30] = 0x28;
    if (mask & 0x20) w[0x13e4] = 0x70;
  }
  if ((mask & 0x40) && !w[0x0dc2] && (level || ram(kMode) == 0x0e)) w[0x0dc2] = 4;
}

// Each translevel's tile on the map ($7ED000's, as the map's loader fills
// it): 0x8000 | submap ($1F11) << 10 | tile Y << 5 | tile X; 0 none. (Its
// layer from where it is: the main map's own; the submaps share the other,
// each a part of it.)
namespace {
const uint16_t kLevelTile[0x60] = {
    0, 0x806c, 0x806e, 0x8105, 0x8145, 0x8149, 0x818b, 0x818d,
    0x81a1, 0x81a3, 0x81c5, 0x8070, 0x8074, 0x8076, 0x807a, 0x80b4,
    0x80b7, 0x8114, 0x81f0, 0x8207, 0x8222, 0x8225, 0x8247, 0x82e5,
    0x82ee, 0x8323, 0x836c, 0x836f, 0x83ac, 0x83af, 0x8214, 0x8216,
    0x8258, 0x82d5, 0x82d8, 0x8373, 0x8375, 0x8449, 0x848b, 0x84c9,
    0x84e6, 0x8503, 0x8509, 0x8988, 0x89c0, 0x89c3, 0x89cc, 0x9030,
    0x9074, 0x9077, 0x9079, 0x90b4, 0x90b7, 0x90b9, 0x90f2, 0x90f4,
    0x90f7, 0x90f9, 0x90fb, 0x9137, 0x8a08, 0x8a0c, 0x8a45, 0x8a4a,
    0x8a4c, 0x8ee6, 0x8ee8, 0x8f44, 0x8f4a, 0x8f4c, 0x8f84, 0x8f88,
    0x9631, 0x9633, 0x9636, 0x9639, 0x963c, 0x9671, 0x9673, 0x9676,
    0x9679, 0x967c, 0x9ad7, 0x9b12, 0x9b15, 0x9b17, 0x9b19, 0x9b1c,
    0x9b54, 0x9b5a, 0x9b77, 0x9bb2, 0x9bbc, 0, 0, 0,
};
}  // namespace

// The level select's level picked from the map as the game would have it
// there: Mario (and Luigi) on its tile, so that the level's end goes back
// to it and runs its event (the path on, the castle down) rather than to the
// tile the file was on (a new game's: Yoshi's House, the map as it began);
// the map played up to it: every event numbered before its own ($05:D608,
// the order the game's are numbered in, a level's secret exit after its
// normal one) and their levels beaten, their switch palaces pressed. Only
// added to what the file has, never taken away. Done as the file's loaded
// ($00:A195 copies it in): the map's paths (layer 2, $7F4000) are drawn from
// its events then, once ($04:DC9E, each event's at $04:E453), not as the map
// loads; and again as the map's about to load ($0B: a new game's opening
// puts the player at Yoshi's House), its other tiles drawn then ($04:DA5C).
void SmwEngine::warpFill() {
  const int tl = warpTl_;
  if (tl < 0 || tl >= 0x60 || !kLevelTile[tl]) return;
  const size_t evAt = fileOf(0x05d608);
  if (evAt + 0x60 > snes_.rom.size()) return;
  const uint8_t* ev = &snes_.rom[evAt];
  uint8_t* w = snes_.wram;
  const int upTo = ev[tl];
  for (int e = 0; e < upTo && e < 0x78; e++) w[0x1f02 + (e >> 3)] |= (uint8_t)(0x80 >> (e & 7));
  for (int t = 1; t < 0x60; t++)
    if (kLevelTile[t] && t != tl && ev[t] < upTo) w[0x1ea2 + t] |= 0x80;
  // (the palaces' switches: $1F27 green, $1F28 yellow, $1F29 blue, $1F2A red)
  const uint8_t palace[4] = {0x08, 0x14, 0x45, 0x3f};
  for (int i = 0; i < 4; i++)
    if (ev[palace[i]] < upTo) w[0x1f27 + i] = 1;
  int exits = 0;  // (the file's exit count: one per event, $04:EA1E)
  for (int i = 0; i < 15; i++)
    for (uint8_t v = w[0x1f02 + i]; v; v &= (uint8_t)(v - 1)) exits++;
  w[0x1f2e] = (uint8_t)std::max<int>(w[0x1f2e], exits);
  const int t = kLevelTile[tl], sub = (t >> 10) & 7, ty = (t >> 5) & 31, tx = t & 31;
  for (int p = 0; p < 2; p++) {  // (Mario's, Luigi's)
    w[0x1f11 + p] = (uint8_t)sub;
    const int px = tx * 16 + 8, py = ty * 16 + 8;
    w[0x1f17 + 4 * p] = (uint8_t)px;
    w[0x1f18 + 4 * p] = (uint8_t)(px >> 8);
    w[0x1f19 + 4 * p] = (uint8_t)py;
    w[0x1f1a + 4 * p] = (uint8_t)(py >> 8);
    w[0x1f1f + 4 * p] = (uint8_t)tx;
    w[0x1f20 + 4 * p] = 0;
    w[0x1f21 + 4 * p] = (uint8_t)ty;
    w[0x1f22 + 4 * p] = 0;
  }
}

void SmwEngine::requestWarp(int tl) {
  warpTl_ = tl;
  warpHold_ = -1;
  warpT_ = warpArmT_ = 0;
  warpArmed_ = warpReset_ = warpFail_ = false;
}

// The level select's way to its level, a player's presses: the title's Start,
// the file select's and player select's A (the highlighted file; 1 PLAYER, or
// CO-OP if on), a new game's opening message A; on the map, Mario standing on
// his tile ($13D9 3), A, the level picked then replaced (see onExec). Any
// other screen (a level) reset to the title first.
bool SmwEngine::warpFrame(uint16_t* pad) {
  if (warpTl_ < 0) return false;
  *pad = 0;
  const int t = ++warpT_;
  if (t > 5000) {
    warpTl_ = -1;
    warpArmed_ = false;
    warpFail_ = true;
    return false;
  }
  const uint8_t mode = ram(kMode);
  const bool tap = t % 16 < 2;
  if (mode == 0x0e) {
    if (warpArmed_ && t - warpArmT_ < 90) return true;  // (pressed: its level loading)
    warpArmed_ = false;
    if (ram(0x13d9) == 3 && tap) {
      *pad = kPadA;
      warpArmed_ = true;
      warpArmT_ = t;
    }
    return true;
  }
  if (warpArmed_) return true;  // (leaving the map for the level)
  if (mode == 0x0b) warpFill();  // (the map about to load: see warpFill)
  if (mode >= 0x0b && mode <= 0x0d) return true;  // (the map loading)
  if (mode <= 0x0a) {
    if (mode >= 0x07 && tap) *pad = mode == 0x07 ? kPadStart : kPadA;
    return true;
  }
  if (!warpReset_) {
    snes_.reset(false);
    warpReset_ = true;
    return true;
  }
  if (tap) *pad = kPadA;  // (a new game's opening)
  return true;
}

// The loader runs after the sprites' turns ($00:A2E2: $01:808C, then
// $02:8AB1, its call at $02:8B1D), so each one's tiles this frame are in its
// OAM entries (from $15EA up to the next sprite's, as hideWrapped takes
// them), their X's 9th bit in $0460 or still waiting in hiBit_; a spare's
// kept aside for the pack (see extraTurn). Not known: entries another sprite
// shares, a spare whose turn kept none.
int SmwEngine::drawnOnCore(int x) const {
  const uint8_t* w = snes_.wram;
  const int origin = (int16_t)(uint16_t)((w[0x00e4 + x] | w[0x14e0 + x] << 8) - ram16(kCamX));
  const auto onCore = [origin](int v, int size) {
    int meant = v;
    while (meant - origin > 256) meant -= 512;
    while (origin - meant > 256) meant += 512;
    return meant < 256 && meant + size > 0;
  };
  if (spareHeld(x)) {
    if (!((xtraKnown_ >> x) & 1)) return -1;
    for (int k = xtraFrom_[x]; k < xtraTo_[x] && k < kXtraOam; k++)
      if (onCore(xtraOam_[4 * k] | (xtraHi_[k] & 1) << 8, (xtraHi_[k] & 2) ? 16 : 8)) return 1;
    return 0;
  }
  const int st = w[0x15ea + x];
  int end = std::min(st + 0x50, 0x100);
  for (int t = 0; t < 12; t++) {
    if (t == x || spareHeld(t)) continue;
    const int o = w[0x15ea + t];
    if (o == st) {
      if (w[0x14c8 + t]) return -1;
    } else if (o > st && o < end) {
      end = o;
    }
  }
  for (int i = st; i + 3 < end; i += 4) {
    if (w[0x0301 + i] == 0xf0) continue;
    const int e = i >> 2;
    if (onCore(w[0x0300 + i] | ((w[0x0460 + e] & 1) | (hiBit_[64 + e] ? 1 : 0)) << 8, (w[0x0460 + e] & 2) ? 16 : 8)) return 1;
  }
  return 0;
}

// Each sprite memory setting ($1692) gives the level's sprites a range of
// slots (normal, $02:A773 down to $02:A7AC) and its special sprites ranges of
// their own ($02:A7D2 with $02:A786 / A7BF, $02:A7E4 with $02:A799), drawn in
// big OAM ranges. The wide view can show more of them at once than that: in
// Yoshi's Island 3 (level 103, setting 1) three brown swinging platforms
// ($5F, slots 7 and 6), the third loaded only as the first was taken away,
// both seen. A spare slot that no range of the setting reaches takes one
// turned away with all of its range's slots taken (see spawnRefused). Its
// turn draws into its range's top slot's entries, kept as they were; its
// sprites go into the frame's free entries at the pack, last (behind). Only
// slots given out here count as spare (spareOwned_): the item box's drop and
// a few sprites' young look for any free slot from 11 or 9 down.
// Found crowded (K:/smas_qa/smw_audit/plat3/scan.py, every level's list;
// popin.py, flown through): Big Boos ($28, setting 11: slot 0 only) in the
// ghost houses 107 / 11D, the big gas bubbles ($90, setting 13: slots 1-0) in
// 114, Wigglers ($86, setting 10: slots 2-0) in 126, Banzai Bills ($9F,
// setting 4: slot 0) in 105 / 113 / 12D; the ghost houses' Boos (setting 11:
// slots 4-1, a column of five in 11D).
// (A Wiggler's body follows a path kept in one of four buffers picked by its
// slot & 3, $02:F011: a spare's takes one no other Wiggler's slot picks.)
namespace {
struct SpareDef {
  uint8_t setting, kind, slot;
  bool normal;  // (any of the normal range, kind not looked at)
};
const SpareDef kSpares[] = {
    {1, 0x5f, 8, false}, {1, 0x64, 9, false}, {1, 0, 9, true},                                        // YI3
    {2, 0, 8, true},     {2, 0, 9, true},                                                             // castles' nets
    {4, 0x9f, 8, false}, {4, 0, 9, true},     {4, 0, 8, true},                                        // Banzai Bills, lifts
    {10, 0x86, 9, false},                                                                             // Wigglers
    {11, 0x28, 5, false}, {11, 0, 6, true}, {11, 0, 7, true}, {11, 0, 8, true}, {11, 0, 9, true},  // Boos
    {13, 0x90, 8, false},                                                                             // gas bubbles
    {14, 0, 8, true},    {14, 0, 9, true},    {15, 0, 9, true},
};
// A young sprite's search for a free slot from 8 or 9 down that found none
// (a stomped Koopa's naked one, $01:976B, and two more): with spares there,
// the game's own slots 8-9 would have been free, so a spare is freed for it.
struct YoungSearch {
  uint32_t fail, take;
  int from;
};
const YoungSearch kYoung[] = {{0x019775, 0x019776, 8}, {0x01bf27, 0x01bf28, 9}, {0x02f552, 0x02f553, 9}};
}  // namespace

bool SmwEngine::spareYoung(uint32_t pc) {
  for (const YoungSearch& y : kYoung) {
    if (pc != y.fail) continue;
    CpuRegs& r = snes_.cpu.r;
    int best = -1, bestD = -1;
    const int px = ram16(0x0094);
    for (int s = 0; s <= y.from; s++)
      if (spareHeld(s)) {
        const int d = std::abs((int16_t)(uint16_t)((ram(0x00e4 + s) | ram(0x14e0 + s) << 8) - px));
        if (d > bestD) best = s, bestD = d;
      }
    if (best < 0 || !r.xf) return false;
    snes_.wram[0x14c8 + best] = 0;
    const uint8_t li = ram(0x161a + best);
    if (li != 0xff) snes_.wram[0x1938 + li] = 0;
    spareOwned_ &= (uint16_t)~(1u << best);
    r.y = (uint16_t)best;
    r.pc = (uint16_t)y.take;
    return true;
  }
  return false;
}

bool SmwEngine::spareHeld(int s) const {
  return s >= 0 && s < 12 && ((spareOwned_ >> s) & 1) && ram(0x14c8 + s);
}

bool SmwEngine::spareFits(int s, uint8_t kind, int top) const {
  const uint8_t set = ram(0x1692);
  const std::vector<uint8_t>& rom = snes_.rom;
  const size_t nt = fileOf(0x02a773) + set;
  for (const SpareDef& d : kSpares)
    if (d.setting == set && d.slot == s && (d.normal ? nt < rom.size() && top == rom[nt] : d.kind == kind)) return true;
  return false;
}

uint16_t SmwEngine::legacySpares() const {
  uint16_t m = 0;
  for (const SpareDef& d : kSpares)
    if (d.setting == ram(0x1692) && !d.normal && ram(0x14c8 + d.slot) && ram(0x009e + d.slot) == d.kind) m |= 1u << d.slot;
  return m;
}

int SmwEngine::spareFor(uint8_t kind, int top) const {
  for (const SpareDef& d : kSpares)
    if (d.setting == ram(0x1692) && !ram(0x14c8 + d.slot) && spareFits(d.slot, kind, top)) return d.slot;
  return -1;
}

int SmwEngine::spareRegion(int s, int* size) const {
  const std::vector<uint8_t>& rom = snes_.rom;
  const uint8_t set = ram(0x1692);
  if (set >= 18) return -1;
  // (the one for what it holds: its kind's, else the normal range's)
  const SpareDef* def = nullptr;
  for (const SpareDef& d : kSpares)
    if (d.setting == set && d.slot == s && (d.normal ? !def : d.kind == ram(0x009e + s))) def = &d;
  if (!def) return -1;
  // (its range's top slot: the normal one's, $02:A773, the first special's,
  // $02:A786, or the second's, $02:A799)
  const size_t sb = fileOf(0x02a7e4) + set;
  const uint32_t topAt = def->normal ? 0x02a773 : sb < rom.size() && rom[sb] == def->kind ? 0x02a799 : 0x02a786;
  const size_t ti = fileOf(0x07f0b4) + set, tt = fileOf(topAt) + set;
  if (ti >= rom.size() || tt >= rom.size()) return -1;
  const size_t base = fileOf(0x07f000) + rom[ti];
  if (base + 12 > rom.size()) return -1;
  const int top = rom[tt] & 0x0f;
  if (top >= 12) return -1;
  const int st = rom[base + top];
  int end = 0x100;
  for (int k = 0; k < 12; k++)
    if (rom[base + k] > st) end = std::min(end, (int)rom[base + k]);
  *size = std::min(end - st, kXtraRegion * 4) & ~3;
  return st;
}

void SmwEngine::extraTurn(bool start) {
  const int x = snes_.cpu.r.x & 0xff;
  if (x >= 12 || !((spareOwned_ >> x) & 1)) return;
  uint8_t* w = snes_.wram;
  if (start) {
    xtraStart_ = -1;
    if (!w[0x14c8 + x]) {
      spareOwned_ &= (uint16_t)~(1u << x);  // (gone since: free for the game's own)
      return;
    }
    int size = 0;
    const int st = spareRegion(x, &size);
    if (st < 0 || size <= 0) return;
    w[0x15ea + x] = (uint8_t)st;
    std::memcpy(xtraSave_, &w[0x0300 + st], size);
    std::memcpy(xtraSaveHi_, &w[0x0460 + st / 4], size / 4);
    for (int i = 0; i < size; i += 4) w[0x0301 + st + i] = 0xf0;
    xtraStart_ = st;
    xtraSize_ = size;
    return;
  }
  if (xtraStart_ < 0) return;
  const int st = xtraStart_, size = xtraSize_;
  xtraFrom_[x] = (uint8_t)xtraN_;
  // (as hideWrapped's: a tile the PPU's 9-bit X would place on the other
  // side, its meant place more than 256 px from the sprite's, left out)
  const int origin = (int16_t)(uint16_t)((w[0x00e4 + x] | w[0x14e0 + x] << 8) - ram16(kCamX));
  const int split = 256 + extR_ + std::max(0, 256 - extL_ - extR_) / 2;
  for (int i = 0; i < size; i += 4) {
    const int e = (st + i) / 4;
    const int v = w[0x0300 + st + i] | (((w[0x0460 + e] & 1) | (hiBit_[64 + e] ? 1 : 0)) << 8);
    int meant = v;
    while (meant - origin > 256) meant -= 512;
    while (origin - meant > 256) meant += 512;
    const bool wrapped = meant != (v >= split ? v - 512 : v);
    if (w[0x0301 + st + i] != 0xf0 && !wrapped && xtraN_ < kXtraOam) {
      std::memcpy(&xtraOam_[4 * xtraN_], &w[0x0300 + st + i], 4);
      xtraHi_[xtraN_++] = (uint8_t)(w[0x0460 + e] | (hiBit_[64 + e] ? 1 : 0));
    }
    hiBit_[64 + e] = false;
  }
  xtraTo_[x] = (uint8_t)xtraN_;
  xtraKnown_ |= (uint16_t)(1u << x);
  std::memcpy(&w[0x0300 + st], xtraSave_, size);
  std::memcpy(&w[0x0460 + st / 4], xtraSaveHi_, size / 4);
  xtraStart_ = -1;
  if (!w[0x14c8 + x]) spareOwned_ &= (uint16_t)~(1u << x);
}

// Iggy's and Larry's lava: a row of 16 x 16 sprites, X 0 to 240 at one Y
// (their room's own, drawn each frame): carried on into the margins, as
// they come round (the margin's left ones as the row's right end, its right
// ones as its left), in free entries.
void SmwEngine::lavaRow() {
  uint8_t* w = snes_.wram;
  int at[16], y = -1;
  for (int k = 0; k < 16; k++) at[k] = -1;
  for (int e = 0; e < 128; e++) {
    const uint8_t* o = &w[0x0200 + 4 * e];
    if (o[1] == 0xf0 || o[1] < 0xa0 || (o[0] & 15) || !(w[0x0420 + e] & 2) || (w[0x0420 + e] & 1)) continue;
    if (y < 0) y = o[1];
    if (o[1] != y) continue;
    if (at[o[0] >> 4] < 0) at[o[0] >> 4] = e;
  }
  for (int k = 0; k < 16; k++)
    if (at[k] < 0) return;  // (not a whole row)
  int f = 0;
  const auto put = [&](int x, int src) {
    while (f < 128 && w[0x0201 + 4 * f] != 0xf0) f++;
    if (f >= 128) return;
    std::memcpy(&w[0x0200 + 4 * f], &w[0x0200 + 4 * src], 4);
    w[0x0200 + 4 * f] = (uint8_t)x;
    w[0x0420 + f] = (uint8_t)(2 | ((x >> 8) & 1));
    f++;
  };
  for (int k = 1; 16 * k <= extL_ + 15; k++) put(-16 * k & 0x1ff, at[(16 - k % 16) % 16]);
  for (int k = 0; 16 * k < extR_; k++) put(256 + 16 * k, at[k % 16]);
}

// A boss's hall's back wall (see frameStart): sprites the room draws each
// frame, its windows 64 px apart, Morton's and Roy's 3 (and their bricks:
// the pattern 192 px long), Ludwig's 4 with their torches (256 px): carried
// on into the margins, the pattern's copies a length on either side, in
// the free entries left (the windows and torches first, then the bricks;
// not where the room has one already); only those wholly in a margin (one
// touching the 256 px would count towards its sprites per line, see Ppu).
// Put in the PPU's own table once the game's is sent ($00:846A), never the
// game's: its table in these rooms isn't cleared each frame, entries it
// doesn't use kept as they were (copies left there came back the next frame
// in the 4:3 picture, their X's high bit gone: windows over the pillars,
// Mario behind them). The next frame's sending replaces them.
void SmwEngine::hallWall() {
  uint8_t* oam = snes_.ppu.oam;
  const auto hi = [&](int e) { return (oam[512 + (e >> 2)] >> ((e & 3) * 2)) & 3; };
  const auto wall = [&](int e) {
    const uint8_t* o = &oam[4 * e];
    if (o[1] == 0xf0 || (o[3] & 0x31) != 0x01 || !(hi(e) & 2)) return 0;
    switch (o[2]) {
      case 0xc8: return 192;  // (Morton's and Roy's windows)
      case 0xca: return 2;
      case 0xcc: case 0xce: return 1;  // (bricks)
      case 0xc0: return 256;  // (Ludwig's windows, torches)
      case 0xc2: case 0xe0: case 0xe2: case 0xc4: case 0xa4: case 0xe8: case 0xea: return 2;
      case 0xe4: case 0xee: return 1;
    }
    return 0;
  };
  const auto xOf = [&](int e) {
    const int x = oam[4 * e] | ((hi(e) & 1) << 8);
    return x >= 256 + extR_ ? x - 512 : x;
  };
  int len = 0, n = 0, src[128], kind[128];
  for (int e = 0; e < 128; e++) {
    const int k = wall(e);
    if (!k) continue;
    if (k > 2) len = k;
    kind[n] = k;
    src[n++] = e;
  }
  if (!len) return;
  const auto have = [&](int x, const uint8_t* o) {
    for (int i = 0; i < n; i++) {
      const uint8_t* q = &oam[4 * src[i]];
      if (xOf(src[i]) == x && q[1] == o[1] && q[2] == o[2]) return true;
    }
    return false;
  };
  int f = 0;
  for (int pass = 0; pass < 2; pass++)
  for (int i = 0; i < n; i++) {
    if ((kind[i] == 1) != (pass == 1)) continue;
    const int e = src[i];
    const int sx = xOf(e);
    for (int d : {-len, len}) {
      const int nx = sx + d;
      if (nx + 16 <= -extL_ || nx >= 256 + extR_ || (nx > -16 && nx < 256)) continue;
      if (have(nx, &oam[4 * e])) continue;
      while (f < 128 && oam[4 * f + 1] != 0xf0) f++;
      if (f >= 128) return;
      std::memcpy(&oam[4 * f], &oam[4 * e], 4);
      oam[4 * f] = (uint8_t)nx;
      uint8_t& h = oam[512 + (f >> 2)];
      h = (uint8_t)((h & ~(3 << ((f & 3) * 2))) | ((2 | ((nx >> 8) & 1)) << ((f & 3) * 2)));
      f++;
    }
  }
}

// Bowser's roof (see frameStart): the castle's battlements, rows of 16 x 16
// sprites the room draws each frame (tiles $103 and $108, colours $3D, or $0D
// as Bowser swoops in front of them: the
// merlons 48 px apart, a full course, a lower one of 4 and a gap of 2: 96 px
// the lot): carried on into the margins a length or two either side, as the
// PPU's margin-only sprites (Ppu::wideObj) once the game's table is sent: not
// in its free entries, the ending's text takes nearly all 128 and the roof
// went, row by row, as the words came.
void SmwEngine::bowserRoof() {
  uint8_t* oam = snes_.ppu.oam;
  int src[64], n = 0;
  for (int e = 0; e < 128 && n < 64; e++) {
    const uint8_t* o = &oam[4 * e];
    const int h = (oam[512 + (e >> 2)] >> ((e & 3) * 2)) & 3;
    if (o[1] < 0xa0 || o[1] == 0xf0 || h != 2 || (o[0] & 15) || (o[3] & 0xcf) != 0x0d || (o[2] != 0x03 && o[2] != 0x08)) continue;
    bool twice = false;  // (the room draws some of its stones twice)
    for (int i = 0; i < n && !twice; i++) twice = oam[4 * src[i]] == o[0] && oam[4 * src[i] + 1] == o[1];
    if (!twice) src[n++] = e;
  }
  Ppu& ppu = snes_.ppu;
  const auto put = [&](int e, int nx, int ny) {
    if (ppu.wideObjCount >= Ppu::kWideObjMax) return false;
    ppu.wideObj[ppu.wideObjCount++] = Ppu::WideObj{(int16_t)nx, (uint8_t)ny, oam[4 * e + 2], oam[4 * e + 3], true};
    return true;
  };
  // (a turret at either side of the 256 px, where the fight ends and the
  // player stops: a merlon on five courses of the stone, a wall to see)
  int merlon = -1, stone = -1, top = 0xf0;
  for (int i = 0; i < n; i++) {
    const uint8_t* o = &oam[4 * src[i]];
    if (o[2] == 0x03) merlon = src[i], top = std::min<int>(top, o[1]);
    else if (stone < 0) stone = src[i];
  }
  if (merlon >= 0 && stone >= 0)
    for (int x : {-16, 256}) {
      if (x + 16 <= -extL_ || x >= 256 + extR_) continue;
      for (int k = 1; k <= 5; k++)
        if (!put(stone, x, top + 16 - 16 * k)) return;
      if (!put(merlon, x, top - 80)) return;
    }
  for (int i = 0; i < n; i++) {
    const int e = src[i];
    for (int d : {-192, -96, 96, 192}) {
      const int nx = oam[4 * e] + d;
      if (nx + 16 <= -extL_ || nx >= 256 + extR_ || (nx > -16 && nx < 256)) continue;
      if (!put(e, nx, oam[4 * e + 1])) return;
    }
  }
}

// A growing / shrinking pipe's rim (sprite $49, $02:E845): while it's new
// ($1534 not yet negative: the rows it rises into cleared a frame each) it
// draws nothing, and the fade-in ($13) runs no sprites at all: the room
// shows its pipes rimless, the rims popping on a few frames into play (the
// 4:3 picture's as much). Drawn here meanwhile as it draws them ($02:E902:
// $A4 and $A6, 16x16, at its X and X + 16, a pixel above its Y; its colours
// $15F6 | $64), put in free entries of the sprite table just before it's
// sent ($00:8449, in the vblank) and taken out again after (the game's
// table as it was, a frame of its own maybe half made). Which: in the
// fade-in all; once it's played, those the last pack found new, or new the
// frame before (its own rim starts the frame after), and not drawing their
// own; a frame with no pack (the first, a slow one: the table cleared, not
// yet made again) those new. With the wide view only: the 4:3 picture as
// the game has it.
void SmwEngine::pipeRimsPack() {
  rimPacked_ = true;
  rimWant_ = 0;
  if (!level_ || vertical_ || !(extL_ | extR_)) {
    rimJust_ = 0;
    return;
  }
  const uint8_t* w = snes_.wram;
  for (int x = 0; x < 12; x++) {
    const uint16_t bit = (uint16_t)(1 << x);
    if (ram(0x009e + x) != 0x49 || ram(0x14c8 + x) != 8) {
      rimJust_ &= (uint16_t)~bit;
      continue;
    }
    const bool fresh = !(ram(0x1534 + x) & 0x80);
    const int o = ram(0x15ea + x);
    const bool own = w[0x0302 + o] == 0xa4 && w[0x0301 + o] != 0xf0;
    if ((fresh || (rimJust_ & bit)) && !own) rimWant_ |= bit;
    rimJust_ = fresh ? (uint16_t)(rimJust_ | bit) : (uint16_t)(rimJust_ & ~bit);
  }
}

void SmwEngine::pipeRimsSend(bool after) {
  uint8_t* w = snes_.wram;
  if (after) {
    for (int i = 0; i < rimN_; i++) {
      const int e = rimSave_[i].e;
      std::memcpy(&w[0x0200 + 4 * e], rimSave_[i].oam, 4);
      w[0x0400 + (e >> 2)] = rimSave_[i].hi;
    }
    rimN_ = 0;
    return;
  }
  rimN_ = 0;
  const bool packed = rimPacked_;
  rimPacked_ = false;
  const uint8_t mode = ram(kMode);
  if (!level_ || vertical_ || !(extL_ | extR_) || (mode != 0x13 && mode != 0x14)) return;
  const int camX = ram16(kCamX), camY = ram16(kCamY);
  int e = 0;
  for (int x = 0; x < 12; x++) {
    if (ram(0x009e + x) != 0x49 || ram(0x14c8 + x) != 8) continue;
    const bool fresh = !(ram(0x1534 + x) & 0x80);
    const bool want = mode == 0x13 ? true : packed ? ((rimWant_ >> x) & 1) != 0 : fresh;
    if (!want) continue;
    const int sx = (ram(0x00e4 + x) | ram(0x14e0 + x) << 8) - camX;
    const int sy = (ram(0x00d8 + x) | ram(0x14d4 + x) << 8) - camY - 1;
    if (sx < -extL_ - 32 || sx >= 256 + extR_ || sy < -16 || sy >= 224) continue;
    const uint8_t attr = (uint8_t)(ram(0x15f6 + x) | ram(0x0064));
    for (int k = 0; k < 2; k++) {
      while (e < 128 && w[0x0201 + 4 * e] != 0xf0) e++;
      if (e >= 128 || rimN_ >= kMaxRims) return;
      RimSave& r = rimSave_[rimN_++];
      r.e = (uint8_t)e;
      std::memcpy(r.oam, &w[0x0200 + 4 * e], 4);
      r.hi = w[0x0400 + (e >> 2)];
      const int px = (sx + 16 * k) & 0x1ff, b = (e & 3) * 2;
      w[0x0200 + 4 * e] = (uint8_t)px;
      w[0x0201 + 4 * e] = (uint8_t)sy;
      w[0x0202 + 4 * e] = (uint8_t)(k ? 0xa6 : 0xa4);
      w[0x0203 + 4 * e] = attr;
      w[0x0400 + (e >> 2)] = (uint8_t)((w[0x0400 + (e >> 2)] & ~(3 << b)) | ((((px >> 8) & 1) | 2) << b));
      e++;
    }
  }
}

void SmwEngine::extraPack() {
  xtraKnown_ = 0;
  if (!xtraN_) return;
  uint8_t* w = snes_.wram;
  int free[kXtraOam], n = 0;
  for (int e = 127; e >= 0 && n < xtraN_; e--)
    if (w[0x0201 + 4 * e] == 0xf0) free[n++] = e;
  for (int k = 0; k < n; k++) {
    const int e = free[n - 1 - k];  // (in their own order, behind the rest)
    std::memcpy(&w[0x0200 + 4 * e], &xtraOam_[4 * k], 4);
    w[0x0420 + e] = xtraHi_[k] & 3;
  }
  xtraN_ = 0;
}

// A Wiggler in a spare slot: its path buffer one no other Wiggler's slot & 3
// picks (spares in slot order, from the fourth down), see $02:F011.
int SmwEngine::spareWigglerBuffer(int x) const {
  int used = 0;
  for (int s = 0; s < 12; s++)
    if (ram(0x14c8 + s) && ram(0x009e + s) == 0x86 && !spareHeld(s)) used |= 1 << (s & 3);
  for (int s = 0; s < 12; s++) {
    if (!spareHeld(s) || ram(0x009e + s) != 0x86) continue;
    int b = 3;
    while (b > 0 && (used >> b & 1)) b--;
    used |= 1 << b;
    if (s == x) return b;
  }
  return x & 3;
}

// The frame's sprite table, before it's packed ($00:8494): a level sprite's
// tile further out than the PPU's 9-bit X can place (see Ppu: [split - 512,
// split)) would show on the other side, wrapped. Most of them go through
// FinishOAMWrite (see onExec), but not all: the one-tile routine ($01:9F0D,
// a kicked shell's) takes X bit 8 from the off-screen flag ($15A0), and a
// shell kicked past the right edge showed at the left. Each sprite's tiles
// (its OAM slots from $15EA, up to the next sprite's) are near its X (within
// 256 px), which tells where each was meant to be: one shown elsewhere is
// hidden. (The entry right before the next sprite's own may be the next
// one's: a jumping piranha plant, $4F, draws its head there, $15EA - 4: it
// was taken for the sprite before's, a Spike Top far off in the margin, and
// hidden, only its leaves left, Donut Secret 2. That one hidden only when
// it's out of place for both.) Its entries start where its turn began: some
// move $15EA on past those they've drawn and draw the rest from there (the
// Volcano Lotus, +8 at $02:E061: its leaves were taken for the sprite
// before's, far off in the margin, and hidden, Donut Plains 1, user); one
// moved further, or back, has been given a place of its own.
void SmwEngine::hideWrapped() {
  uint8_t* w = snes_.wram;
  const int cam = ram16(kCamX);
  const int split = 256 + extR_ + std::max(0, 256 - extL_ - extR_) / 2;
  uint8_t start[12];
  for (int s = 0; s < 12; s++) {
    const int moved = w[0x15ea + s] - turnOam_[s];
    start[s] = ((turnSeen_ >> s) & 1) && moved > 0 && moved <= 0x14 ? turnOam_[s] : w[0x15ea + s];
  }
  turnSeen_ = 0;
  // (a spare slot's sprites aren't in its entries: see extraTurn. A slot
  // emptied this frame too: a dying Koopa falling past the right edge is
  // drawn once more, then erased off-screen; its last tile showed wrapped
  // at the left edge, the shell kick's row of them each in turn.)
  for (int s = 0; s < 12; s++) {
    if ((!w[0x14c8 + s] && !hideLive_[s]) || spareHeld(s)) continue;
    const int st = start[s];
    int end = std::min(st + 0x50, 0x100), next = -1;
    bool shared = false;
    for (int t = 0; t < 12; t++) {
      if (t == s || spareHeld(t)) continue;
      const int o = start[t];
      if (o == st) shared |= w[0x14c8 + t] != 0;
      else if (o > st && o < end) end = o, next = t;
    }
    if (shared) continue;
    const auto originOf = [&](int t) { return (int)(int16_t)(uint16_t)((w[0x00e4 + t] | w[0x14e0 + t] << 8) - cam); };
    const int origin = originOf(s);
    const bool other = next >= 0 && w[0x14c8 + next];
    const int origin2 = other ? originOf(next) : origin;
    const auto placed = [&](int v, int o) {  // (where the PPU shows it is where it's meant, near o)
      int meant = v;
      while (meant - o > 256) meant -= 512;
      while (o - meant > 256) meant += 512;
      return meant == (v >= split ? v - 512 : v);
    };
    for (int i = st; i + 3 < end; i += 4) {
      if (w[0x0301 + i] == 0xf0) continue;
      const int v = w[0x0300 + i] | (w[0x0460 + (i >> 2)] & 1) << 8;
      // (the next one's only in the entry right before its own: a kicked
      // shell's tile gone off the right edge, wrapped round to the left,
      // showed there when the next sprite was in the left margin)
      if (!placed(v, origin) && !(i == end - 4 && placed(v, origin2))) w[0x0301 + i] = 0xf0;
    }
  }
  for (int s = 0; s < 12; s++) hideLive_[s] = w[0x14c8 + s];
}

// (bx: the block's column. The pipes' blocks ($133-$13A) take their tiles,
// so their colours, from the screen they're on: the game points them at one
// of four sets ($05:8776, by the screen's number mod 4) before it draws each
// column ($05:87AD), so the table holds whichever set it drew last.)
uint16_t SmwEngine::blockTile(int b, int dx, int dy, int bx) const {
  b &= 0x1ff;
  uint16_t p = ram16(kMap16Ptr + 2 * b);
  const std::vector<uint8_t>& rom = snes_.rom;
  if (bx >= 0 && b >= 0x133 && b <= 0x13a) {
    const size_t t = fileOf(0x058776) + 2 * ((bx >> 4) & 3);
    if (t + 1 < rom.size()) p = (uint16_t)((rom[t] | rom[t + 1] << 8) + 8 * (b - 0x133));
  }
  const size_t o = ((size_t)0x0d << 15) + (p & 0x7fff) + 2 * (dx * 2 + dy);
  return o + 1 < rom.size() ? (uint16_t)(rom[o] | (rom[o + 1] << 8)) : 0;
}

void SmwEngine::planFill() {
  const int cols = width_ / 16;
  planRows(0, fill_);
  if (layer2Level_) planRows(kL2Cols, fill2_);  // (a layer 2 level's own: see fetchWideTile)
  // (A building narrower than 8 columns at the edge, its rows repeating
  // across it, see planRows: its rows that don't (its door, a sign), and its
  // bands (one block repeating), as the repeat next to them inward, its posts
  // carried on through them, as wide as the most of the others.)
  for (int side = 0; side < 2; side++) {
    int in[kRows][16], wide[kRows], count[5] = {};
    for (int by = 0; by < kRows; by++) {
      for (int k = 0; k < 16; k++) in[by][k] = block(side == 0 ? std::min(k, cols - 1) : std::max(cols - 1 - k, 0), by);
      wide[by] = 0;
      while (wide[by] < 16 && in[by][wide[by]] != 0x25) wide[by]++;
      const FillRow& f = fill_[side][by];
      if (f.p >= 2 && f.p <= 4 && wide[by] < 8 && wide[by] >= 2 * f.p) count[f.p]++;
    }
    int p = 0;
    for (int q = 2; q <= 4; q++)
      if (count[q] >= 3 && count[q] > count[p]) p = q;
    if (!p) continue;
    int w = 0;  // (the building's width: those rows')
    for (int by = 0; by < kRows && !w; by++)
      if (fill_[side][by].p == p && wide[by] < 8 && wide[by] >= 2 * p) w = wide[by];
    for (int by = 0; by < kRows; by++) {
      FillRow& f = fill_[side][by];
      if ((f.p && f.p != 1) || wide[by] != w) continue;  // (a band across it as well: its posts through it)
      f.p = p;
      for (int d = 0; d < p; d++) f.b[d] = (int16_t)in[by][p + ((-1 - d) % p + p) % p];
    }
  }
  // A room ending with a thin wall (a ghost house's, a castle's, a cave's:
  // the edge column one block down six rows or more, the room open inside it
  // in most): more of it past the edge, down through the floor it stands on
  // (not the floor carried on out past the wall, as the 4:3 screen never
  // shows).
  // (a row of one block carried on, r, as ground: the ground's own body, not
  // its surface, the next row on (dir) if it's another such that goes on two
  // rows at least (the floor's top $100 over its ground $03F); not one below
  // that's another room's ceiling)
  const auto body = [](const FillRow* rs, int r, int dir) {
    const int s = r + dir, t = r + 2 * dir;
    if (s < 0 || s >= kRows || t < 0 || t >= kRows) return r;
    return rs[s].p == 1 && rs[t].p == 1 && rs[s].b[0] == rs[t].b[0] && rs[s].b[0] != rs[r].b[0] ? s : r;
  };
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1, step = side == 0 ? 1 : -1;
    FillRow rows[kRows];  // (the rows as planRows left them: not a wall above's, just filled)
    std::copy(fill_[side], fill_[side] + kRows, rows);
    for (int y = 0; y < kRows;) {
      const int b = block(edge, y);
      int y1 = y, open = 0;
      while (y1 < kRows && block(edge, y1) == b) open += block(edge + step, y1++) == 0x25;
      if (b != 0x25 && y1 - y >= 6 && open * 3 >= (y1 - y) * 2) {
        // (the wall's own body, not its face: the rock or ground a row of one
        // block carried on above or below it, the nearest, along the edge
        // column as long as that stays solid (past a corner, past more of the
        // wall in another face: a cave's shaft wall, $151 over $14C, its
        // corner, the ground), as solid past it; else the wall's block itself)
        int m = -1;
        bool up = true, down = true;
        for (int d = 1; d < kRows && m < 0 && (up || down); d++) {
          const int a = y - d, c = y1 - 1 + d;
          up = up && a >= 0 && (d <= 3 || block(edge, a) != 0x25);  // (within 3 as before, past a gap too)
          down = down && c < kRows && (d <= 3 || block(edge, c) != 0x25);
          if (up && rows[a].p == 1 && !rows[a].end) m = rows[body(rows, a, -1)].b[0];
          else if (down && rows[c].p == 1 && !rows[c].end && block(edge, c) != b) m = rows[body(rows, c, 1)].b[0];
        }
        // (its corners, the floor under it: the edge's blocks either end of it)
        int first = y, last = y1 - 1;
        if (y1 < kRows && block(edge, y1) != 0x25) last = y1;
        // (and on down to the level's bottom when there's nothing at the edge
        // under that floor: the room's open below it, past the wall outside
        // it; the other wall going all the way down, Donut Ghost House's
        // room, $160 over its floor $10A, the pillars under it)
        {
          int r = last + 1;
          while (r < kRows && block(edge, r) == 0x25) r++;
          if (r == kRows && last + 1 < kRows && last > y1 - 1) last = kRows - 1;
        }
        if (m >= 0 && y > 0 && block(edge, y - 1) != 0x25 && fill_[side][y - 1].p != 1) first = y - 1;
        for (int r = first; r <= last; r++) {
          FillRow& f = fill_[side][r];
          f = FillRow{};
          f.p = 1;
          f.b[0] = (int16_t)(m >= 0 ? m : b);
        }
      }
      y = y1;
    }
  }
  // A level opening (or closing) with a wall, its edge column filled top to
  // bottom in the rows shown as it starts (a castle's, a cave's, a pipe
  // room's: the rows above and below a room may be empty): the wall carried on, its rows that aren't
  // a pattern (its face) filled with its material, the block the rows that
  // are carry on most (the castle's stripes, the cave's rock).
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1;
    const int r0 = std::clamp(camY_ >> 4, 0, kRows - 1), r1 = std::clamp((camY_ + 223) >> 4, 0, kRows - 1);
    // (and thin, a boundary: in a third of those rows at least (a pipe may
    // hang beside it) the column inside it
    // another, even space (air, a castle's background), not a building or a
    // hill touching the edge, its blocks running on inward)
    // (a pipe standing against the wall, $133-$13A: the columns past it)
    const int step = side == 0 ? 1 : -1;
    const auto isPipe = [](int b) { return b >= 0x133 && b <= 0x13a; };
    bool wall = true;
    int thin = 0, floorRow = -1;
    std::map<int, int> material;
    for (int by = 0; by < kRows; by++) {
      int k = 1;
      while (k < 6 && isPipe(block(edge + step * k, by))) k++;
      const int a = block(edge + step * k, by), b = block(edge + step * (k + 1), by);
      if (by >= r0 && by <= r1) {
        wall = wall && block(edge, by) != 0x25;
        thin += a != block(edge, by) && a == b;
      }
      if (a == 0x25 && by >= r0) floorRow = by;  // (the room's lowest open row)
      const FillRow& f = fill_[side][by];
      if (f.p == 1 && !f.end) material[f.b[0]]++;
    }
    if (!wall || thin * 3 < r1 - r0 + 1 || material.empty()) continue;
    // (its material: the ground under the room's floor, the first row
    // below it carried on as one block; else the commonest such)
    int m = -1, n = 0;
    for (auto& kv : material)
      if (kv.second > n) m = kv.first, n = kv.second;
    // (the ground's own, not the floor's top: see body)
    for (int by = floorRow + 1; floorRow >= 0 && by < kRows; by++)
      if (fill_[side][by].p == 1 && !fill_[side][by].end) {
        m = fill_[side][body(fill_[side], by, 1)].b[0];
        break;
      }
    for (int by = 0; by < kRows; by++) {
      FillRow& f = fill_[side][by];
      if (f.p == 0 || f.end || f.mirror) f = FillRow{}, f.p = 1, f.b[0] = (int16_t)m;  // (a floor's carried on into the wall: its material there)
    }
  }
  // A room framed by a thick wall (a bonus room's, Donut Plains 3's: the
  // edge column $153 in every row, its faces $155 / $15C inside it, a pipe
  // through it): more of the wall, in the rows still empty, and in those the
  // stones above took it for (the wall and its face, $153 $155, a stone's
  // start and end two blocks long). (The edge column solid in every row
  // shown and the one ground block in two thirds of all of them, or of those
  // shown: the Green Switch Palace's first room has none in its top rows,
  // never shown; an underwater level's end, its rock $165 down two thirds
  // of the rows, not two thirds of those shown.)
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1;
    const int r0 = std::clamp(camY_ >> 4, 0, kRows - 1), r1 = std::clamp((camY_ + 223) >> 4, 0, kRows - 1);
    const auto ground = [](int b) { return b >= 0x100 && b < 0x200 && (b < 0x111 || b > 0x13f); };
    const auto pipe = [](int b) { return b >= 0x133 && b <= 0x13f; };
    std::map<int, int> all, shown;
    bool solid = true;
    for (int by = 0; by < kRows; by++) {
      const int b = block(edge, by);
      const bool in = by >= r0 && by <= r1;
      if (in) solid = solid && b != 0x25;
      if (ground(b)) all[b]++, shown[b] += in;
    }
    const auto most = [](const std::map<int, int>& m, int* n) {
      int e = -1;
      *n = 0;
      for (auto& kv : m)
        if (kv.second > *n) e = kv.first, *n = kv.second;
      return e;
    };
    int nAll, nShown;
    const int eAll = most(all, &nAll), eShown = most(shown, &nShown);
    const int e = nAll * 3 >= kRows * 2 ? eAll : nShown * 3 >= (r1 - r0 + 1) * 2 ? eShown : -1;
    if (!solid || e < 0) continue;
    const bool castle = ram(0x1931) == 0x01 || ram(0x1931) == 0x0b;  // (its tilesets)
    for (int by = 0; by < kRows; by++) {
      FillRow& f = fill_[side][by];
      const int b = block(edge, by);
      const bool stone = f.p == 8 && b == e && f.b[7] == e && !castle;  // (a two-block stone, see planRows; a castle's are)
      if ((f.p == 0 || f.end || f.mirror || stone) && (b == e || pipe(b))) {  // (end, mirror: the later rules', the wall's first)
        f = FillRow{};
        f.p = 1;
        f.b[0] = (int16_t)e;
      }
    }
  }
  // A ledge at the edge: the edge column's ground blocks from a top (air
  // over it) down to the ground carried on under it, rows the rules above
  // left empty (no pattern: one column of ledge, a pipe standing beside it;
  // Donut Plains 2's goal room, $148 / $14C over $1E4, the floor $100 / $03F).
  // Carried on as more of the ground: its top the floor's surface (the
  // commonest block inward in the ledge's last row), the rest the ground's
  // body. (Ground blocks: page 1 but the question, turn and used blocks and
  // the pipes, upright and sideways, $111-$13F: a pipe out of the edge,
  // rooms $0D6 / $0E1 / $0EF, isn't carried on.)
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1, step = side == 0 ? 1 : -1;
    const auto ground = [](int b) { return b >= 0x100 && b < 0x200 && (b < 0x111 || b > 0x13f); };
    for (int y = 1; y < kRows; y++) {
      if (!ground(block(edge, y)) || block(edge, y - 1) != 0x25 || fill_[side][y].p) continue;
      // (through the floor's row too, a floor's end carried on from inward
      // (see planRows): the ledge stands on it, its corner at the edge ($1E4),
      // the floor's top not run on through the ledge's ground)
      int y1 = y;
      while (y1 < kRows && ground(block(edge, y1)) && (!fill_[side][y1].p || (fill_[side][y1].end && fill_[side][y1].p == 1))) y1++;
      if (y1 >= kRows || fill_[side][y1].p != 1 || fill_[side][y1].end || y1 - y < 2 || y1 - y > 12) {
        y = y1;
        continue;
      }
      std::map<int, int> inward;
      for (int k = 1; k <= 8; k++) {
        const int b = block(std::clamp(edge + step * k, 0, cols - 1), y1 - 1);
        if (ground(b)) inward[b]++;
      }
      const int body0 = fill_[side][body(fill_[side], y1, 1)].b[0];
      int top = body0, n = 0;
      for (auto& kv : inward)
        if (kv.second > n) top = kv.first, n = kv.second;
      for (int r = y; r < y1; r++) {
        FillRow& f = fill_[side][r];
        f = FillRow{};
        f.p = 1;
        f.b[0] = (int16_t)(r == y ? top : body0);
      }
      y = y1;
    }
  }
  // A thick wall the level ends (or starts) with: the edge column one block
  // 6 rows or more, the column inside it the same block (two thick at least:
  // the sunken ghost ship's brick end, three bricks thick, the room inside
  // it); those rows that block, solid, past the edge (the thin wall's rule
  // above wants room inside it, open: not here).
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1, in1 = side == 0 ? std::min(1, cols - 1) : std::max(cols - 2, 0);
    for (int y = 0; y < kRows;) {
      const int b = block(edge, y);
      int y1 = y;
      while (y1 < kRows && block(edge, y1) == b && block(in1, y1) == b) y1++;
      if (b != 0x25 && y1 - y >= 6)
        for (int r = y; r < y1; r++) {
          FillRow& f = fill_[side][r];
          if (f.p && !f.end && !f.mirror) continue;
          f = FillRow{};
          f.p = 1;
          f.b[0] = (int16_t)b;
        }
      y = std::max(y1, y + 1);
    }
  }
  // A level ending (or starting) in solid ground the whole height, the edge
  // column never open, top to bottom (a cave's or an underwater level's rock
  // with a pipe or a step at its foot, no one pattern): the rows the rules
  // above left empty that rock too, the commonest one block carried on
  // there, not water showing through under the rows that were. And water or
  // lava at the edge ($000-$005: a level starting in a lake, a pipe standing
  // in it): its block carried on, the pipe's or the shore's pattern not
  // needed.
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1;
    bool solid = true;
    std::map<int, int> mat;
    for (int by = 0; by < kRows; by++) {
      solid = solid && block(edge, by) != 0x25;
      const FillRow& f = fill_[side][by];
      if (f.p == 1 && !f.end) mat[f.b[0]]++;
    }
    int m = -1, n = 0;
    for (auto& kv : mat)
      if (kv.second > n) m = kv.first, n = kv.second;
    for (int by = 0; by < kRows; by++) {
      FillRow& f = fill_[side][by];
      if (f.p) continue;
      const int b = block(edge, by);
      if (b <= 0x005) {
        f.p = 1;
        f.b[0] = (int16_t)b;
      } else if (solid && m >= 0) {
        f.p = 1;
        f.b[0] = (int16_t)m;
      }
    }
  }
  // A cave wall's foot at the edge, its lower corner there ($14F at the left
  // end, $14D at the right: air under it, Chocolate Secret's goal room, the
  // wall over its exit pipe): the wall carried on past it as rock has its
  // underside in that row, $14E (what these corners stand next to in every
  // cave), not rock down to the pipe with no outline (user).
  if (ram(0x1931) == 0x03 || ram(0x1931) == 0x09)
    for (int side = 0; side < 2; side++) {
      const int edge = side == 0 ? 0 : cols - 1;
      for (int by = 1; by < kRows; by++) {
        FillRow& f = fill_[side][by];
        if (block(edge, by) != (side == 0 ? 0x14f : 0x14d) || f.p != 1 || f.end || f.mirror) continue;
        if (fill_[side][by - 1].p != 1 || block(edge, by - 1) == 0x25) continue;  // (the wall over it carried on)
        if (f.b[0] != 0x03f && f.b[0] != 0x165) continue;  // (as rock: not a pipe's row, level $009's end)
        f.b[0] = 0x14e;
      }
    }
  // A cave ledge that ends at the level's end, its own side there (its
  // outer corner $14D at the left end, $14F at the right, under its side
  // $14B / $150 / $145, or $14C / $151 / $148): nothing past it. Its
  // underside's row, the corner and then one block repeating, was carried on
  // alone, a strip of outline in the margin's bottom row under open water
  // (level $011's start, user).
  if (ram(0x1931) == 0x03 || ram(0x1931) == 0x09)
    for (int side = 0; side < 2; side++) {
      const int edge = side == 0 ? 0 : cols - 1;
      for (int by = 1; by < kRows; by++) {
        const int b = block(edge, by), u = block(edge, by - 1);
        const bool faced = side == 0 ? (u == 0x14b || u == 0x150 || u == 0x145) : (u == 0x14c || u == 0x151 || u == 0x148);
        if (b != (side == 0 ? 0x14d : 0x14f) || !faced || fill_[side][by - 1].p) continue;
        fill_[side][by] = FillRow{};
      }
    }
  // A pipe lying across the edge (its body, $13D over $13E: an exit pipe a
  // room opens with, one through a bonus room's wall): carried on to the
  // margin's end, the way it goes off the 256 px. Last, so the rules above
  // never take it for a wall's material.
  for (int side = 0; side < 2; side++) {
    const int edge = side == 0 ? 0 : cols - 1;
    for (int by = 0; by < kRows; by++) {
      const int b = block(edge, by);
      if (b != 0x13d && b != 0x13e) continue;
      FillRow& f = fill_[side][by];
      f = FillRow{};
      f.p = 1;
      f.b[0] = (int16_t)b;
    }
  }
  latticeFill();
  frontFill();
}

// A room built as a lattice, the same 8 columns over and over (a castle hall
// of hanging carpets on ledges, each 3 blocks and a gap, two tiers of them
// out of step): the rows' own patterns, each worked out alone, don't go
// together there (a carpet's top row carried on without its cloth, the floor
// under the player not at all, 4 of one block then a carpet's foot). When
// most of the rows with anything in them repeat every 8 columns at an end,
// and some were left out, every row there is carried on the same way, the
// 8 columns at the end shifted out whole: what's past the end is one more
// bay of the hall.
void SmwEngine::latticeFill() {
  const int cols = width_ / 16;
  latticeStat_[0] = latticeStat_[1] = 0;
  if (cols < 32) return;
  for (int side = 0; side < 2; side++) {
    const auto in = [&](int k, int by) { return block(side == 0 ? k : cols - 1 - k, by); };
    int made = 0, same = 0, left = 0;
    for (int by = 0; by < kRows; by++) {
      bool flat = true, rep = true;
      for (int k = 1; k < 8; k++) flat = flat && in(k, by) == in(0, by);
      if (flat) continue;
      for (int k = 0; k < 8; k++) rep = rep && in(k, by) == in(k + 8, by);
      made++;
      if (rep) same++;
      if (!fill_[side][by].p) left++;
    }
    latticeStat_[side] = made << 16 | same << 8 | left;
    if (made < 8 || same < 6 || same * 5 < made * 2 || left < 3) continue;
    for (int by = 0; by < kRows; by++) {
      FillRow& f = fill_[side][by];
      f = FillRow{};
      f.p = 8;
      for (int d = 0; d < 8; d++) f.b[d] = (int16_t)in(7 - d, by);
      f.open = in(0, by) == 0x25;
    }
  }
}

// Each row's pattern at either end (columns from off: a layer 2 level's are
// kL2Cols on, see layer2Level_).
void SmwEngine::planRows(int off, FillRow (*out)[kRows]) {
  const int cols = width_ / 16;
  int piece[2][kRows] = {};  // (a row carried on as pieces: their length, see below)
  bool strong[2][kRows] = {};  // (... as a pattern over the 8 columns nearest the edge)
  for (int side = 0; side < 2; side++)
    for (int by = 0; by < kRows; by++) {
      // (the row from the edge inward)
      int in[16];
      for (int k = 0; k < 16; k++) in[k] = block(off + (side == 0 ? std::min(k, cols - 1) : std::max(cols - 1 - k, 0)), by);
      FillRow& f = out[side][by];
      f = FillRow{};
      f.open = in[0] == 0x25;
      if (f.open) {
        // (air at the edge; but under a row carried on, one repeating over
        // the 8 columns nearest it, something in it: a floor's posts)
        if (by == 0 || !out[side][by - 1].p) continue;
        for (int p = 1; p <= 4 && !f.p; p++) {
          bool ok = true, some = false;
          for (int k = 0; k < 8; k++) some = some || in[k] != 0x25;
          for (int k = 0; k + p < 8 && ok; k++) ok = in[k] == in[k + p];
          if (!ok || !some) continue;
          f.p = p;
          strong[side][by] = true;
          for (int d = 0; d < p; d++) f.b[d] = (int16_t)in[((-1 - d) % p + p) % p];
        }
        if (f.p) f.open = false;
        continue;
      }
      // (over the 8 columns nearest the edge; else a 1-2 block one over the
      // 5 nearest, a slope or a step coming up behind them; else, a building
      // narrower than 8 columns at the edge (open past it), one repeating
      // twice across it: a ghost house's face, its windows every third)
      int wide = 1;
      while (wide < 16 && in[wide] != 0x25) wide++;
      for (int t = 0; t < 9 && !f.p; t++) {
        const int p = t < 4 ? t + 1 : t < 6 ? t - 3 : t - 4;
        const int len = t < 4 ? 8 : t < 6 ? 5 : wide;
        if (t >= 6 && (wide >= 8 || wide < 2 * p)) continue;
        bool ok = true;
        for (int k = 0; k + p < len && ok; k++) ok = in[k] == in[k + p];
        if (!ok) continue;
        f.p = p;
        strong[side][by] = t < 4;
        // (outward: column -d continues the pattern, block (-1 - d) mod p inward)
        for (int d = 0; d < p; d++) f.b[d] = (int16_t)in[((-1 - d) % p + p) % p];
      }
      // (else a row of pieces three blocks make, its start, middle (as many as
      // it's long) and end, the next starting after it, its first at the edge:
      // a castle's ceiling stones, a course's rows each such, the same length
      // at the edge. Carried on as such, each the edge one's length: the
      // courses stay whole.)
      // (not a platform's end, air above and below it at the edge: a
      // mushroom's cap the level starts on, carried on as another cap
      // floating in the margin, its stem nowhere)
      const bool mass = (by > 0 && block(off + (side == 0 ? 0 : cols - 1), by - 1) != 0x25) ||
                        (by + 1 < kRows && block(off + (side == 0 ? 0 : cols - 1), by + 1) != 0x25);
      if (!f.p && mass) {
        // (the edge's piece: its start on the left, its end on the right;
        // far its other end, inward)
        const int s = side == 0 ? in[0] : in[0] - 2, mid = s + 1, far = side == 0 ? s + 2 : s;
        int k = 1;
        while (k < 15 && in[k] == mid) k++;
        // (whole at the edge, whatever is past it: the next stone (this
        // course's or another's), the room (a wall of such stones the room
        // ends with), a door)
        if (k <= 15 && in[k] == far) {  // (up to 16 long: a slab a screen wide)
          // (as long as the edge one; a wall of stones two blocks thin: big
          // ones, eight, a margin's across, not a row of thin ones)
          const int w = k + 1 <= 2 ? 8 : k + 1;
          f.p = w;
          // (outward: the next piece the other way round from the edge one)
          f.b[0] = (int16_t)far;
          for (int d = 1; d < w - 1; d++) f.b[d] = (int16_t)mid;
          f.b[w - 1] = (int16_t)in[0];
          piece[side][by] = w;
        }
      }
      // (else the edge block an end, the row past it one repeating over the
      // 8 columns after it: a floor's end piece the level starts or ends on
      // (a ghost house's boards), the floor carried on, not stopped there;
      // only one held up, the row under it repeating over the 8 columns
      // nearest the edge with something in it (its posts, its ground): not a
      // mushroom's cap or a ledge, carried on into the air)
      bool held = false;
      if (!f.p && by + 1 < kRows) {
        int under[8];
        bool some = false;
        for (int k = 0; k < 8; k++) {
          under[k] = block(off + (side == 0 ? std::min(k, cols - 1) : std::max(cols - 1 - k, 0)), by + 1);
          some = some || under[k] != 0x25;
        }
        for (int p = 1; p <= 4 && some && !held; p++) {
          bool ok = true;
          for (int k = 0; k + p < 8 && ok; k++) ok = under[k] == under[k + p];
          held = ok;
        }
      }
      // (or a ghost house's ($1931 5): its boards a floor wherever they are,
      // nothing under them needed (a room's floor over the dark))
      if (!f.p && !held && ram(0x1931) == 0x05 && in[1] >= 0x10a && in[1] <= 0x10c) held = true;
      if (!f.p && held) {
        for (int p = 1; p <= 4 && !f.p; p++) {
          bool ok = in[1] != 0x25;
          for (int k = 1; k + p < 9 && ok; k++) ok = in[k] == in[k + p];
          if (!ok) continue;
          f.p = p;
          f.end = true;
          strong[side][by] = true;
          // (outward: column -1 - d continues it from column 1 inward)
          for (int d = 0; d < p; d++) f.b[d] = (int16_t)in[1 + ((-2 - d) % p + p) % p];
        }
        // (a ghost house's boards shorter than that, 3 at least past the end
        // piece before its other end: the board carried on)
        if (!f.p && ram(0x1931) == 0x05 && in[1] >= 0x10a && in[1] <= 0x10c && in[2] == in[1] && in[3] == in[1]) {
          f.p = 1;
          f.end = true;
          strong[side][by] = true;
          f.b[0] = (int16_t)in[1];
        }
      }
    }
  // (a band's fringe: under rows of one block across (a forest's canopy,
  // two or more), its edge ragged, no pattern over 8 columns (its scallops
  // of all widths, a vine hanging): the edge mirrored, each tile flipped,
  // its arcs and vines as natural that way; down as far as what hangs from
  // it goes on, not what stands apart (a coin, a block))
  // (both these, the band's fringe and what hangs under a row of pieces:
  // outdoors, not a castle's ($1931 1 / $0B: its fences and its arches under
  // a ceiling's stones, copied into the margin))
  const bool indoorCastle = ram(0x1931) == 0x01 || ram(0x1931) == 0x0b;
  for (int side = 0; side < 2 && !indoorCastle; side++)
    for (int by = 1; by + 1 < kRows; by++) {
      const FillRow& a = out[side][by - 1];
      const FillRow& c = out[side][by];
      if (!(a.p == 1 && c.p == 1 && a.b[0] == c.b[0]) || (out[side][by + 1].p == 1 && out[side][by + 1].b[0] == c.b[0]))
        continue;
      // (not a ceiling over a wall: the edge column solid on down under it,
      // 4 rows or more (a pipe room's rock, its pipe beside the wall): the
      // wall rules' (see planFill), not mirrored, a pipe in the margin)
      {
        const int ec = side == 0 ? off : off + cols - 1;
        int solid = 0;
        while (by + 1 + solid < kRows && block(ec, by + 1 + solid) != 0x25) solid++;
        if (solid >= 4) continue;
      }
      bool hang[16];
      for (int k = 0; k < 16; k++) hang[k] = true;
      for (int r = by + 1; r < kRows && !strong[side][r]; r++) {
        int row[16];
        bool any = false;
        for (int k = 0; k < 16; k++) {
          row[k] = block(side == 0 ? off + std::min(k, cols - 1) : off + std::max(cols - 1 - k, 0), r);
          hang[k] = hang[k] && row[k] != 0x25;
          any = any || hang[k];
        }
        if (!any) break;
        FillRow& f = out[side][r];
        f = FillRow{};
        f.p = 16;
        f.mirror = true;
        for (int d = 0; d < 16; d++) f.b[d] = (int16_t)(hang[d] ? row[d] : 0x25);
        piece[side][r] = 0;
      }
    }
  // (what hangs under such a row, as under the edge's piece: a mushroom's
  // stalk under its cap, each column under it down as far as it goes on
  // from the cap; carried on with the cap, each copy its own stalk, not a
  // cap in the air. Not what stands apart below it, the next one's cap.)
  for (int side = 0; side < 2 && !indoorCastle; side++)
    for (int by = 0; by + 1 < kRows; by++) {
      const int w = piece[side][by];
      if (!w) continue;
      bool hang[16];
      for (int k = 0; k < w; k++) hang[k] = true;
      // (not the edge column itself: a room's side wall under its ceiling's
      // stones (Lemmy's), copied as pillars every stone's length)
      hang[0] = false;
      for (int r = by + 1; r < kRows && !out[side][r].p; r++) {
        int row[16];
        bool any = false;
        for (int k = 0; k < w; k++) {
          row[k] = block(off + (side == 0 ? std::min(k, cols - 1) : std::max(cols - 1 - k, 0)), r);
          hang[k] = hang[k] && row[k] != 0x25;
          any = any || hang[k];
        }
        if (!any) break;
        FillRow& f = out[side][r];
        f.p = w;
        f.end = true;  // (a wall's rules' over it: under a pipe at a wall, the wall's)
        for (int d = 0; d < w; d++) f.b[d] = (int16_t)(hang[w - 1 - d] ? row[w - 1 - d] : 0x25);
      }
    }
  // (a castle's stone at the edge, $15D-$165 (its slabs' pieces, the middle
  // $161), in two thirds of the rows or more, the rest open: the level
  // starts or ends in the castle's wall, its passages and rooms opening off
  // the edge; the margin that wall, solid, its passages closed (Mario can't
  // go past the edge), the stone's face, $162 / $160, where one opens on
  // it)
  // (in a castle's tilesets only, $1931 1 / $0B: elsewhere those blocks a
  // cave's rock, a ghost house's wall; its slabs' edge pieces, two kinds at
  // least, not one block all the way)
  const bool castleSet = ram(0x1931) == 0x01 || ram(0x1931) == 0x0b;
  for (int side = 0; side < 2 && off == 0 && castleSet; side++) {
    const int c0 = side == 0 ? 0 : cols - 1;
    int stone = 0, open = 0, kinds = 0;
    for (int by = 0; by < kRows; by++) {
      const int b = block(c0, by);
      if (b >= 0x15d && b <= 0x165) {
        stone++;
        kinds |= 1 << (b - 0x15d);
      }
      open += b == 0x25;
    }
    int n = 0;
    for (int k = 0; k < 9; k++) n += (kinds >> k) & 1;
    if (stone * 3 < kRows * 2 || stone + open != kRows || n < 2) continue;
    // (and $161 the stone's inside, on itself in the level's own walls (8
    // places at least): not a tileset where it's one row's (an ice castle's
    // blue slabs, stacked as stripes))
    {
      int stacked = 0;
      for (int bx = 0; bx < cols && stacked < 8; bx++)
        for (int by = 1; by < kRows && stacked < 8; by++)
          stacked += block(bx, by) == 0x161 && block(bx, by - 1) == 0x161;
      if (stacked < 8) continue;
    }
    for (int by = 0; by < kRows; by++) {
      FillRow& f = out[side][by];
      if (f.p) continue;  // (a row already carried on (its slabs' courses): as it is)
      f = FillRow{};
      f.p = 16;
      for (int d = 0; d < 16; d++) f.b[d] = 0x161;
      if (block(c0, by) == 0x25) f.b[0] = (int16_t)(side == 0 ? 0x162 : 0x160);
      strong[side][by] = true;
    }
  }
  // (a castle's stone in the margin as one big wall, not its slabs one by
  // one, seams every few blocks (user): the rows carried on as the stone's
  // pieces ($15D-$165), each the slab's middle, $161, its top edge $15E where
  // the row above isn't stone, its bottom $164 where the row below isn't)
  if (indoorCastle)
    for (int side = 0; side < 2; side++) {
      bool st[kRows];
      for (int by = 0; by < kRows; by++) {
        const FillRow& f = out[side][by];
        st[by] = f.p > 0 && !f.mirror;
        for (int d = 0; d < f.p && st[by]; d++) st[by] = f.b[d] >= 0x15d && f.b[d] <= 0x165;
      }
      // (the castle-wall rows above, solid already, their face kept: not
      // remade, but stone for their neighbours' edges)
      bool wallRow[kRows];
      for (int by = 0; by < kRows; by++) {
        const FillRow& f = out[side][by];
        wallRow[by] = f.p == 16;
        for (int d = 1; d < 16 && wallRow[by]; d++) wallRow[by] = f.b[d] == 0x161;
      }
      for (int by = 0; by < kRows; by++) {
        if (!st[by] || wallRow[by]) continue;
        const bool up = by == 0 || st[by - 1], down = by + 1 >= kRows || st[by + 1];  // (past the level's top or bottom: more of it)
        FillRow& f = out[side][by];
        const bool keepEnd = f.end;
        f = FillRow{};
        f.p = 2;  // (as two alike: never a wall's material, those rules count rows of one, see planFill)
        f.end = keepEnd;
        f.b[0] = f.b[1] = (int16_t)(!up ? 0x15e : !down ? 0x164 : 0x161);
      }
    }
  // (the ground at the edge, open above it, the two columns nearest the edge
  // the same from its top down: a ledge the level starts or ends on, too
  // narrow for a pattern over 8 (a start's 2-3 blocks): its rows each
  // carried on as the edge's block, its top with them, not the dirt below
  // alone, cut flat)
  for (int side = 0; side < 2; side++) {
    const int c0 = side == 0 ? 0 : cols - 1, c1 = side == 0 ? std::min(1, cols - 1) : std::max(cols - 2, 0);
    // (the next column inward past a pipe standing by the edge, $133-$13A:
    // the ground either side of it the same)
    const auto next = [&](int r) {
      int c = c1;
      for (int k = 0; k < 4 && block(off + c, r) >= 0x133 && block(off + c, r) <= 0x13a; k++)
        c = side == 0 ? std::min(c + 1, cols - 1) : std::max(c - 1, 0);
      return block(off + c, r);
    };
    int top = kRows;
    while (top > 0 && block(off + c0, top - 1) != 0x25 && block(off + c0, top - 1) == next(top - 1)) top--;
    if (top >= kRows - 1) continue;
    // (not open above: a wall's side; the whole height, ceiling to floor: a
    // wall the level starts or ends with, carried on solid; or the wall above
    // it carried on already (the ground at a room's end under its pillar))
    if (top > 0 && block(off + c0, top - 1) != 0x25 && !out[side][top - 1].p) continue;
    for (int by = top; by < kRows; by++) {
      FillRow& f = out[side][by];
      if (f.p) continue;
      f.p = 1;
      f.b[0] = (int16_t)block(off + c0, by);
    }
  }
}

// The front scenes a castle and a ghost house open with from the map (one
// screen, the building at its right edge, Mario walking in at its door): the
// building's face carried on into the right margin, as its own rows go on
// (no door, no sign): the ghost house's bands and windows (every third column
// a wall), the castle's lintel and its stones (long ones, four to six
// blocks: start, middles, end; $073-$075 and $079-$07B, rows staggered).
void SmwEngine::frontFill() {
  if (width_ != 256) return;
  struct Row {
    int y, p;
    int16_t b[16];
  };
  static const Row kGhost[] = {{11, 1, {0x0a9}}, {12, 1, {0x0a5}}, {13, 1, {0x0a8}},
                               {14, 3, {0x0a6, 0x0ac, 0x0ad}}, {15, 3, {0x0a6, 0x0ae, 0x0af}}, {16, 3, {0x0a6, 0x0b0, 0x0b1}},
                               {17, 1, {0x0a8}}, {18, 1, {0x0a5}}, {19, 1, {0x0a8}},
                               {20, 3, {0x0ad, 0x0a6, 0x0ac}}, {21, 3, {0x0af, 0x0a6, 0x0ae}}, {22, 3, {0x0b1, 0x0a6, 0x0b0}},
                               {23, 1, {0x0a5}}, {24, 1, {0x0b4}}};
  static const Row kCastle[] = {
      {11, 12, {0x07b, 0x073, 0x074, 0x074, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07a}},
      {12, 12, {0x079, 0x07a, 0x07a, 0x07a, 0x07a, 0x07b, 0x073, 0x074, 0x074, 0x074, 0x074, 0x075}},
      {13, 10, {0x073, 0x074, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07b}},
      {14, 12, {0x073, 0x074, 0x074, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07a, 0x07b}},
      {15, 10, {0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07b, 0x073, 0x074, 0x074, 0x074}},
      {16, 8, {0x07b, 0x073, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a}},
      {17, 1, {0x07d}},
      {18, 1, {0x07f}},
      {19, 1, {0x081}},
      {20, 12, {0x073, 0x074, 0x074, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07a, 0x07b}},
      {21, 10, {0x079, 0x07a, 0x07a, 0x07a, 0x07b, 0x073, 0x074, 0x074, 0x074, 0x075}},
      {22, 8, {0x073, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07b}},
      {23, 12, {0x079, 0x07a, 0x07a, 0x07a, 0x07a, 0x07b, 0x073, 0x074, 0x074, 0x074, 0x074, 0x075}},
      {24, 10, {0x073, 0x074, 0x074, 0x074, 0x075, 0x079, 0x07a, 0x07a, 0x07a, 0x07b}}};
  const Row* rows = nullptr;
  int n = 0;
  // (known by their blocks: the ghost house's left wall and door, the castle's
  // stones, lintel and door)
  if (block(6, 11) == 0x0a4 && block(6, 24) == 0x0a4 && block(11, 22) == 0x0c1 && block(15, 14) == 0x0ad) {
    rows = kGhost;
    n = (int)(sizeof kGhost / sizeof kGhost[0]);
  } else if (block(7, 11) == 0x073 && block(15, 17) == 0x07d && block(11, 24) == 0x083 && block(15, 12) == 0x075) {
    rows = kCastle;
    n = (int)(sizeof kCastle / sizeof kCastle[0]);
  }
  for (int i = 0; i < n; i++) {
    FillRow& f = fill_[1][rows[i].y];
    f.p = rows[i].p;
    f.front = true;  // (as the building's own by the door: Mario goes in behind it)
    for (int k = 0; k < f.p; k++) f.b[k] = rows[i].b[k];
  }
}

// A shaft's wall (see frameStart): the block of its walls' insides, the one
// (a page 1 block: ground, not page 0's coins, vines, water) found most
// often between two of itself in a row with another of itself
// above or below (a stone slab's middle, not its edges); none such, the
// commonest between two of itself; else the first at its left side.
int SmwEngine::shaftFill() {
  const int rows = std::clamp((int)ram(kScreens), 1, 16) * 16;
  // (the castle's stone, all nine of its pieces in the level, $15D-$165:
  // its middle, $161, whether or not two of it ever stand one on another
  // (an ice castle's slabs three rows tall: the commonest such its icicled
  // edge, stacked as stripes))
  {
    int seen = 0;
    for (int by = 0; by < rows; by++)
      for (int bx = 0; bx < 32; bx++) {
        const int d = vblock(bx, by) - 0x15d;
        if (d >= 0 && d < 9) seen |= 1 << d;
      }
    if (seen == 0x1ff) {
      shaftNine_ = true;
      return 0x161;
    }
  }
  int best[2] = {0x25, 0x25}, most[2] = {0, 0};
  static int n[2][0x200];
  std::memset(n, 0, sizeof n);
  for (int by = 0; by < rows; by++)
    for (int bx = 1; bx < 31; bx++) {
      const int b = vblock(bx, by);
      if (b < 0x100 || b >= 0x200 || vblock(bx - 1, by) != b || vblock(bx + 1, by) != b) continue;
      const int k = (vblock(bx, by - 1) == b || vblock(bx, by + 1) == b) ? 0 : 1;
      if (++n[k][b] > most[k]) most[k] = n[k][b], best[k] = b;
    }
  // (its edges and corners: the castle's stone, $15D-$165, top left to
  // bottom right in threes, the middle $161; any in the room, all taken as so)
  if (most[0]) {
    int seen = 0;
    for (int by = 0; by < rows; by++)
      for (int bx = 0; bx < 32; bx++) {
        const int d = vblock(bx, by) - best[0];
        if (d >= -4 && d <= 4) seen |= 1 << (d + 4);
      }
    shaftNine_ = seen == 0x1ff;
    return best[0];
  }
  shaftNine_ = false;
  if (most[1]) return best[1];
  for (int by = 0; by < rows; by++)
    if (vblock(0, by) != 0x25) return vblock(0, by);
  return 0x25;
}

// A shaft's stone with its edges (see shaftFill): the side open above it
// (up), below (down), beside it (left / right): that side's edge.
int SmwEngine::shaftEdge(bool up, bool down, bool left, bool right) const {
  if (!shaftNine_) return shaftBlock_;
  return shaftBlock_ + (up ? -3 : down ? 3 : 0) + (left ? -1 : right ? 1 : 0);
}

// A message box ($1426; $05:B245) stops layer 3's scrolling ($13D5 = 1) and
// puts its scroll ($22/$24) at 0 to show its text, and never starts it again:
// whatever a level has on layer 3 went for good: a tide's water (the first
// Yoshi's message, his egg hatched elsewhere than Yoshi's Island 2), the
// night clouds or the forest of a message block's level. Given back as the
// box closes; while it's up, kept on the lines the box isn't on (see
// beginLine).
void SmwEngine::messageFrame() {
  const bool open = ram(kMode) == 0x14 && ram(0x1426) != 0;
  if (open && !boxOpen_) {
    for (int i = 0; i < 4; i++) boxL3_[i] = ram(0x0022 + i);
    boxL3_[4] = ram(0x13d5);
    for (int i = 0; i < 0x1000; i++) boxMap_[i] = snes_.ppu.vram[(snes_.ppu.bgMapBase(2) + i) & 0x7fff];
  } else if (!open && boxOpen_ && ram(kMode) == 0x14 && boxL3_[4] == 0 && ram(0x13d5) != 0) {
    for (int i = 0; i < 4; i++) snes_.wram[0x0022 + i] = boxL3_[i];
    snes_.wram[0x13d5] = 0;
    boxAfter_ = 2;  // (this frame's lines still have the box's scroll: the game sends ours in its vblank)
  } else if (boxAfter_) {
    boxAfter_--;
  }
  boxOpen_ = open;
}

void SmwEngine::frameStart(int want, bool active, bool hudAnchor) {
  hudAnchor_ = hudAnchor;
  lowN_ = 0;
  const uint8_t mode = ram(kMode);
  gameplay_ = mode == 0x14;
  if ((mode == 0x0e && !warpArmed_) || mode < 0x0b) warpHold_ = -1;  // (the map, or the title: the level select's level left)
  coopFrame();
  titleFrame();
  messageFrame();
  const bool horizontal = (ram(kLayout) & 1) == 0;
  // (a boss's room, $0D9B set: $80 Iggy's and Larry's, $C0 Reznor's,
  // Morton's, Roy's and Ludwig's, $C1 Bowser's: arenas made for the 256 px,
  // the game's 4:3 rules kept; Bowser's black either side, the others' rows
  // of ceiling, floor and lava carried on, see below)
  const bool boss = ram(0x0d9b) != 0;
  // What the screen shows: a level's scene (played, $14, fading in, $13);
  // the title ($07, fading in $05-$06, the file and player selects over it
  // $08-$0A: its demo level behind a wooden frame on layer 3, moved to the
  // view's edges); the overworld ($0D fading in, $0E: its framed window as it
  // is, the starry backdrop round it carried on, see beginLine); the
  // ending's celebration at Yoshi's House ($1F: its level). The fades out
  // ($0B to the map, $0F / $10 to a level, $15 to game over) still show what
  // was there.
  Screen s = kOther;
  if (mode == 0x13 || mode == 0x14) s = kScene;
  else if (mode >= 0x05 && mode <= 0x0a) s = kTitle;
  else if (mode == 0x0d || mode == 0x0e) s = kMap;
  else if (mode == 0x1f) s = kEnding;
  else if (mode == 0x0b || mode == 0x0f || mode == 0x10 || mode == 0x15) s = screen_;
  // (a castle's boss beaten, $13C6 1-7: the room fading out ($18), then the
  // castle's end ($19 loading, $1A fading in, $1B, out by $0B))
  const int castle = ram(0x13c6);
  if (castle >= 1 && castle <= 7) {
    if (mode == 0x18) s = screen_;
    else if (mode >= 0x19 && mode <= 0x1b) s = kCastle;
  }
  screen_ = s;
  const bool scene = s == kScene;
  title_ = s == kTitle && horizontal;
  level_ = (scene && !boss) || title_ || s == kEnding;
  vertical_ = scene && !boss && !horizontal;
  map_ = s == kMap;
  // Every other screen (Nintendo Presents, Mario Start!, game over, the
  // castles' cutscenes, the ending's cast and The End, the bosses' rooms):
  // as it is, the margins black (its own black carried on), so the picture
  // keeps its shape from one screen to the next.
  // (Morton's, Roy's, Ludwig's and Reznor's halls, $0D9B $C0: the boss on
  // Mode 7 above a row of ceiling, floor and lava on layer 1, the walls
  // sprites: shown wide, those rows carried on, see hallTile)
  // (Iggy's and Larry's, $0D9B $80: a Mode 7 platform over black and lava,
  // the lava a row of sprites across the 256 px: shown wide, the row carried
  // on into the margins, see lavaRow)
  lavaBoss_ = scene && ram(0x0d9b) == 0x80;
  hallBoss_ = scene && ram(0x0d9b) == 0xc0;
  // (Bowser's roof, $0D9B $C1: Bowser on Mode 7 over black, the battlements
  // rows of sprites: shown wide, the rows carried on (see bowserRoof), the
  // fight kept to the 256 px, the player with it: a turret at either side
  // of it where he stops)
  roofBoss_ = scene && ram(0x0d9b) == 0xc1;
  // (the staff roll, $1B: a band of scenery on layer 2 across the screen, the
  // names over it and the cast walking in the middle: shown wide as it is,
  // the band its own 512 px come round)
  // (the cast of enemies, $20-$27: framed scenes, a screen of them at a
  // time at the tilemaps' X 0-255, scrolled in from the right, held and
  // scrolled out to the left across the black (the scroll from -$FE to 0,
  // then to $100; the lower scenes the other way): shown wide, the scenes
  // crossing the whole view. A tilemap is 512 px round and the view 480: the scene going
  // out at the left came back in at the right 32 px on. Only the tilemap's
  // own 512 px from its scroll are shown, not what's come round (see
  // fetchWideTile).)
  cast_ = mode >= 0x20 && mode <= 0x27;
  // (a castle's end: a picture of 192 x 112 px on layer 2, black tiles all
  // round it, the text below it on the same black: the picture carried on
  // across the view, see castleTile)
  castle_ = s == kCastle ? castle : 0;
  black_ = !level_ && !map_ && !castle_ && !lavaBoss_ && !hallBoss_ && !roofBoss_ && mode != 0x1b && !cast_;
  extL_ = extR_ = std::min(want, 112);
  // An auto-scrolling room ($143E: the layer 1 path a scroll command started,
  // $1411 0, see $05:BC00): the view moves on by itself and the room's traps
  // keep time with it (a cave's lava pillars rise and fall on the same path,
  // reaching the floor where the 4:3 screen meets them). Run on ahead into
  // the right margin, the player gets under them early. The 4:3 Autoscroll
  // option (auto43, off by default) keeps him to the 4:3 picture's right edge
  // as on the 256 px (the left margin still his), that margin dimmed so the
  // edge is no unseen wall.
  autoLimit_ = auto43 && scene && !boss && horizontal && gameplay_ && !ram(0x1411) && ram(0x143e) != 0;
  autoDim_ += std::clamp((autoLimit_ && extR_ > 0 ? 96 : 0) - autoDim_, -6, 6);
  // A vertical room the camera doesn't scroll across ($1411 0: Morton's
  // Castle's climb, its layer 2 walls sliding in and out past the 256 px's
  // sides): the player held to the 4:3 picture as on the 256 px ($00:E9A1,
  // the room's sides), the level's other 256 px empty. The view centred on
  // it, the margins its walls' solid stone (see fetchWideTile), what slides
  // or moves past its sides hidden behind them (see beginLine); where a side
  // is open on its last screen (the way in at the bottom left) left open,
  // as a passage (higher up, the gaps its walls slide through: solid).
  shaft_ = vertical_ && !ram(0x1411);
  if (vertical_ && !shaft_ && extL_ > 0) {
    // A vertical level is 512 px wide: the view kept inside it (the extra
    // width where the game's camera leaves room), nothing past its sides.
    const int cam = ram16(kCamX), total = extL_ * 2;
    const int left = std::clamp(cam - extL_, 0, std::max(0, 512 - 256 - total));
    extL_ = std::clamp(cam - left, 0, total);
    extR_ = total - extL_;
  }
  // (its background then, see beginLine: as the view's left edge would move
  // it, by $1413, not the 4:3 picture's camera)
  vbgAdj_ = 0;
  if (vertical_ && !shaft_ && scene && extL_ > 0 && !(ram(kLayout) & 0x80)) {
    const int set = ram(0x1413), cam = ram16(kCamX), left = cam - extL_;
    if (set == 0) vbgAdj_ = extL_;
    else if (set == 2) vbgAdj_ = (left >> 1) + extL_ - (cam >> 1);
  }
  // (and the level's loading and fade-in, $11-$13: the sprites loaded as it
  // starts ($02:AC5C, see the constructor) are run once there, and
  // SubOffscreen's 4:3 range erased those in the margin, the loader's column
  // already past them: never seen; not the title's demo: recorded, it'd go astray)
  active_ = active && (gameplay_ || (mode >= 0x11 && mode <= 0x13)) && !boss && extL_ + extR_ > 0;
  applyRanges(active_ ? extL_ : 0, active_ ? extR_ : 0, (ram(kLayout) & 1) != 0);
  if (!active_) retryN_ = 0;
  earlyFrame();
  if (!level_) {
    fillKey_ = -1;
    return;
  }
  camX_ = ram16(kCamX);
  camY_ = ram16(kCamY);
  width_ = std::clamp((int)ram(kScreens), 1, kMaxScreens) * 256;
  {
    const uint8_t lm = ram(0x1925);
    // (mode $02 too where its layer 2 is one to stand on, $5B bit 7: its
    // blocks at the same place; past the 512 px of its tilemap it came
    // round, its far end's dirt wall in the left margin)
    layer2Level_ = !vertical_ && (lm == 0x01 || (lm == 0x02 && (ram(kLayout) & 0x80))) && width_ <= kL2Cols * 16;
    camX2_ = ram16(0x001e);
  }
  std::memcpy(blkLo_, &snes_.wram[kBlocksLo], kBlocks);
  std::memcpy(blkHi_, &snes_.wram[kBlocksHi], kBlocks);
  // (a sideways pipe lying on logs in or near the view: see pipeGap)
  pipeLogs_ = false;
  if (!vertical_)
    for (int bx = std::max(0, (camX_ - extL_) >> 4) - 1; bx <= ((camX_ + 256 + extR_) >> 4) + 1 && !pipeLogs_; bx++)
      for (int by = 0; by + 1 < kRows && !pipeLogs_; by++)
        pipeLogs_ = block(bx, by) == 0x13e && block(bx, by + 1) == 0x10e;
  if (layer2Level_) {
    // (its tiles' colours as the game draws them: mode $02's dirt walls a
    // palette 4 on from the blocks' own; read off its tilemap where the 4:3
    // picture shows it (columns further off may not be drawn yet: a stale
    // one, another block's tile of the same number in other colours, turned
    // the walls pale blue for a frame), the commonest of all that match, 4
    // at least; else the last)
    // (none there, the walls still off to one side: the 512 px round the view
    // the game keeps drawn, one answer well ahead of any other)
    for (int pass = 0; pass < 2; pass++) {
      std::map<uint16_t, int> votes;
      const int n = pass == 0 ? 17 : 32, bx0 = (camX2_ >> 4) - (pass == 0 ? 0 : 8);
      for (int k = 0; k < n * kRows; k++) {
        const int bx = bx0 + k % n, by = k / n;
        if (bx < 0 || bx >= width_ / 16) continue;
        const int b = block(kL2Cols + bx, by);
        if (b == 0x25) continue;
        for (int t = 0; t < 4; t++) {
          const uint16_t m = blockTile(b, t >> 1, t & 1), e = snes_.ppu.tileEntry(1, (bx * 2 + (t >> 1)) & 63, by * 2 + (t & 1));
          if ((m & 0x3ff) == (e & 0x3ff)) votes[(uint16_t)((m ^ e) & 0x3c00)]++;
        }
      }
      int best = 0, second = 0;
      uint16_t x = 0;
      for (auto& kv : votes) {
        if (kv.second > best) second = best, best = kv.second, x = kv.first;
        else if (kv.second > second) second = kv.second;
      }
      if (pass == 0 ? best >= 4 : best >= 8 && best > 2 * second) {
        l2Xor_ = x;
        break;
      }
    }
  }
  if (shaft_) shaftBlock_ = shaftFill();
  if (layer2Level_) {
    // (its layer 2 blocks there at all: some not empty, the level's length)
    bool any = false;
    for (int bx = 0; bx < width_ / 16 && !any; bx++)
      for (int by = 0; by < kRows && !any; by++) any = block(kL2Cols + bx, by) != 0x25;
    layer2Level_ = any;
  }
  // (the fill: worked out again whenever the blocks at either end are
  // others: a new level or room, through a pipe or a door)
  uint32_t key = 2166136261u ^ (uint32_t)width_;
  if (!vertical_)
    for (int side = 0; side < 2; side++)
      for (int k = 0; k < 8; k++)
        for (int by = 0; by < kRows; by++)
          key = (key ^ (uint32_t)block(side == 0 ? k : width_ / 16 - 1 - k, by) ^
                 (layer2Level_ ? (uint32_t)block(kL2Cols + (side == 0 ? k : width_ / 16 - 1 - k), by) << 12 : 0u)) *
                16777619u;
  if ((int)key != fillKey_) {
    fillKey_ = (int)key;
    planFill();
  }
}

// The status bar (layer 3 above the game's split, rows 0-36, and the
// reserve item's sprite in its box): with the HUD re-anchored, its left
// part (name, lives, bonus stars: x 0-111) at the view's left edge, its
// right (time, coins, score: 144-255) at the right, the item box between in
// the view's middle; else as it is, centred in the view when the margins
// differ (a vertical level's view kept inside it: see frameStart).
// The reserve item's sprite in the status bar's box ($00:9079): OAM entry
// 56 ($02E0), a boss's room's ($0D9B bit 6, not Bowser's) entry 0. Only it
// moves with the box (see beginLine), not whatever else is there: Mario
// flying along the top of a vertical level's view (its margins uneven, the
// box moved 100 px) was drawn inside the wall to the right.
int16_t SmwEngine::boxEntry() const {
  return (ram(0x0d9b) & 0x40) && ram(0x0d9b) != 0xc1 ? 0 : 56;
}

void SmwEngine::beginLine(Ppu& ppu, int row) {
  hudLine_ = false;
  if (pipeLogs_ && level_ && row >= kHudRows) ppu.wideFetchAll[0] = true;  // (see pipeGap)
  castRow_ = row;
  coopLine(ppu, row);
  // (a message box up: layer 3 at 0 for its text, see messageFrame; below
  // the status bar (past line 37, where its IRQ changes the scroll), outside
  // the box (window 1, drawn by its HDMA), layer 3 where it was: a tide's
  // water, the clouds, stay in view as they were before the box)
  // (its tiles from the map as it was: the box's own, written over the
  // layer's, would show there too; a tide's sky had a strip of its border)
  boxLine_ = false;
  if (((boxOpen_ && boxL3_[4] == 0 && ram(0x13d5) != 0) || boxAfter_) && row > kHudRows && ram(kMode) == 0x14) {
    ppu.bgHofsAdj[2] = (int16_t)((boxL3_[0] | boxL3_[1] << 8) - ppu.bgHofs(2));
    ppu.bgVofsAdj[2] = (int16_t)((boxL3_[2] | boxL3_[3] << 8) - ppu.bgVofs(2));
    if (ppu.windowLeft(0) <= ppu.windowRight(0)) {
      ppu.bgAdjKeepLo[2] = ppu.windowLeft(0);
      ppu.bgAdjKeepHi[2] = ppu.windowRight(0);
    }
    if (boxOpen_) {
      boxLine_ = true;
      ppu.wideFetchAll[2] = true;
    }
  }
  if (black_) {
    ppu.maskWide = true;
    return;
  }
  // A vertical level's background (see vbgAdj_: layer 2 not one to stand on, $5B bit 7
  // clear: its X the camera's by $1413, $00:F79D: 0 kept still, 1 the same,
  // 2 half): the view, kept inside the level's 512 px (see frameStart),
  // moves less than the camera, the 4:3 picture moving across it (extL_
  // from its left edge, cam - extL_). The background went by the 4:3
  // picture's camera: as the camera went right it ran right across the
  // view. As it would by the view's own left edge instead: still, or half.
  // (worked out with the frame's view, at its start: the camera the game
  // goes on to move in the frame's code, its scroll sent next vblank; read
  // here, line by line, the lower part of the picture got the next frame's)
  if (vbgAdj_) ppu.bgHofsAdj[1] = (int16_t)vbgAdj_;
  if (shaft_ && !shaftOpen((camY_ + row) >> 4)) {
    // (a shaft's margins, see frameStart: solid wall, nothing in front of it;
    // where a side's open, the way in or a gap its walls slide through, as is)
    ppu.hideWideBg[1] = true;
    ppu.hideWideObj = true;
  }
  if (autoDim_ && level_ && !vertical_) {  // (see autoLimit_)
    ppu.dimRight = autoDim_;
    if (row < kHudRows) ppu.dimKeep = 2;  // (the status bar as it is)
  }
  if (title_ && (extL_ || extR_)) ppu.wideFetchAll[2] = true;  // (its frame: see titleTile)
  if (castle_ && (extL_ || extR_)) {
    ppu.wideFetchAll[1] = true;  // (the black either side in the 256 px too)
    // (Larry's, 7: his castle (layer 1, X 160) kicked away to the right, 142
    // px, out of the 256 and no further: left standing in the margin, sunk
    // in the ground. Its flight drawn out by as much more: out of the view
    // when it's back down at the ground, 123 px on.)
    const int fly = -(int16_t)ram16(0x001a), more = 256 + extR_ - 160 - 123;
    if (castle_ == 7 && fly > 0 && fly <= 142 && more > 0) ppu.bgHofsAdj[0] = (int16_t)-(fly * more / 123);
  }
  if (map_ && (extL_ || extR_)) {
    ppu.hideWideBg[0] = ppu.hideWideBg[1] = true;  // (the map itself: in its window only)
    ppu.hideWideObj = true;
    return;
  }
  if (!(level_ || lavaBoss_ || hallBoss_) || row >= kHudRows || (!extL_ && !extR_)) return;
  const int d = (extR_ - extL_) / 2;  // (the HUD's middle moved right by this)
  if (hudAnchor_ && screen_ == kScene) {
    constexpr int16_t kSplitL = 112, kSplitR = 144;
    PpuLayerRemap& rm = ppu.layerRemap[2];
    rm.count = 3;
    rm.seg[0] = {(int16_t)-extL_, (int16_t)(kSplitL - extL_), 0, 0};
    rm.seg[1] = {(int16_t)(kSplitL + d), (int16_t)(kSplitR + d), kSplitL, 0};
    rm.seg[2] = {(int16_t)(kSplitR + extR_), (int16_t)(256 + extR_), kSplitR, 0};
    if (d) {
      ppu.objZones[0] = PpuObjZone{0x68, -16, 0x98, kHudRows, (int16_t)d, boxEntry()};
      ppu.objZoneCount = 1;
    }
    return;
  }
  if (extL_ == extR_) return;
  ppu.bgHofsAdj[2] = (int16_t)-d;
  // (only its own 256 px: what the layer has either side of it, not shown)
  hudLine_ = true;
  hudShift_ = d;
  ppu.wideFetchAll[2] = true;
  ppu.objZones[0] = PpuObjZone{0x68, -16, 0x98, kHudRows, (int16_t)d, boxEntry()};
  ppu.objZoneCount = 1;
}

// A boss's hall (Morton's, Roy's, Ludwig's, Reznor's: see frameStart): the
// row's pattern at the 256 px's edge (ceiling, floor, lava: 1-8 tiles
// repeating over the 16 nearest it) carried on into the margin; anything
// else not, nor a floor gone at the edge (Reznor's bridge crumbling).
int SmwEngine::hallTile(Ppu& ppu, int tx, int ty, int screenX, uint16_t* entry) {
  const int c0 = (ppu.bgHofs(0) & 0x3ff) >> 3;
  const bool right = screenX >= 256;
  const int edge = right ? c0 + 31 : c0, step = right ? -1 : 1;
  const auto at = [&](int k) { return ppu.tileEntry(0, (edge + k * step) & 63, ty); };
  // (over the 16 nearest; else, its middle fallen (Reznor's bridge going from
  // the middle out), over the 8 or the 4 still standing at the edge: kept on
  // till the edge's own piece goes, not ending at the 4:3 picture's edge)
  int p = 0;
  for (int len : {16, 8, 4})
    for (int q : {1, 2, 4, 8}) {
      if (p || 2 * q > len) continue;
      bool ok = true;
      for (int k = 0; k + q < len && ok; k++) ok = at(k) == at(k + q);
      if (ok) p = q;
    }
  if (!p) return PpuHooks::kWideBlank;
  const int d = (right ? tx - edge : edge - tx) & 63;  // (tiles past the edge)
  *entry = at((p - d % p) % p);
  return PpuHooks::kWideEntry;
}

// The scene after a castle's boss (see frameStart): its picture is columns
// 4-27, rows 3-16 of layer 2, the rest black tiles. Carried on over columns
// -14 to 3 and 28 to 45 with its own columns, those whose edges meet (kLeft
// from column 3 outwards, kRight from 28; + 64: that column the other way
// round): the hills (castles 1, 2, 5) come round every 22 columns; the caves'
// (3, 7) stalactites are a column each, any next to any; the rocks (6) go on
// by the last one's foot, then the first; by the sea (4) the clouds cut off
// at either edge are finished (their other halves), then smaller ones, with
// no second green hill. The small clouds in the sky not with them (they'd
// fall in pairs, or all at one distance), a few set out by hand instead.
int SmwEngine::castleTile(Ppu& ppu, int tx, int ty, uint16_t* entry) {
  constexpr int kOut = 18, kTop = 3, kGround = 15, kEnd = 17, kSea = 13, F = 64;
  static const uint8_t kKind[8] = {0, 0, 0, 1, 2, 0, 3, 1};
  static const uint8_t kLeft[4][kOut] = {
      {25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8},
      {21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4},
      {6 + F, 20, 12, 11, 10, 9, 8, 7, 20, 6, 5, 4, 6 + F, 20, 12, 11, 10, 9},
      {19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 19, 18}};
  static const uint8_t kRight[4][kOut] = {
      {6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23},
      {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27},
      {27 + F, 26 + F, 25 + F, 24 + F, 23 + F, 22 + F, 21 + F, 20, 7, 8, 9, 10, 11, 12, 20, 6 + F, 4, 5},
      {24, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21}};
  static const int8_t kClouds[][2] = {{0, 6}, {-6, 3}, {-12, 5}, {31, 3}, {37, 5}, {43, 6}};  // (left column, row)
  const int col = tx >= 72 ? tx - 128 : tx;
  if (ty < kTop || ty >= kEnd || (col >= 4 && col < 28) || col < 4 - kOut || col >= 28 + kOut) return PpuHooks::kWideVram;
  const int kind = kKind[castle_];
  const auto at = [&](int c, int r) { return ppu.vram[(ppu.bgMapBase(1) + r * 32 + c) & 0x7fff]; };
  // (the grass or rock below: every 22 columns)
  int src = col < 4 ? col + 22 : col - 22;
  if (ty >= kGround) {
    *entry = at(src, ty);
    return PpuHooks::kWideEntry;
  }
  src = col < 4 ? kLeft[kind][3 - col] : kRight[kind][col - 28];
  if ((src & F) && ty >= kSea) src = 20;  // (the sea: not turned round)
  uint16_t e = at(src & (F - 1), ty);
  if (kind != 1) {
    const uint16_t sky = at(10, kTop), cl = at(4, 4), cr = at(5, 4);
    if (e == cl || e == cr) e = sky;
    if (e == sky)
      for (const auto& c : kClouds)
        if (ty == c[1] && (col == c[0] || col == c[0] + 1)) return *entry = col == c[0] ? cl : cr, PpuHooks::kWideEntry;
  }
  *entry = (src & F) ? (uint16_t)(e ^ 0x4000) : e;
  return PpuHooks::kWideEntry;
}

// In two of them (3, 6) he goes off behind the picture's black left side for
// a hammer or a mop and comes back with it on his shoulder: its X a byte, come
// round to the right edge (black there too) while it's left of 0. Left of him.
void SmwEngine::castleTools() {
  if (ram16(0x0094) >= 64) return;
  uint8_t* w = snes_.wram;
  for (int e = 0; e < 128; e++) {
    const uint8_t* o = &w[0x0200 + 4 * e];
    if (o[1] != 0xf0 && o[0] >= 224 && (o[2] == 0x8a || o[2] == 0x8c || o[2] == 0x8e)) w[0x0420 + e] |= 1;
  }
}

int SmwEngine::fetchWideTile(Ppu& ppu, int layer, int tx, int ty, int screenX, uint16_t* entry) {
  const int wr = fetchTile(ppu, layer, tx, ty, screenX, entry);
  if (!goalDark_ || layer != 0 || wr == PpuHooks::kWideBlank) return wr;
  return darkTile(ppu, wr == PpuHooks::kWideEntry ? *entry : ppu.tileEntry(0, tx, ty)) ? PpuHooks::kWideBlank : wr;  // (see coopLine)
}

int SmwEngine::fetchTile(Ppu& ppu, int layer, int tx, int ty, int screenX, uint16_t* entry) {
  if (layer == 2 && boxLine_) {
    if (screenX >= ppu.bgAdjKeepLo[2] && screenX <= ppu.bgAdjKeepHi[2]) return PpuHooks::kWideVram;  // (the box)
    int off = ((ty & 31) << 5) | (tx & 31);
    switch (ppu.bgMapSize(2)) {
      case 1: off += (tx & 32) << 5; break;
      case 2: off += (ty & 32) << 5; break;
      case 3: off += ((tx & 32) << 5) + ((ty & 32) << 6); break;
      default: break;
    }
    *entry = boxMap_[off & 0xfff];
    return PpuHooks::kWideEntry;
  }
  if (layer == 2 && hudLine_) {
    const int x = screenX - hudShift_;
    return x < 0 || x >= 256 ? PpuHooks::kWideBlank : PpuHooks::kWideVram;
  }
  if (title_ && layer == 2) return titleTile(ppu, tx, ty, screenX, entry);
  if (cast_) {
    // (the line's own scroll, as the PPU has it: the lower scenes go the
    // other way, the scroll turned round part way down; never more than a
    // screen either way)
    const int x = ((ppu.bgHofs(layer) + 256) & 511) - 256 + screenX;
    // (where the scroll turns round, learnt while the scenes move ($25); as
    // they fade in ($24) it isn't turned yet, the lower scenes shown where
    // the upper ones' scroll has them, a screen from their place: black
    // there till they move)
    if (layer == 0 && ram(kMode) == 0x25) {
      if (castRow_ < 8) castTop_ = ppu.bgHofs(0);
      else if (ppu.bgHofs(0) != castTop_ && castRow_ < castSplit_) castSplit_ = castRow_;
    }
    const bool early = ram(kMode) == 0x24 && castRow_ >= castSplit_;
    if (x >= 0 && x < 512 && !early) return PpuHooks::kWideVram;
    // (come round: the row's last tile instead, the black round the scenes
    // on the layer that frames them, nothing on the others)
    *entry = ppu.vram[(ppu.bgMapBase(layer) + (ty & 31) * 32 + 31 + 0x400 + ((ty & 32) << 6)) & 0x7fff];
    return PpuHooks::kWideEntry;
  }
  if (map_ && layer == 2) {
    // The starry backdrop round the map's window: its plain tile ($FE), with
    // an emblem ($95-$97, in turn) set out in a sparse staggered lattice,
    // every 6th column of every 4th row, alternate rows offset by 3, the two
    // margins mirrored (fewer, set out neatly: user; the game's own scatter
    // is about one tile in ten); as the row's edge tile has it (colours,
    // priority). Anything else at the edge: none.
    uint16_t e = 0;
    const int edgeX = screenX < 0 ? 0 : 31;
    e = ppu.vram[(ppu.bgMapBase(2) + (ty & 31) * 32 + edgeX + ((ty & 32) << 6)) & 0x7fff];
    const int t = e & 0x3ff;
    if (t != 0xfe && (t < 0x95 || t > 0x97)) return PpuHooks::kWideBlank;
    const int cx = screenX < 0 ? -1 - ((-1 - screenX) >> 3) : screenX >> 3;
    const int m = cx >= 32 ? cx - 32 : -1 - cx;  // (columns out from the 256 px)
    const int band = (ty & 31) >> 2;
    const bool here = (ty & 3) == 2 && (m + (band & 1) * 3) % 6 == 2;
    const int star = here ? 0x95 + (m / 6 + band) % 3 : 0xfe;
    *entry = (uint16_t)((e & ~0x3ff) | star);
    return PpuHooks::kWideEntry;
  }
  if (hallBoss_ && layer == 0) return hallTile(ppu, tx, ty, screenX, entry);
  if (castle_ && layer == 1) return castleTile(ppu, tx, ty, entry);
  if (castle_ == 7 && layer == 0 && screenX < 0) return PpuHooks::kWideBlank;  // (his castle, flown off, come round)
  const bool l2 = layer == 1 && layer2Level_ && !vertical_;
  if (!level_ || (layer != 0 && !l2)) return PpuHooks::kWideVram;
  // (the tile's level X: its tilemap X, 1024 px round, nearest the camera's view of it)
  const int want = ((l2 ? camX2_ : camX_) + screenX) >> 3;
  int lx = tx + ((want - tx + 64) & ~127);
  if (screenX >= 0 && screenX < 256) {
    // (the 256 px, asked only for a pipe on logs (see pipeGap): the game's own
    // tiles but that pipe's last pixel row)
    const int by = ((ty << 3) & 0x1ff) >> 4;
    if (layer == 0 && pipeLogs_ && !vertical_ && by < kRows && lx >= 0 && lx < width_ / 8 && block(lx >> 1, by) == 0x13e &&
        pipeGap(lx, by, ppu.fetchPy)) {
      *entry = blockTile(0x10e, lx & 1, 0, (lx >> 1) & 0x7fff) ^ 0x8000;
      return PpuHooks::kWideEntry;
    }
    return PpuHooks::kWideVram;
  }
  if (vertical_) {
    // (within its 512 px: the game's own tilemap; beyond either side, the
    // edge's block carried on where the 4 nearest it are alike, else empty)
    const int wantY = (camY_ + 112) >> 3;
    const int ly = ty + ((wantY - ty + 64) & ~127);
    if (shaft_) {
      // (a shaft: its 256 px the game's, either side its walls' stone; a
      // side open at its edge, the way in, a gap: open on past it)
      const int c0 = camX_ >> 3;
      if (lx >= c0 && lx < c0 + 32) return PpuHooks::kWideVram;
      // (the stone's edge where it meets the open: above or below the way
      // in, beside a gap in the room's wall)
      const int side = lx < c0 ? 0 : 1, by = ly >> 1;
      if ((shaftOpen(by) >> side) & 1) return PpuHooks::kWideBlank;
      const bool up = (shaftOpen(by - 1) >> side) & 1, down = (shaftOpen(by + 1) >> side) & 1;
      const bool next = (side ? lx - c0 - 32 : c0 - 1 - lx) < 2;  // (the block beside the 256 px)
      const bool in = next && vblock((camX_ >> 4) + (side ? 15 : 0), by) == 0x25;
      *entry = blockTile(shaftEdge(up, down, in && side == 1, in && side == 0), lx & 1, ly & 1);
      return PpuHooks::kWideEntry;
    }
    if (lx >= 0 && lx < 64) return PpuHooks::kWideVram;
    const int by = ly >> 1, side = lx < 0 ? 0 : 1, edge = side ? 31 : 0, step = side ? -1 : 1;
    int b = vblock(edge, by);
    for (int k = 1; k < 4 && b != 0x25; k++)
      if (vblock(edge + k * step, by) != b) b = 0x25;
    *entry = blockTile(b, lx & 1, ly & 1);
    return PpuHooks::kWideEntry;
  }
  const int py = (ty << 3) & 0x1ff;
  if (py >= kLevelH) return PpuHooks::kWideVram;  // (below the level: as the game's own map)
  const int by = py >> 4, dy = (ty & 1);
  int b;
  const FillRow (*fl)[kRows] = l2 ? fill2_ : fill_;
  const auto fb = [&](int side, int d) { return fl[side][by].p ? fl[side][by].b[d % fl[side][by].p] : 0x25; };
  // (a layer 2 level's row with no pattern at its end, a backdrop's wall of
  // windows and bricks: the game's own tilemap past it, as it's left, the
  // nearer of its 512 px; not one empty at the edge, which stays empty)
  if (l2 && (lx < 0 || lx >= width_ / 8)) {
    const FillRow& f = fl[lx < 0 ? 0 : 1][by];
    if (!f.p && !f.open) return PpuHooks::kWideVram;
  }
  // (Nothing carried on in a row, but an object of the level reaching on
  // past its end, the blocks it wrote there unbroken from its last column:
  // those, a few (the intro's bush, its rounded end past the one screen,
  // cut off at the 4:3 edge).)
  bool real = false;
  if (lx < 0) b = fb(0, -1 - (lx >> 1));
  else if (lx >= width_ / 8) {
    const int d = (lx >> 1) - width_ / 16;
    b = fb(1, d);
    if (!l2 && b == 0x25 && d < 4) {
      real = true;
      for (int k = -1; k <= d && real; k++) real = block(width_ / 16 + k, by) != 0x25;
      if (real) b = block(width_ / 16 + d, by);
    }
  } else b = block((l2 ? kL2Cols : 0) + (lx >> 1), by);
  if (!l2 && pipeLogs_ && b == 0x13e && pipeGap(lx, by, ppu.fetchPy)) {
    *entry = blockTile(0x10e, lx & 1, 0, (lx >> 1) & 0x7fff) ^ 0x8000;
    return PpuHooks::kWideEntry;
  }
  const bool flip = !real && (lx < 0 || lx >= width_ / 8) && fl[lx < 0 ? 0 : 1][by].mirror;
  *entry = blockTile(b, flip ? 1 - (lx & 1) : lx & 1, dy, (lx >> 1) & 0x7fff);
  if (flip) *entry ^= 0x4000;
  if (l2) *entry ^= l2Xor_;
  if (lx >= width_ / 8 && !real && fl[1][by].front) *entry |= 0x2000;
  return PpuHooks::kWideEntry;
}

// A sideways pipe's lower half ($13E) lying on a log bridge ($10E under it):
// the pipe tile's last pixel row is open, the sky through it in a line
// between the pipe and the logs (Butter Bridge 1's goal room: the game's two
// blocks of pipe and the margin's more, user). That row (py, the layer's
// pixel row) drawn as the logs' top row, the log's upper tile turned over:
// the bridge goes on under the pipe. Its block X from the tile's (lx, 8 px).
bool SmwEngine::pipeGap(int lx, int by, int py) const {
  if ((py & 15) != 15 || by + 1 >= kRows) return false;
  int below;
  if (lx < 0) {
    const FillRow& f = fill_[0][by + 1];
    below = f.p ? f.b[(-1 - (lx >> 1)) % f.p] : 0x25;
  } else if (lx >= width_ / 8) {
    const FillRow& f = fill_[1][by + 1];
    below = f.p ? f.b[((lx >> 1) - width_ / 16) % f.p] : 0x25;
  } else {
    below = block(lx >> 1, by + 1);
  }
  return below == 0x10e;
}

// Development self-check (smastool verifywide): the 4:3 picture's layer 1
// tiles (the game's tilemap, at each line's scroll) against the level's blocks
// this frame began with; a column the game didn't draw shows as a run of them.
std::string SmwEngine::verify() const {
  if (!level_ || vertical_ || screen_ != kScene) return "smw verify: not a horizontal level";
  const Ppu& ppu = snes_.ppu;
  int bad = 0, n = 0;
  std::map<int, int> cols;  // (level tile column -> mismatches)
  std::string first;
  for (int row = kHudRows; row < 224; row += 4) {
    int h = 0, v = 0;
    ppu.lineScroll(0, 0, row, &h, &v);
    const int y = (v + row) & 0x1ff;
    if (y >= kLevelH) continue;
    for (int sx = 0; sx < 256; sx += 8) {
      const int x = (h & 0xffff) + sx;
      if (x < 0 || x >= width_) continue;
      const int tx = x >> 3, ty = y >> 3;
      const uint16_t got = ppu.tileEntry(0, tx & 63, ty & 63);
      const uint16_t want = blockTile(block(x >> 4, y >> 4), tx & 1, ty & 1, x >> 4);
      n++;
      if (got != want) {
        bad++;
        cols[tx]++;
        if (first.size() < 300) {
          char b[80];
          snprintf(b, sizeof b, " (%d,%d b%03X %04X/%04X)", x, y, block(x >> 4, y >> 4), got, want);
          first += b;
        }
      }
    }
  }
  std::string s = "smw verify: " + std::to_string(bad) + "/" + std::to_string(n) + " cols";
  for (auto& c : cols) s += " " + std::to_string(c.first * 8) + ":" + std::to_string(c.second);
  return s + (first.empty() ? "" : " |" + first);
}

// The title's frame (layer 3, not scrolled): planks two tiles thick round
// its 256 x 224, the sides at tile columns 0-1 and 30-31, the top and bottom
// at rows 0-1 and 26-27. Shown wide: the sides at the view's edges, the top
// and bottom carried on (a 3-tile plank run of their own repeated), the old
// sides' place inside empty.
int SmwEngine::titleTile(Ppu& ppu, int tx, int ty, int screenX, uint16_t* entry) {
  (void)tx;
  if (!extL_ && !extR_) return PpuHooks::kWideVram;
  const uint16_t base = ppu.bgMapBase(2);
  auto at = [&](int c, int r) { return ppu.vram[(base + (r & 31) * 32 + (c & 31) + ((r & 32) << 6)) & 0x7fff]; };
  const int c = screenX >> 3;  // (the view's tile column, -14 .. 45 at 21:9)
  const int cL = (-extL_) >> 3, cR = (255 + extR_) >> 3;
  const int r = ty & 63;
  const bool band = r <= 1 || (r >= 26 && r <= 27);
  if (c <= cL + 1) {
    *entry = at(c - cL, r);
    return PpuHooks::kWideEntry;
  }
  if (c >= cR - 1) {
    *entry = at(30 + c - (cR - 1), r);
    return PpuHooks::kWideEntry;
  }
  if (band) {
    if (c >= 2 && c < 30) return PpuHooks::kWideVram;
    // (a run of 3 repeating in the row: carried on)
    int s = 2;
    for (int k = 2; k < 22; k++)
      if (at(k, r) == at(k + 3, r) && at(k + 1, r) == at(k + 4, r) && at(k + 2, r) == at(k + 5, r)) {
        s = k;
        break;
      }
    *entry = at(s + (((c - s) % 3) + 3) % 3, r);
    return PpuHooks::kWideEntry;
  }
  if (c >= 2 && c < 30) return PpuHooks::kWideVram;
  return PpuHooks::kWideBlank;
}

std::string SmwEngine::fillDump() const {
  std::string s;
  char buf[160];
  for (int by = 0; by < kRows; by++) {
    snprintf(buf, sizeof buf, "%2d", by);
    s += buf;
    for (int side = 0; side < 2; side++) {
      const FillRow& f = fill_[side][by];
      snprintf(buf, sizeof buf, " | %c p%-2d%s%s", side ? 'R' : 'L', f.p, f.end ? "e" : "", f.mirror ? "m" : "");
      s += buf;
      for (int d = 0; d < std::min<int>(f.p, 4); d++) {
        snprintf(buf, sizeof buf, " %03X", f.b[d] & 0x1ff);
        s += buf;
      }
    }
    s += "\n";
  }
  snprintf(buf, sizeof buf, "lattice L %d/%d/%d R %d/%d/%d\n", latticeStat_[0] >> 16, latticeStat_[0] >> 8 & 255, latticeStat_[0] & 255,
           latticeStat_[1] >> 16, latticeStat_[1] >> 8 & 255, latticeStat_[1] & 255);
  s += buf;
  return s;
}

std::string SmwEngine::debug() const {
  char buf[160];
  snprintf(buf, sizeof buf, "smw mode=%02X cam=%d,%d layout=%02X screens=%d ext=%d+%d", ram(kMode), ram16(kCamX),
           ram16(kCamY), ram(kLayout), ram(kScreens), extL_, extR_);
  std::string s = buf;
  snprintf(buf, sizeof buf, " title=%d pick=%d/%d auto=%d/%d", titleShown_, titlePick_, pickPending_, (int)autoLimit_, autoDim_);
  s += buf;
  if (coop_) {
    snprintf(buf, sizeof buf, " coop valid=%d out=%d roles=%d turns=%u swaps=%u alt=%d p1=%d,%d st%02X p2=%d,%d st%02X f%d",
             p2Valid_, p2Out_, roles_, p2Turns_, p2Swaps_, (int)altOn_, ram16(0x94), ram16(0x96), ram(0x71),
             p2_[29] << 8 | p2_[28], p2_[31] << 8 | p2_[30], p2_[1], p2_[0]);
    s += buf;
    snprintf(buf, sizeof buf, " mb=%d/%u snap=%d turn=%d spr=%d db3=%d t1496=%02X 9D=%02X idle=%d,%d cam=%d kill=%07X", musicBack_, musicBacks_, (int)lastApu_.size(), turn_, sprSwap_, ram(0xdb3), p2_[73], ram(0x9d), idle_[0], idle_[1],
             ram16(0x1a), lastKill_);
    s += buf;
    snprintf(buf, sizeof buf, " yoshi=%d carry=%d/%02X due=%d mask=%llx/%llx own=%llx/%llx portrait=%d map=%d", yoshis(-1),
             (int)p2Carry_, p2Color_, (int)yoshiDue_, (unsigned long long)altMask_[0], (unsigned long long)altMask_[1],
             (unsigned long long)altOwn_[0], (unsigned long long)altOwn_[1], portraitN_, (int)map_);
    s += buf;
    snprintf(buf, sizeof buf, " fire=%02X,%02X", p2Fire_[0][0], p2Fire_[0][1]);
    s += buf;
    snprintf(buf, sizeof buf, " berry=%03X/%03X fixed=%u climbheld=%u ride=%u/%u/%u redraw=%u", berryAt_, berryKind_, berryFixed_, climbHeld_, rideTurns_, rideBoth_, rideFirsts_, redraws_);
    s += buf;
    snprintf(buf, sizeof buf, " song=%02X dda=%02X st71=%02X end=%02X lives=%02X star=%02X/%02X psw=%02X/%02X", snes_.apu.ram[6], ram(0x0dda), ram(0x0071), ram(0x1493), ram(0x0dbe), ram(0x1490), coopPeek(0x1490) & 0xff, ram(0x14ad), ram(0x14ae));
    s += buf;
    snprintf(buf, sizeof buf, " bump=%d carrier=%d wait=%d squash=%d,%d bounces=%u throws=%u", (int)bump, carry_,
             bumpWait_, squash_[0], squash_[1], bumps_, throws_);
    s += buf;
    snprintf(buf, sizeof buf, " bubble=%d at=%d,%d t=%d made=%u popped=%u roles=%d show=%d,%d,%d", (int)bubble_, bubX_, bubY_, bubT_, bubbles_, pops_, (int)roles_, (int)bubShow_.on, bubShow_.x, bubShow_.y);
    s += buf;
    snprintf(buf, sizeof buf, " double=%d slot=%d num=%02X last=%X,%X due=%d made=%u mid=%u", (int)doubleItems, dblSlot_, dblNum_, dblLastX_, dblLastY_, (int)dblDue_, doubles_, midways_);
    s += buf;
    // (testing: each in his own colours: 0 where the game's slot's (CGRAM
    // $86-$8F) or the other's (altPal_) are the other character's, the
    // game's palettes at $00:B2C8 (Mario, Luigi, fire Mario, fire Luigi, 10
    // colours each); and how many sprites the other has)
    {
      auto is = [&](const uint16_t* c, int who) {
        for (int f = 0; f < 2; f++) {
          bool same = true;
          const uint32_t pal = 0x00b2c8 + 20 * (who + 2 * f);
          for (int i = 0; i < 10 && same; i++) same = c[i] == (uint16_t)(snes_.peek(pal + 2 * i) | snes_.peek(pal + 2 * i + 1) << 8);
          if (same) return true;
        }
        return false;
      };
      const int gWho = roles_ ? 1 : 0;
      const bool gBad = is(&snes_.ppu.cgram[0x86], 1 - gWho), pBad = is(&altPal_[6], gWho);
      snprintf(buf, sizeof buf, " chk col=%d/%d vis=%d", (int)!gBad, (int)!pBad, p2OamN_);
      s += buf;
    }
  }
  snprintf(buf, sizeof buf, " smoke=%X/%03X", smokeKnown_, minorKnown_);
  s += buf;
  snprintf(buf, sizeof buf, " spawn refused=%u evicted=%u retried=%u lost=%u pending=%d spare=%u trail=%u", spawnRefusedN_, spawnEvictN_, spawnRetryN_, spawnLostN_, retryN_, spawnExtraN_, spawnTrailN_);  s += buf;
  s += " gates";
  for (const Gate& g : kGates) {
    const int gi = (int)(&g - kGates);
    if (gi < kMaxGates && gatePass_[gi]) {
      snprintf(buf, sizeof buf, " %06X:%u", (unsigned)g.pc, gatePass_[gi]);
      s += buf;
    }
  }
  return s;
}
