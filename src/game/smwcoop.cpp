// Super Mario World: two players at once (an experimental test, like the
// other games' co-op). The second brother is run through the game's own
// player code: after the game's player is drawn and updated each frame
// ($00:A2D8-A2DF: JSL $00E2BD draw, JSR $A2F3, JSR $C47E update), the
// variables that code keeps for the player are swapped for his, his
// controller put where the game reads the player's ($15-$18) and the same
// calls made again; then the game's come back. Sprites meet the nearer
// brother (the one carrying them, the one riding Yoshi): his variables are
// swapped in around that sprite's turn in the sprite loop ($01:80AF). He is
// drawn into free sprite entries with his own pose's tiles and colours
// (the game streams the player's to VRAM $6000 / $6100 / $67F0 and CGRAM $86
// from pointers his drawing sets: see coopLine).
//
// A death: the second brother's is undone for the level (the freeze, the
// tune), he plays his jump and is out until he can come back beside the
// other for a life. The game's player killed while the other plays on: they
// change places (the other takes the game's slot, see coopSwapRoles).
// The camera follows the game's player; the other is kept in the view.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "game/smw.h"
#include "game/stateext.h"

namespace {
constexpr int kBubblePinned = 90;  // (frames held at the view's edge before one dragged along is bubbled: see bubbleFrame)
}  // namespace

namespace {
constexpr uint16_t kMode = 0x0100, kCamX = 0x001a, kScreens = 0x005d;
// What the player's code keeps for the player (found by logging its writes
// in 118 levels, walking, running, jumping, spinning, ducking, climbing,
// swimming; and what sprites set for him):
//   $19 form; $71-$81 state, in the air, ducking, climbing, in water,
//   facing, blocked, the parts hidden, speeds, place on screen; $88/$89 a
//   pipe's timer and move; $8A-$9B his block checks and position; $D1-$D4
//   last frame's position; $13DA-$13EF speeds' fractions, pose, slope,
//   spin, wall run, P meter, cape's state and its reach ($13E8-$13EC);
//   $13F3 a P-balloon's; $13F9 behind the scenery; $13FA out of the water;
//   $1402 a note block's; $1406, $1407 the cape's flight, $140D spin jump,
//   $140E; $1419 a pipe on Yoshi; $1470 / $148F carrying, $1471 on a
//   platform, $1490 the star; his timers $1496-$14A8 (flashing, poses,
//   the cape's); $1697 stomps in a row; Yoshi: $187A riding, $188B, $18DC
//   ducking on him, $18DF / $18E2 his slot; $18BD stunned, $18C2, $18B5;
//   $1891 the P-balloon's time. His Yoshi's (one each, see yoshis; each
//   ridden one runs with its rider in, see nearer): $0DC1 riding one (kept
//   for the next area), $13C7 its colour, $141E its wings (a blue shell;
//   $1410 last frame's), $18E7 its stomp (a yellow shell), $18AC swallowing,
//   $18AE its tongue, $18AF getting on, $18DE laying an egg.
const uint16_t kVars[] = {
    0x0019, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077, 0x0078, 0x007A, 0x007B, 0x007D, 0x007E, 0x007F,
    0x0080, 0x0081, 0x0088, 0x0089, 0x008A, 0x008B, 0x008C, 0x008D, 0x008E, 0x008F, 0x0090, 0x0091, 0x0092, 0x0093,
    0x0094, 0x0095, 0x0096, 0x0097, 0x0098, 0x0099, 0x009A, 0x009B, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x13DA, 0x13DB,
    0x13DC, 0x13DD, 0x13DE, 0x13DF, 0x13E0, 0x13E1, 0x13E2, 0x13E3, 0x13E4, 0x13E5, 0x13E8, 0x13E9, 0x13EA, 0x13EB,
    0x13EC, 0x13ED, 0x13EE, 0x13EF, 0x13F3, 0x13F9, 0x13FA, 0x1402, 0x1406, 0x1407, 0x140D, 0x140E, 0x1419, 0x1470,
    0x1471, 0x148F, 0x1490, 0x1496, 0x1497, 0x1498, 0x1499, 0x149A, 0x149B, 0x149C, 0x149D, 0x149E, 0x149F, 0x14A0,
    0x14A1, 0x14A2, 0x14A3, 0x14A4, 0x14A5, 0x14A6, 0x14A7, 0x14A8, 0x1697, 0x187A, 0x188B, 0x18B5, 0x18BD, 0x18C2,
    0x18DC, 0x18DF, 0x18E2, 0x1891, 0x0DC1, 0x13C7, 0x1410, 0x141E, 0x18AC, 0x18AE, 0x18AF, 0x18DE, 0x18E7,
};
constexpr int kVarCount = sizeof(kVars) / sizeof(kVars[0]);
static_assert(kVarCount <= 160, "kMaxVars");
// Kept as they are around his turn: the frame counter ($14, counted up in
// the player's code), the controller ($15-$18), the current player $0DB3,
// the camera's aim ($13FD-$1401, $142A/$142B, worked out in the player's
// code), and the player's pose's tiles and colours to upload ($0D82-$0D9A).
// And the game's freeze, $9D: his normal state's code sets it from the
// camera's L / R scroll every frame ($00:CDE8, STA $9D from $13FD), which
// would end the game's player's own (a power-up's: its timer, $1496 or
// $149B, then counted down twice a frame and past 0, the game's player
// stuck in the power-up's pose for good). His own states don't freeze the
// game in co-op: see kMain.
const uint16_t kKeep[] = {0x0014, 0x0015, 0x0016, 0x0017, 0x0018, 0x0DB3, 0x13FD, 0x13FE, 0x13FF, 0x1400,
                          0x1401, 0x142A, 0x142B, 0x009D};
constexpr int kKeepCount = sizeof(kKeep) / sizeof(kKeep[0]);
constexpr uint16_t kGfx = 0x0d82, kGfxLen = 0x19;  // ($0D82-$0D9A)
static_assert(kKeepCount + kGfxLen <= 48, "keep_");
int vix(uint16_t a) { return (int)(std::find(kVars, kVars + kVarCount, a) - kVars); }

// The hooks (bank $00 unless said):
constexpr uint32_t kLevelFrame = 0x00a1da;  // a level's frame begins (the message box's check)
constexpr uint32_t kLevelFrameOn = 0x00a1df, kLevelFrameBox = 0x00a1e4;  // ... past it (no box, a box)
constexpr uint32_t kDraw = 0x00a2d8;      // JSL $00E2BD: the player drawn (then JSR $A2F3, JSR $C47E)
constexpr uint32_t kAfter = 0x00a2e2;     // JSL $01808C: the sprites (the player's update just done)
constexpr uint32_t kMain = 0x00c47e;      // the player's update
constexpr uint32_t kMainTimers = 0x00c569;  // ... past the shared timers: JSR $C593, his state's routine
constexpr uint32_t kMainEnd = 0x00c58f;   // ... frozen ($13FB): STZ $1402; RTS
// The level's end ($1493 on, $00:C915, from the player's update): its shared
// work, which only the game's player's update does (see coopExec): a boss
// beaten or a switch pressed ($00:C935, or a vertical level's, $00:C944: the
// colours, the score's tally, $1493), a goal's colours, tally and $1493
// ($00:C96B), its walk's end ($00:C98F: the peace sign's time and the circle's
// begun) and them ($00:C9B2).
constexpr uint32_t kEndBoss = 0x00c935, kEndVert = 0x00c944, kEndRts = 0x00c96a;
constexpr uint32_t kEndGoal = 0x00c96b, kEndGoalOn = 0x00c96e, kEndStop = 0x00c98f, kEndStopOn = 0x00c9a4;
constexpr uint32_t kEndPose = 0x00c9b2, kEndPoseRts = 0x00c9c1, kEndWalk = 0x00c9c5, kEndWalked = 0x00c9cc, kEndWalkRts = 0x00ca30;
constexpr uint32_t kDeathEnd = 0x00d0cb;  // the death's jump over: a life taken, the level left
constexpr uint32_t kDeathRts = 0x00d107;
constexpr uint32_t kKill = 0x00f606;      // the player killed (... RTL at $F628)
constexpr uint32_t kKillEnd = 0x00f628;
constexpr uint32_t kSprStart = 0x0180a7;  // the sprite loop, after its per-frame setup
constexpr uint32_t kSprRun = 0x0180af;    // JSR $8127: one sprite's turn
constexpr uint32_t kSprRunEnd = 0x0180b2;
constexpr uint32_t kSprDone = 0x0180be;   // after the loop: no Yoshi ridden, not riding
// Other things that meet the player, each slot's turn (JSR, and back): its X
// and Y tables. Extended sprites ($170B: hammers, fireballs, bones, ...),
// cluster sprites ($1892: Boo rings and ceilings, Sumo Bros.' flames, ...).
struct ObjLoop {
  uint32_t call, ret;
  uint16_t xl, xh, yl, yh;
};
const ObjLoop kObjLoops[] = {
    {0x029b0f, 0x029b12, 0x171f, 0x1733, 0x1715, 0x1729},
    {0x02f81a, 0x02f81d, 0x1e16, 0x1e3e, 0x1e02, 0x1e2a},
    // shooters ($1783: Bullet Bill cannons, ...): they don't fire with the
    // player right by them, and aim their shot his way
    {0x02b3a4, 0x02b3a7, 0x179b, 0x17a3, 0x178b, 0x1793},
};
// A star's sparkles round the player ($02:8AD5-8B04, his $1490 from 8 up:
// JSL $02858F at his place on the screen, $7E-$81): made again with the
// second brother's variables in when his star is on.
constexpr uint32_t kSparkle = 0x028ad5, kSparkleEnd = 0x028b05;
// The cape's spin meeting sprites, extended sprites and blocks ($02:94F5,
// JSR'd at $02:8B1A in the same routine: from the player's $13E8 / $13E9-
// $13EC, set in his update): done again with the second brother's in when
// his cape is out.
constexpr uint32_t kCape = 0x028b1a, kCapeEnd = 0x028b1d;
constexpr uint32_t kOamPack = 0x008494;   // the sprite table packed (the frame's sprites done)
constexpr uint32_t kPlayerGfxSize = 0x5d00;  // (the player's tiles at $7E:2000: see findPlayerGfx)
constexpr uint32_t kUpload = 0x00a300;    // (NMI) the player's tiles and colours sent
constexpr uint32_t kCam = 0x00a299;       // JSL $00F6DB: the camera follows the player
constexpr uint32_t kCamSet = 0x00f79d;    // ... layer 1's X worked out (layer 2's, the frame's scroll and its copy $1462 next)
constexpr uint32_t kCamEnd = 0x00a29d;
// The player held inside the screen ($00:E9A1-E9CC): pushed back past
// camera + 8 / + 232 ($1462 + $E8), killed in the 16 px past either
// side (pushed into a wall). In co-op the camera isn't his: the view's edges
// instead, the wide view's (not past the level's ends).
constexpr uint32_t kEdgeDeath = 0x00e9a1;  // LDA $7E; CMP #$F0; BCS (kill) ... E9A7
constexpr uint32_t kEdgeRight = 0x00e9b1;  // LDA $1462 (+ $E8: the right limit) ... E9B4
constexpr uint32_t kEdgeLeft = 0x00e9c5;   // CMP $1462 (A: X - 8) ... E9C8
constexpr uint32_t kEdgeKill = 0x00ea08;
// Fallen out of the view ($00:F5A5: the player's screen Y's high byte 1 and
// up, more than 256 px under the camera's top: killed, JSL $00F60A). In
// co-op the camera may be up with the other brother: out of the level's
// lowest view instead (a horizontal level's camera goes down to $C0, a
// vertical one's to its last screen).
constexpr uint32_t kFallCheck = 0x00f5a5, kFallKill = 0x00f5aa, kFallSafe = 0x00f5b6;
constexpr uint32_t kKill2 = 0x00f60a;  // (the kill's other way in: no jump)
// The course clear's name ($05:CCB1: LDA $0DB3; BEQ (MARIO) $CCC8; else
// LUIGI from $CCB6): the one who ended the level (see goalBy_).
constexpr uint32_t kClearName = 0x05ccb1;
constexpr uint32_t kStartName = 0x0091e6;  // "MARIO START !" drawn ($00:91B1), its JMP $8494 (see startNames)
// the player's sprite entries ($0300 + $E2B2,X / $E2B6,X, X behind the
// scenery: $08-$27 or $CC-$FF)
constexpr int kOamA = 0x08, kOamAEnd = 0x28, kOamB = 0xcc, kOamBEnd = 0x100;
// Yoshi. The game has one: a new one ends itself while the player rides one
// (its init, $01:83E6: LDA $0DC1; BEQ $83EE, else STZ $14C8,X at $83EB), a
// block's egg holds a 1-up while there's a baby Yoshi or a Yoshi ($02:89DF-
// 89F9: Y 1, else 0; $89FB takes $02:88A1,Y, $35 Yoshi or $78), and so
// does an egg hatching a baby ($01:F783: LDY $18E2; BEQ $F78A, else LDA #$78
// at $F788). In co-op, one each: see yoshis.
constexpr uint32_t kYoshiInit = 0x0183e6;
constexpr uint32_t kEggBlock = 0x0289df;
constexpr uint32_t kEggHatch = 0x01f783;
// A sprite out of a block, set up ($02:8905 on: its slot, number $88A3,Y,
// the block's place, rising: $AA $D0, $1540), its RTL ($02:8A29, X the
// slot): co-op's Double Items keeps its tables (see doubleItem).
constexpr uint32_t kBlockSprite = 0x028a29;
// A berry. A ridden Yoshi with nothing in its mouth looks at the block by
// its mouth each frame ($01:F0A8, JSL $02D0D4: the block's place to $18B0-
// $18B3; a berry there, map16 $45-$47: its kind to $18D6 at $02:D1CD, the
// bite's timer $1564,X $22). Six frames on the berry at $18B0-$18B3 is taken
// off the level ($01:F025, JSL $02D1F3) and the kind in $18D6 counted
// ($01:F0DC; a berry its tongue took is counted there as it's swallowed, its
// kind set at $02:BAB2). The game has one Yoshi. In co-op the other ridden
// one's look puts its own mouth's place in $18B0-$18B3 before the bite is
// done: the berry stayed where it was (to be eaten again), the bitten bush's
// tile drawn by the other Yoshi's mouth, wherever he was. Each Yoshi's bite
// is kept by its slot: its place put back as the berry's taken off, its kind
// as it's counted.
constexpr uint32_t kBerryBite = 0x02d1d0;    // (the walking bite: past STA $18D6)
constexpr uint32_t kBerryTongue = 0x02bab5;  // (the tongue's: past STA $18D6)
constexpr uint32_t kBerryGone = 0x02d1f3;    // LDA $18B0 ... JSL $00BEB0
constexpr uint32_t kBerryCount = 0x01f0dc;   // LDA $18D6
// The midway gate's tape touched ($00:F2C9, map16 $38: taken off the level,
// the midway point set), then at $F2E0 a small player made big at once (LDA
// $19; BNE $F2E8; LDA #$01; STA $19). With co-op's Double Items the other
// brother, small, is big too.
constexpr uint32_t kMidway = 0x00f2e0;
// The player drawn again from a sprite's turn, where it has just put him:
// the platforms on chains (JSL $00E2BD at $01:C9E3 the brown one's, at
// $02:D732 / $02:D746 the grey one's; back 4 further). With the second
// brother in for the turn it drew him in the game's player's entries, with
// the game's player's tiles and colours: the game's player gone from where
// he stood, his brother on the platform looking like him. His drawing is
// taken as his turn's is instead (see endTurn), the game's player's kept.
constexpr uint32_t kRedrawA = 0x01c9e3, kRedrawB = 0x02d732, kRedrawC = 0x02d746;
// The brown platform on a chain's test that the player is above it
// ($01:CA25: LDA $80; CLC; ADC #$18; CMP $0E; BCS $CA9B, not on it; $0E its
// own height on screen less 8; then $CA2E): in 8 bits, the heights on screen,
// unsigned. A player 25 to 32 above the view's top reads as under it ($80 +
// $18 below 0: $FF, the platform's 0 to 7) and falls through. The game's
// camera keeps its player in view; co-op's keeps the lower brother (see
// coopCam), the other riding it up out of the view. In 16 bits there.
constexpr uint32_t kChainOver = 0x01ca25, kChainOn = 0x01ca2e, kChainOff = 0x01ca9b;
// The music sent to the sound chip, each vblank ($00:8179: $1DFB if set, else
// 0 once the chip has taken the last; A the value).
constexpr uint32_t kMusicSend = 0x008186;
// (the sprite tables, 12 slots each; not $15EA (its OAM entries, by slot) nor
// $161A (the level's sprite it was))
constexpr uint16_t kSprTabs[] = {0x009E, 0x00AA, 0x00B6, 0x00C2, 0x00D8, 0x00E4, 0x14C8, 0x14D4, 0x14E0, 0x14EC, 0x14F8,
                                 0x1504, 0x1510, 0x151C, 0x1528, 0x1534, 0x1540, 0x154C, 0x1558, 0x1564, 0x1570, 0x157C,
                                 0x1588, 0x1594, 0x15A0, 0x15AC, 0x15B8, 0x15C4, 0x15D0, 0x15DC, 0x15F6, 0x1602, 0x160E,
                                 0x1626, 0x1632, 0x163E, 0x164A, 0x1656, 0x1662, 0x166E, 0x167A, 0x1686, 0x186C, 0x187B,
                                 0x190F, 0x1FD6, 0x1FE2};
constexpr int kSprTabCount = sizeof(kSprTabs) / sizeof(kSprTabs[0]);
// The player's Yoshi brought into an area ($00:FC7A, from $02:A76D: $0DC1
// and not $1B9B, a castle's or ghost house's where he waits outside): from
// $FC98, X a free slot, it's put under him ridden ($187A, $C2,X), his $18DF /
// $18E2 its slot, $13C7 its colour; RTL at $FCEB. The second brother's the
// same way, at his first turn (see yoshiDue_).
constexpr uint32_t kYoshiSpawn = 0x00fc98;
// Yoshi's drawing: in the player's ($00:E2BD, JSL $01EA70), the Yoshi
// whose slot + 1 his $18E2 holds, ridden or not (see nearer: one each). It
// sets the player's upload pointers 3 and 4 ($0D8B / $0D8D to VRAM $6060 /
// $6080, $0D95 / $0D97 to $6160 / $6180: its head and body, tiles $06 and
// $08), one set for the frame: the second brother's drawn in his turn, its
// tiles with his (see poseTiles), its entries his (see endTurn) in their
// own colours.
// The map's picture by the lives ($04:85BB: $7B 8, walking in place, the
// pose worked out, JSL $00CEB1; $13F9 3; JSL $00E2BD, back at $85D3; no
// Yoshi, $187A 0 on the map). Drawn again as the second brother, his form's
// pose, for his (see mapPictures), all as it was before it.
constexpr uint32_t kMapPortraitRun = 0x0485bb, kMapPortrait = 0x0485d3;
// (the tiles his sprites take from the second set: the pose's, the Yoshi's
// (see Yoshi's drawing, at the top), the 8x8 one; the rest are VRAM's, see coopLine)
const int kTileRuns[3][2] = {{0x000, 0x0a0}, {0x100, 0x1a0}, {0x7f0, 0x800}};
}  // namespace

// The player sprites patch's pick ($10:EE94, from its hook at each frame's
// start): $0DB3 0 copies $91:8000, 1 $92:8000, $5D00 bytes to $7E:2000.
void SmwEngine::findPlayerGfx() {
  static const uint8_t kPick[] = {0xad, 0xb3, 0x0d, 0xc9, 0x00, 0xf0, 0x1a, 0xad, 0xb3, 0x0d, 0xc9, 0x01, 0xf0,
                                  0x01, 0x60, 0xa9, 0x00, 0x8d, 0x22, 0x43, 0xa9, 0x80, 0x8d, 0x23, 0x43, 0xa9};
  static const uint8_t kPick2[] = {0x8d, 0x24, 0x43, 0xa9, 0x01, 0x60, 0xa9, 0x00, 0x8d, 0x22,
                                   0x43, 0xa9, 0x80, 0x8d, 0x23, 0x43, 0xa9};
  const std::vector<uint8_t>& rom = snes_.rom;
  const size_t at = (size_t)0x10 * 0x8000 + (0xee94 - 0x8000);
  gfxBank_[0] = gfxBank_[1] = -1;
  if (at + 0x2d > rom.size() || std::memcmp(&rom[at], kPick, sizeof kPick) != 0 ||
      std::memcmp(&rom[at + 0x1b], kPick2, sizeof kPick2) != 0)
    return;
  const int luigi = rom[at + 0x1a] & 0x7f, mario = rom[at + 0x2c] & 0x7f;
  if ((size_t)(std::max(luigi, mario) + 1) * 0x8000 > rom.size()) return;
  gfxBank_[0] = mario;
  gfxBank_[1] = luigi;
}

void SmwEngine::coopMarkExec() {
  for (uint32_t pc : {kLevelFrame, kLevelFrameOn, kLevelFrameBox, kDraw, kAfter, kMain, kMainTimers, kEndBoss, kEndVert, kEndGoal,
                      kEndStop, kEndPose, kEndWalked, kDeathEnd, kKill, kKillEnd, kSprStart, kSprRun, kSprRunEnd, kSprDone, kUpload,
                      kCam, kCamSet, kCamEnd, kEdgeDeath, kEdgeRight, kEdgeLeft, kFallCheck, kKill2, kSparkleEnd, kCapeEnd, kClearName, kStartName,
                      kYoshiInit, kEggBlock, kEggHatch, kBlockSprite, kMapPortraitRun, kMapPortrait,
                      kBerryBite, kBerryTongue, kBerryGone, kBerryCount, kMidway, kRedrawA, kRedrawA + 4, kRedrawB, kRedrawB + 4,
                      kRedrawC, kRedrawC + 4, kChainOver, kMusicSend})
    snes_.markExec(pc, true);
  for (const ObjLoop& o : kObjLoops) {
    snes_.markExec(o.call, true);
    snes_.markExec(o.ret, true);
  }
  for (uint32_t pc : {0x009e9du, 0x009e0du, 0x009e2cu}) snes_.markExec(pc, true);
}

void SmwEngine::setCoop(bool on) {
  if (on == coop_) return;
  coop_ = on;
  coopReset();
  // (Off in a level: the status bar's name, LUIGI under MARIO till now, the
  // one player's again: Mario's. It stayed LUIGI to the level's end.)
  if (!on && ram(kMode) == 0x14 && !ram(0x0db2) && !ram(0x1493))
    for (int i = 0; i < 5; i++) snes_.wram[0x0ef9 + i] = (uint8_t)(0x30 + i);
}

void SmwEngine::coopReset() {
  turn_ = 0;
  bubble_ = false;
  dblSlot_ = -1;  // (Double Items: nothing watched or due, see doubleFrame)
  dblDue_ = false;
  bubbleWant_ = -1;
  pinned_[0] = pinned_[1] = 0;
  climbPin_[0] = climbPin_[1] = 0;
  bubPend_.on = bubShow_.on = false;
  killing_ = false;
  sprSwap_ = -1;
  ridePass_ = 0;
  redraw_ = 0;
  p2Valid_ = p2Out_ = false;
  p2OamN_ = 0;
  pendMask_[0] = pendMask_[1] = altMask_[0] = altMask_[1] = 0;
  pendOwn_[0] = pendOwn_[1] = altOwn_[0] = altOwn_[1] = 0;
  altOn_ = false;
  gameDied_ = false;
  yoshiDue_ = false;
  tilesReal_ = tilesAlt_ = false;
  babyCap_ = -1;
  babyMask_ = 0;
  std::memset(cloud_, 0xff, sizeof cloud_);
  portraitPass_ = portraitN_ = 0;
  portraitTiles_ = false;
  portraitPre_.clear();
  std::memset(p2Fire_, 0, sizeof p2Fire_);
  fireIn_ = false;
  firePass_ = 0;
  p2FireN_ = 0;
  carry_ = -1;
  bumpWait_ = 0;
  squash_[0] = squash_[1] = 0;
  pickMask_ = false;
  berryAt_ = berryKind_ = 0;
}

// His fireballs. The player's are the extended sprites' slots 8 and 9 alone
// (thrown at $00:FEA8: a free one of 9 and 8; their sprites $0200 + $02:9FA3,X,
// $F8 / $FC, a boss's room's $9FA5,X), two between both brothers: Mario's two
// out, Luigi threw none. His two kept here (each of the slots' 12 tables), in
// the slots for his turn (his throws into them) and for a second run of the
// slots' loop ($02:9B0A: after slot 8, 9 and 8 again with his), their
// sprites taken from what that run drew and put in free entries at the pack.
// (A Yoshi's fire, three of the other 8, $01:8EEF, is the Yoshi's: as it is.)
namespace {
const uint16_t kExtTables[12] = {0x170B, 0x1715, 0x171F, 0x1729, 0x1733, 0x173D,
                                 0x1747, 0x1751, 0x175B, 0x1765, 0x176F, 0x1779};
constexpr uint32_t kExtLoopNext = 0x029b12;  // (one slot's turn done: DEX)
constexpr uint16_t kExtLoopSlot = 0x9b0c;    // (STX $15E9; JSR $9B16)
}  // namespace

void SmwEngine::fireSwap() {
  uint8_t* w = snes_.wram;
  for (int t = 0; t < 12; t++)
    for (int k = 0; k < 2; k++) std::swap(w[kExtTables[t] + 8 + k], p2Fire_[t][k]);
}

bool SmwEngine::fireLoop() {
  CpuRegs& r = snes_.cpu.r;
  uint8_t* w = snes_.wram;
  if (firePass_ == 0) {
    if (!coop_ || ram(kMode) != 0x14 || (!p2Fire_[0][0] && !p2Fire_[0][1])) return false;
    // (the sprites as they are, those his could take hidden: what his run
    // changes is his)
    std::memcpy(fireSave_, &w[0x0200], 0x200);
    std::memcpy(fireSaveHi_, &w[0x0420], 0x80);
    std::memcpy(fireSaveBit_, hiBit_, sizeof hiBit_);
    for (int y : {0xf8, 0xfc, 0xa0, 0xa4}) {
      w[0x0201 + y] = 0xf0;
      hiBit_[y >> 2] = false;
    }
    std::memcpy(fireRef_, &w[0x0200], 0x200);
    fireSwap();
    firePass_ = 1;
    r.x = 9;
    r.pc = kExtLoopSlot;
    return true;
  }
  firePass_ = 0;
  for (int e = 0; e < 128; e++) {
    const int a = 4 * e;
    if (std::memcmp(&w[0x0200 + a], &fireRef_[a], 4) == 0 || w[0x0201 + a] == 0xf0) continue;
    if (p2FireN_ >= kMaxP2Fire) break;
    std::memcpy(&p2FireOam_[4 * p2FireN_], &w[0x0200 + a], 4);
    p2FireHi_[p2FireN_++] = (uint8_t)((w[0x0420 + e] & 3) | (hiBit_[e] ? 1 : 0));
  }
  std::memcpy(&w[0x0200], fireSave_, 0x200);
  std::memcpy(&w[0x0420], fireSaveHi_, 0x80);
  std::memcpy(hiBit_, fireSaveBit_, sizeof hiBit_);
  fireSwap();
  return false;
}

// (His fireballs' sprites: in the first free entries)
void SmwEngine::firePack() {
  uint8_t* w = snes_.wram;
  int k = 0;
  for (int e = 0; e < 128 && k < p2FireN_; e++) {
    if (w[0x0201 + 4 * e] != 0xf0) continue;
    std::memcpy(&w[0x0200 + 4 * e], &p2FireOam_[4 * k], 4);
    w[0x0420 + e] = p2FireHi_[k] & 3;
    k++;
  }
  p2FireN_ = 0;
}

// (A run of the loop never finished: the slots and sprites put back)
void SmwEngine::fireAbort() {
  if (firePass_) {
    std::memcpy(&snes_.wram[0x0200], fireSave_, 0x200);
    std::memcpy(&snes_.wram[0x0420], fireSaveHi_, 0x80);
    std::memcpy(hiBit_, fireSaveBit_, sizeof hiBit_);
    fireSwap();
    firePass_ = 0;
  }
  if (fireIn_) {
    fireSwap();
    fireIn_ = false;
  }
}

bool SmwEngine::coopOn() const {
  // (a level being played; not the game's own two-player game, $0DB2)
  return coop_ && ram(kMode) == 0x14 && ram(0x0db2) == 0;
}

// A brother's controller (0 Mario's, 1 Luigi's) where the game reads the
// player's, as it makes it ($00:86A0): $15 B Y Select Start and the pad,
// with A and X as B and Y; $16 newly pressed; $17 / $18 A X L R.
void SmwEngine::padFor(int who) {
  uint8_t* w = snes_.wram;
  const uint8_t hi = w[0x0da2 + who], lo = w[0x0da4 + who], phi = w[0x0da6 + who], plo = w[0x0da8 + who];
  w[0x15] = (uint8_t)((lo & 0xc0) | hi);
  w[0x16] = (uint8_t)((plo & 0x40) | phi);
  w[0x17] = lo;
  w[0x18] = plo;
}

// Iggy's and Larry's room ($0D9B $80), its floor a platform turned on Mode 7:
// a player on it is kept by his place on it unturned ($1436 / $1438: $00:CCEB,
// his position put from it at his update's start and it from that at its end).
// One for the two, each stood where the other had just been put, a step of
// his own on: both at one place, one behind the other, as soon as both were on
// it (a playtester: the other player gone during the fight). One each. (A
// keyhole's place elsewhere, not the players'.)
void SmwEngine::platSwap() {
  if (ram(0x0d9b) != 0x80) return;
  for (int i = 0; i < 4; i++) std::swap(snes_.wram[0x1436 + i], p2Plat_[i]);
}

void SmwEngine::swapIn() {
  uint8_t* w = snes_.wram;
  for (int i = 0; i < kVarCount; i++) {
    p1_[i] = w[kVars[i]];
    w[kVars[i]] = p2_[i];
  }
  platSwap();
  std::memcpy(pad_, &w[0x15], 4);
  padFor(roles_ ? 0 : 1);
  goalBefore_ = w[0x1493] != 0;
  stateBefore_ = p2_[vix(0x0071)];
  freezeBefore_ = w[0x009d];
}

void SmwEngine::swapOut() {
  uint8_t* w = snes_.wram;
  if (goalBy_ < 0 && !goalBefore_ && w[0x1493]) goalBy_ = roles_ ? 0 : 1;
  // (Hurt or given a power-up while in, by a sprite or a fireball: the game's
  // freeze for his animation, $9D, isn't his in co-op (see kMain), and
  // nothing ended it where the screen doesn't scroll sideways ($1411 0: a
  // boss's room, a vertical level, 88 of the 512 rooms): the game's player's
  // normal state sets it from the L / R scroll each frame only there
  // ($00:CDDD), and his own animation's end ($00:D15C) is in his turn, which
  // keeps $9D as it found it. The game stood still for good. As it was.)
  if (w[0x009d] && !freezeBefore_ && w[0x0071] != stateBefore_ && w[0x0071] >= 1 && w[0x0071] <= 4) w[0x009d] = 0;
  for (int i = 0; i < kVarCount; i++) {
    p2_[i] = w[kVars[i]];
    w[kVars[i]] = p1_[i];
  }
  platSwap();
  std::memcpy(&w[0x15], pad_, 4);
}

// The second brother beside the game's: its variables, a little behind, in
// his own form, not riding, carrying nothing.
void SmwEngine::coopSync() {
  const uint8_t form = p2Form_;
  for (int i = 0; i < kVarCount; i++) p2_[i] = ram(kVars[i]);
  // (behind him, else ahead, where the level has no blocks (a room's wall at
  // its start, crushing him at once); else where he is)
  const int mx = ram16(0x0094), my = (int16_t)ram16(0x0096);
  int x = mx;
  for (int d : {-16, 16, -24, 24})
    if (mx + d - ram16(kCamX) >= 8 - extL_ && mx + d >= 0 && clearAt(mx + d, my)) {
      x = mx + d;
      break;
    }
  // (Iggy's and Larry's room, $0D9B $80: a turning platform on Mode 7, no
  // blocks, another level's left in their place: he came in right where the
  // other was, hidden by him; on the platform beside him, the side its
  // middle is, and so by his place on it, see platSwap)
  std::memcpy(p2Plat_, &snes_.wram[0x1436], 4);
  if (ram(0x0d9b) == 0x80) {
    const int d = mx < 128 ? 16 : -16, on = ram16(0x1436) + d;
    x = mx + d;
    p2Plat_[0] = (uint8_t)on;
    p2Plat_[1] = (uint8_t)(on >> 8);
  }
  const uint8_t st = ram(0x0071);
  if (st >= 5 && st <= 7) x = mx;  // (coming out of a pipe or a cannon: in it with him)
  p2_[vix(0x0094)] = (uint8_t)x;
  p2_[vix(0x0095)] = (uint8_t)(x >> 8);
  p2_[vix(0x0019)] = form;
  for (uint16_t a : {0x007Bu, 0x187Au, 0x188Bu, 0x18DFu, 0x18E2u, 0x1470u, 0x148Fu, 0x1490u, 0x1497u, 0x18DCu, 0x1410u,
                     0x141Eu, 0x18ACu, 0x18AEu, 0x18AFu, 0x18DEu, 0x18E7u})
    p2_[vix(a)] = 0;
  // (his own Yoshi, not the game's player's: brought in at his turn, see
  // yoshiDue_; where Yoshi can't go ($1B9B) waiting outside, as the game's)
  p2_[vix(0x0DC1)] = p2Carry_ && ram(0x1b9b) ? 1 : 0;
  p2_[vix(0x13C7)] = p2Color_;
  p2Valid_ = true;
  p2Out_ = false;
  p2Wait_ = 0;
}

// Yoshis in the level: adults, babies, and eggs a Yoshi will hatch from (a
// block's, $151C its content); slot `but` not counted. In co-op there may be
// one each, two: a new one past that ends itself as the game's does past one,
// an egg holds a 1-up (see kYoshiInit).
int SmwEngine::yoshis(int but) const {
  int n = 0;
  for (int i = 0; i < 12; i++) {
    if (i == but || ram(0x14c8 + i) < 8) continue;
    const uint8_t k = ram(0x009e + i);
    n += k == 0x35 || k == 0x2d || (k == 0x2c && ram(0x151c + i) == 0x35);
  }
  return n;
}

// (as $02:A9E4: the sprite setting's normal slots, $02:A773 its top, $02:A7AC
// below its last)
int SmwEngine::freeSlot() const {
  const int set = ram(0x1692);
  const int top = snes_.peek(0x02a773 + set), floor = snes_.peek(0x02a7ac + set);
  for (int y = top; y != floor && y >= 0 && y < 12; y--)
    if (!ram(0x14c8 + y)) return y;
  return -1;
}

// The one being killed riding a Yoshi (the variables in, his or the
// game's): it runs off as when he's knocked off it ($01:F70E-F74B: $C2 2,
// running from him at $01:EBBE,Y), his Yoshi lost; it may be caught again.
void SmwEngine::yoshiRunsOff() {
  uint8_t* w = snes_.wram;
  const int s = w[0x18e2] - 1;
  if (!w[0x187a] || s < 0 || s >= 12 || w[0x009e + s] != 0x35 || w[0x14c8 + s] != 8) return;
  const int d = (int16_t)(uint16_t)((w[0x94] | w[0x95] << 8) - (w[0xe4 + s] | w[0x14e0 + s] << 8));
  w[0x163e + s] = 0x10;
  w[0x00c2 + s] = 2;
  w[0x00b6 + s] = snes_.peek(0x01ebbe + (d < 0 ? 1 : 0));
  w[0x1594 + s] = w[0x151c + s] = 0;
  w[0x187a] = w[0x0dc1] = w[0x18ae] = 0;
}

// A baby drawn into the second set (see kSprRun): the tiles of the pointers
// its turn changed kept there, VRAM's put back; its entries (those its turn
// changed) drawn from it in their own colours (see coopPack).
void SmwEngine::babyCapEnd() {
  uint8_t* w = snes_.wram;
  for (int k = 3; k < 5; k++) {
    const int lo = 2 * (k - 3);
    if (std::memcmp(&w[0x0d85 + 2 * k], &babyPtr_[lo], 2) != 0) copyTiles(ram16(0x0d85 + 2 * k), 32 * k, 32, -1);
    if (std::memcmp(&w[0x0d8f + 2 * k], &babyPtr_[4 + lo], 2) != 0) copyTiles(ram16(0x0d8f + 2 * k), 0x100 + 32 * k, 32, -1);
  }
  std::memcpy(&w[0x0d8b], babyPtr_, 4);
  std::memcpy(&w[0x0d95], babyPtr_ + 4, 4);
  for (int i = 0; i < 64; i++)
    if (std::memcmp(&w[0x0300 + 4 * i], &babyOam_[4 * i], 4) != 0 && w[0x0301 + 4 * i] != 0xf0) babyMask_ |= 1ull << i;
  babyCap_ = -1;
}

bool SmwEngine::ridden(int x) const {
  return (ram(0x187a) && ram(0x18e2) == x + 1) || (p2_[vix(0x187A)] && p2_[vix(0x18E2)] == x + 1);
}

// The game's player killed, the other playing on: they change places (their
// variables exchanged), the one killed dying in the second slot.
void SmwEngine::coopSwapRoles() {
  for (int i = 0; i < kVarCount; i++) std::swap(snes_.wram[kVars[i]], p2_[i]);
  platSwap();
  if (bubble_) {
    // (the one in a bubble now the game's: the other died; out of it, his own
    // update from now)
    bubble_ = false;
    snes_.wram[0x0073] = 0;
    snes_.wram[0x13e0] = 0;
    snes_.wram[0x1497] = 0x30;
  }
  roles_ = !roles_;
  // (the Yoshi kept for the second slot's: the other's now)
  p2Carry_ = p2_[vix(0x0DC1)] != 0;
  if (p2Carry_) p2Color_ = p2_[vix(0x13C7)];
  if (!firePass_ && !fireIn_) fireSwap();  // (each his own fireballs still: see fireLoop)
  if (carry_ >= 0) carry_ = 1 - carry_;  // (the slots' brothers exchanged)
  for (int8_t& c : cloud_)
    if (c >= 0) c = (int8_t)(1 - c);
  std::swap(squash_[0], squash_[1]);
}

// Sprites the brothers stand on or are held out of (platforms, lifts, solid
// blocks): by the game's code one's turn meets the one player. With the
// nearer brother's variables in for it (see nearer), the other fell through
// a platform his brother stood on; and the nearer is counted from the
// sprite's place, which for the platform on a chain is the right end of its
// circle, not the platform: a brother standing by it took it from the one
// riding. These have a turn with each brother in a frame instead, see
// rideEnd. Not the things carried, eaten, stomped or ridden as Yoshi is:
// what one brother does to those the other's turn would do again.
static bool stoodOn(uint8_t num) {
  switch (num) {
    case 0x41: case 0x42: case 0x43:              // dolphins
    case 0x49:                                    // the pipe that grows
    case 0x55: case 0x56: case 0x57: case 0x58:   // flying platforms
    case 0x59: case 0x5a:                         // turn block bridges
    case 0x5b: case 0x5c: case 0x5d: case 0x5e:   // floating, falling platforms
    case 0x5f:                                    // the platform on a chain
    case 0x61:                                    // the skulls' raft
    case 0x62: case 0x63:                         // platforms on a line
    case 0x6b: case 0x6c:                         // the walls' springboards
    case 0x6d:                                    // the invisible solid block
    case 0x83: case 0x84:                         // flying ? blocks
    case 0x8f:                                    // the scales
    case 0x9c:                                    // the hammer brother's blocks
    case 0xa3:                                    // the grey platform on a chain
    case 0xaf:                                    // the Boo block
    case 0xb1:                                    // the block that makes its way
    case 0xb7: case 0xb8:                         // carrot top lifts
    case 0xb9:                                    // the message box
    case 0xba:                                    // the timed lift
    case 0xbb:                                    // the grey moving block
    case 0xbc:                                    // Bowser's statue
    case 0xbf:                                    // the mega mole
    case 0xc0:                                    // the grey platform on lava
    case 0xc1:                                    // the flying grey blocks
    case 0xc4:                                    // the grey platform that falls
    case 0xc8:                                    // the light switch
      return true;
  }
  return false;
}

// The vertical blanks begun so far (line 225 of each frame of 262: the
// game's NMI). One inside a platform's two turns (the game running late)
// has written to the memory the first turn's end would put back.
uint64_t SmwEngine::rideNmis() const {
  return ((uint64_t)snes_.frameCount() * 262 + snes_.vPos() + 262 - 225) / 262;
}

bool SmwEngine::rideStart(int x) {
  const uint8_t* w = snes_.wram;
  if (x >= 12 || ram(0x14c8 + x) != 8) return false;
  // (Reznor's platform once he is off it, $151C: the game's solid block then,
  // $03:99EE; with him on it a thing touched, as an enemy is)
  if (!stoodOn(ram(0x009e + x)) && !(ram(0x009e + x) == 0xa9 && ram(0x151c + x))) return false;
  // (each on his own feet, playing: one carried or in a bubble meets nothing)
  if (bubble_ || carry_ >= 0 || w[0x0071] == 9 || !p2Valid_ || p2Out_ || p2_[vix(0x0071)] == 9) return false;
  return true;
}

// What the turn just run did to the brother it ran with (his variables as
// they were in rideVars_): 3 it stopped him coming up under it (the game's
// solid block, $01:B4D8: his speed up made $10 down; what a ? block or a
// message box answers, so kept over his brother's standing on it), 2 he
// stands on it ($1471), 1 it moved him or stopped him (any of his changed),
// 0 nothing.
int SmwEngine::rideDid(int slot) const {
  if (bv(slot, 0x1471)) return 2;
  if ((int8_t)rideVars_[vix(0x007d)] < 0 && bv(slot, 0x007d) == 0x10) return 3;
  for (int i = 0; i < kVarCount; i++)
    if (bv(slot, kVars[i]) != rideVars_[i]) return 1;
  return 0;
}

// The memory as it was in `from`, but for each brother's own variables: the
// game's player's are in it (the second's are kept apart, in p2_). And for
// the frame's flags, $10 / $11: the interrupts' own.
void SmwEngine::rideWorld(const uint8_t* from) {
  uint8_t* w = snes_.wram;
  uint8_t keep[160];
  for (int i = 0; i < kVarCount; i++) keep[i] = w[kVars[i]];
  const uint8_t f10 = w[0x0010], f11 = w[0x0011];
  std::memcpy(w, from, 0x20000);
  for (int i = 0; i < kVarCount; i++) w[kVars[i]] = keep[i];
  w[0x0010] = f10;
  w[0x0011] = f11;
}

// A platform's turn over (see stoodOn; kSprRun began it). Its first was with
// the brother further from it: the memory as it began is put back, but for
// his own variables, and its turn run again with the nearer. So each stands
// on it, is carried by it or pushed out of it, and it moved once. What it did
// besides (its own state, its sounds, its picture) is kept from one of the
// two: the one it carried (both: the game's player); else the one it moved;
// else the nearer.
// One killed by it, or the game's NMI inside a turn (the game late, see
// rideNmis): that turn stands as it went, the other not run.
bool SmwEngine::rideEnd() {
  CpuRegs& r = snes_.cpu.r;
  uint8_t* w = snes_.wram;
  const int pass = ridePass_;
  ridePass_ = 0;
  const bool gone = roles_ != rideRoles_ || rideNmis() != rideNmis_ || bubble_ || carry_ >= 0 || !p2Valid_ ||
                    p2Out_ || w[0x0071] == 9 || p2_[vix(0x0071)] == 9;
  if (gone) return false;
  // (the CPU as it was then: not the interrupts' lines, the system's)
  const auto regs = [&](const CpuRegs& from) {
    const CpuRegs now = r;
    r = from;
    r.waiting = now.waiting;
    r.stopped = now.stopped;
    r.nmiWanted = now.nmiWanted;
    r.irqWanted = now.irqWanted;
    r.intPending = now.intPending;
    r.resetWanted = now.resetWanted;
  };
  if (pass == 1) {
    rideActed_ = rideDid(rideFirst_);
    rideRegs_[1] = r;
    std::memcpy(rideRam_[1].data(), w, 0x20000);
    rideWorld(rideRam_[0].data());
    regs(rideRegs_[0]);
    ridePass_ = 2;
    return true;  // (kSprRun again: r.pc there)
  }
  const int second = 1 - rideFirst_;
  const int did = rideDid(second);
  if (did == 2 && rideActed_ == 2) rideBoth_++;
  // (a sound of the turn not kept: sent too, where the kept one sent none)
  static const uint16_t kSounds[] = {0x1df9, 0x1dfa, 0x1dfc};
  const uint8_t* began = rideRam_[0].data();
  uint8_t other[3];
  // (both standing on it: the game's player's kept, his drawing from it in
  // the game's own entries; his brother's is taken apart, see kRedrawA)
  const bool first = rideActed_ > did || (rideActed_ == did && did == 2 && rideFirst_ == 0);
  for (int i = 0; i < 3; i++) other[i] = first ? w[kSounds[i]] : rideRam_[1][kSounds[i]];
  if (first) {
    rideWorld(rideRam_[1].data());
    regs(rideRegs_[1]);
    rideFirsts_++;
  }
  for (int i = 0; i < 3; i++)
    if (!w[kSounds[i]] && other[i] != began[kSounds[i]]) w[kSounds[i]] = other[i];
  return first;  // (r.pc here still, as the first's turn ended)
}

// Which brother a sprite meets: the one riding it (Yoshi, his slot + 1 in
// $18E2), the one carrying it (status $0B: $1470), else the nearer.
int SmwEngine::nearer(int x) const {
  if (ram(0x14c8 + x) == 0) return 0;
  const bool p2Rides = p2_[vix(0x187A)] && p2_[vix(0x18E2)] == x + 1;
  if (ram(0x187a) && ram(0x18e2) == x + 1) return 0;
  if (p2Rides) return 1;
  if (ram(0x009e + x) == 0x35 && ram(0x14c8 + x) == 8) {
    // (A Yoshi is drawn by the one whose $18E2 is its (see Yoshi's drawing,
    // at the top), as its turn sets $18DF for the one it runs with. Two, one
    // each: the one riding the other's, the other brother's; neither riding,
    // the first to run this frame the nearer's, the second the other's.)
    const bool gRides = ram(0x187a) && ram(0x18e2), pRides = p2_[vix(0x187A)] && p2_[vix(0x18E2)];
    if (gRides != pRides) return gRides ? 1 : 0;
    if (!gRides) {
      if (ram(0x18df) && ram(0x18df) != x + 1) return 1;
      if (p2_[vix(0x18DF)] && p2_[vix(0x18DF)] != x + 1) return 0;
    }
  }
  if (ram(0x14c8 + x) == 0x0b) {
    const bool c1 = ram(0x1470) != 0, c2 = p2_[vix(0x1470)] != 0;
    if (c1 != c2) return c2 ? 1 : 0;
  }
  // (Lakitu's cloud with a rider, $C2: it goes to where the brother its turn
  // runs with is, $01:E866, and holds him. With both in it, it went from one
  // to the other every few frames. His who got in, see kSprRunEnd.)
  if (x < 12 && ram(0x009e + x) == 0x87 && ram(0x14c8 + x) == 8 && ram(0x00c2 + x) && cloud_[x] >= 0) return cloud_[x];
  // (The one touching it: one standing close beside an enemy, nearer its
  // corner than his brother coming down on it, took the stomp from him, who
  // then fell into it and was hurt. Both on it: the one coming down on it
  // from above, as the game takes a stomp, $01:A83B, his Y no lower than the
  // sprite's box less $14; the other's touch the next time.)
  if (carry_ < 0 && !bubble_ && p2Valid_ && !p2Out_) {
    const bool t0 = touching(0, x), t1 = touching(1, x);
    if (t0 != t1) return t1 ? 1 : 0;
    if (t0) {
      const int top = (int16_t)(ram(0x00d8 + x) | ram(0x14d4 + x) << 8) + (int8_t)snes_.rom[0x1b5e4 + (ram(0x1662 + x) & 0x3f)];
      // (the castles' bosses, $29, their own: Morton, Roy and Ludwig one in
      // the air and not going up, $01:D2D4; Iggy and Larry one in the air,
      // $01:FCCA; Lemmy and Wendy one falling at $10 or more, $03:CEAD)
      const int kid = ram(0x009e + x) == 0x29 ? ram(0x00c2 + x) : -1;
      const auto stomps = [&](int slot) {
        const int vy = (int8_t)bv(slot, 0x007d);
        if (kid >= 5) return vy >= 0x10;
        if (kid >= 0) return bv(slot, 0x0072) != 0 && (kid >= 3 || vy >= 0);
        return vy > 0 && (int16_t)(bv(slot, 0x0096) | bv(slot, 0x0097) << 8) <= top - 0x14;
      };
      const bool s0 = stomps(0), s1 = stomps(1);
      if (s0 != s1) return s1 ? 1 : 0;
      // (Neither or both: the one with a star, whose touch ends it; then the
      // one it can hurt, not the one still flashing from his last hurt, whom
      // it would pass through while his brother stood in it unharmed.)
      const bool st0 = bv(0, 0x1490) != 0, st1 = bv(1, 0x1490) != 0;
      if (st0 != st1) return st1 ? 1 : 0;
      const bool f0 = bv(0, 0x1497) != 0, f1 = bv(1, 0x1497) != 0;
      if (f0 != f1) return f1 ? 0 : 1;
    }
  }
  return nearerAt(ram(0x00e4 + x) | ram(0x14e0 + x) << 8, ram(0x00d8 + x) | ram(0x14d4 + x) << 8);
}

// A brother's box on a sprite's: the game's own, his at $03:B664 (X + 2, $0C
// wide; by small or ducking and by riding: Y offsets $03:B65C, heights
// $03:B660), the sprite's at $03:B69F (by $1662,X & $3F: $03:B56C X offsets,
// $B5A8 widths, $B5E4 Y offsets, $B620 heights), met as $03:B72B has it (edges
// included). Not one who isn't playing (dying, in a pipe).
// The bosses' own: Morton, Roy and Ludwig ($29, $C2 0-2) X - 8, $10 wide,
// Y + 8 ($13 in the shell, pose $69 on), $10 high ($01:D40B); Iggy and Larry
// ($C2 3 / 4) on the screen, the low bytes alone: theirs $14B8 - 8,
// $14BA + $60, $0F by $0C, his $7E + 2, $80 + $10, $0C by $0E ($01:FC84);
// Bowser ($A0) three boxes in turn, $24 to $26 ($03:B093).
bool SmwEngine::touching(int slot, int x) const {
  const std::vector<uint8_t>& rom = snes_.rom;
  if (rom.size() < 0x1b670 || bv(slot, 0x0071)) return false;
  const int num = ram(0x009e + x), kid = num == 0x29 ? ram(0x00c2 + x) : -1;
  if (kid == 3 || kid == 4) {
    const int bx = (uint8_t)(ram(0x14b8) - 8), by = (uint8_t)(ram(0x14ba) + 0x60);
    const int qx = (uint8_t)(bv(slot, 0x007e) + 2), qy = (uint8_t)(bv(slot, 0x0080) + 0x10);
    return qx <= bx + 0x0f && bx <= qx + 0x0c && qy <= by + 0x0c && by <= qy + 0x0e;
  }
  const int k = (bv(slot, 0x0073) || !bv(slot, 0x0019) ? 1 : 0) + (bv(slot, 0x187a) ? 2 : 0);
  const int px = (int16_t)(bv(slot, 0x0094) | bv(slot, 0x0095) << 8) + 2, pw = 0x0c;
  const int py = (int16_t)(bv(slot, 0x0096) | bv(slot, 0x0097) << 8) + rom[0x1b65c + k], ph = rom[0x1b660 + k];
  const int ex = (int16_t)(ram(0x00e4 + x) | ram(0x14e0 + x) << 8), ey = (int16_t)(ram(0x00d8 + x) | ram(0x14d4 + x) << 8);
  const auto meets = [&](int sx, int sw, int sy, int sh) {
    return px <= sx + sw && sx <= px + pw && py <= sy + sh && sy <= py + ph;
  };
  if (kid >= 0 && kid < 3) return meets(ex - 8, 0x10, ey + (ram(0x1602 + x) >= 0x69 ? 0x13 : 8), 0x10);
  const auto box = [&](int i) {
    return meets(ex + (int8_t)rom[0x1b56c + i], rom[0x1b5a8 + i], ey + (int8_t)rom[0x1b5e4 + i], rom[0x1b620 + i]);
  };
  if (num == 0xa0) return box(0x24) || box(0x25) || box(0x26);
  return box(ram(0x1662 + x) & 0x3f);
}

int SmwEngine::nearerAt(int sx, int sy) const {
  if (carry_ >= 0) return carry_;  // (one carrying the other: the one carried meets nothing)
  if (bubble_) return 0;            // (one in a bubble meets nothing)
  const auto d2 = [&](int px, int py) {
    const long dx = (int16_t)(uint16_t)(sx - px), dy = (int16_t)(uint16_t)(sy - py);
    return dx * dx + dy * dy;
  };
  const int px2 = p2_[vix(0x0094)] | p2_[vix(0x0095)] << 8, py2 = p2_[vix(0x0096)] | p2_[vix(0x0097)] << 8;
  return d2(px2, py2) < d2(ram16(0x0094), ram16(0x0096)) ? 1 : 0;
}

// The pose's tiles as the upload would send them (bank $7E, from $0D85 /
// $0D8F: 64 bytes to $6000 / $6100 each, $0D84 / 2 of them; $0D99: 32 bytes
// to $67F0), into pendTiles_; gb >= 0: the player sprites patch's bank to
// read them from instead ($8000 there for $7E:2000, see findPlayerGfx).
void SmwEngine::copyTiles(uint16_t src, int word, int words, int gb) {
  const uint8_t* w = snes_.wram;
  const std::vector<uint8_t>& rom = snes_.rom;
  for (int i = 0; i < words; i++) {
    const uint32_t a = src + 2 * i;
    const size_t f = (size_t)gb * 0x8000 + (a - 0x2000);
    pendTiles_[(word + i) & 0x7ff] = gb >= 0 && a >= 0x2000 && a + 1 < 0x2000 + kPlayerGfxSize && f + 1 < rom.size()
                                         ? (uint16_t)(rom[f] | rom[f + 1] << 8)
                                         : (uint16_t)(w[a & 0x1ffff] | w[(a + 1) & 0x1ffff] << 8);
  }
}

void SmwEngine::poseTiles(int gb) {
  const int n = std::max(1, ram(0x0d84) / 2);
  for (int k = 0; k < n && k < 5; k++) {
    copyTiles(ram16(0x0d85 + 2 * k), 32 * k, 32, gb);
    copyTiles(ram16(0x0d8f + 2 * k), 0x100 + 32 * k, 32, gb);
  }
  copyTiles(ram16(0x0d99), 0x7f0, 16, gb);
}

// The map in co-op: the player's picture by the lives (the player's drawing,
// $00:E2BD, into its entries $0300 + $E8 / $EC, top left) shown twice, Mario
// and beside him Luigi (his tiles, from his bank with the player sprites
// patch, and his colours for his form: $00:E2A2 by form * 2 + 1).
// (the map on screen: fading in, $0D; played, $0E; fading out into a level, $0F)
bool SmwEngine::mapShown() const { return ram(kMode) >= 0x0d && ram(kMode) <= 0x0f; }

void SmwEngine::mapPictures() {
  uint8_t* w = snes_.wram;
  int src[4], n = 0;
  for (int y = kOamB; y < kOamBEnd && n < 4; y += 4)
    if (w[0x0301 + y] != 0xf0 && w[0x0300 + y] < 0x48 && w[0x0301 + y] < 0x30 && !(w[0x0460 + y / 4] & 1)) src[n++] = y;
  if (!n) {
    portraitTiles_ = false;
    return;
  }
  // (into free entries early in drawing order: the map turns OAM priority
  // rotation on from $3F / 2 (entry $78, $3F = $F0), so those come in front
  // of the border's solid entries 0-15 over the picture's box. His before
  // Mario's, in front of them: Mario's cape over him otherwise.)
  const int first = (ram(0x003f) >> 1) & 0x7f;
  // (his own drawing of it, his pose, if made this frame: see kMapPortrait;
  // else the game's again, its pose in his tiles)
  const bool own = portraitTiles_ && portraitN_ > 0;
  const int m = own ? portraitN_ : n;
  uint8_t ent[8][4], hi[8];
  int slot[8], k = 0;
  for (int j = 0; j < m; j++) {
    std::memcpy(ent[j], own ? &portraitOam_[4 * j] : &w[0x0300 + src[j]], 4);
    ent[j][0] = (uint8_t)(ent[j][0] + 9);
    hi[j] = (own ? portraitHi_[j] : w[0x0460 + src[j] / 4]) & 2;
  }
  for (int j = 0; j < n; j++) {
    std::memcpy(ent[m + j], &w[0x0300 + src[j]], 4);
    ent[m + j][0] = (uint8_t)(ent[m + j][0] - 7);
    hi[m + j] = w[0x0460 + src[j] / 4];
    slot[k++] = 64 + src[j] / 4;
  }
  for (int i = 0; i < 128 && k < m + n; i++) {
    const int e = (first + i) & 127;
    if (w[0x0201 + 4 * e] == 0xf0) slot[k++] = e;
  }
  std::sort(slot, slot + k, [&](int a, int b) { return ((a - first) & 127) < ((b - first) & 127); });
  for (int j = 0; j < k; j++) {
    const int e = slot[j];
    std::memcpy(&w[0x0200 + 4 * e], ent[j < k - n ? j : j - (k - n) + m], 4);
    w[0x0420 + e] = hi[j < k - n ? j : j - (k - n) + m];
    if (j < k - n) pendMask_[e >> 6] |= 1ull << (e & 63);
  }
  if (!own) poseTiles(gfxBank_[1]);
  portraitTiles_ = false;
  const uint16_t pal = (uint16_t)(snes_.peek(0x00e2a2 + 2 * ((p2Form_ & 3) * 2 + 1)) |
                                  snes_.peek(0x00e2a3 + 2 * ((p2Form_ & 3) * 2 + 1)) << 8);
  for (int i = 6; i < 16; i++)
    pendPal_[i] = (uint16_t)(snes_.peek(pal + 2 * (i - 6)) | snes_.peek(pal + 2 * (i - 6) + 1) << 8);
}

// "MARIO START !" ($00:91B1: letters from $90D1 / $9105, colours $9139 /
// $916A, 8 px columns right to left from X $B0, its entries $0308 + $70 down
// to + 8, rows Y $68 and $70; the name's letters from $08, Luigi's from $0E):
// in co-op "MARIO & LUIGI START !" instead, centred, its entries from $0310
// on. The font has no "&": its four sprites drawn with tiles of their own
// (kAmpGlyph, in the font's style) from the second set (see coopLine).
namespace {
// (columns left to right: the letter's index into the game's tables, -1 a
// space, -2 the "&", two columns)
const int kStartLine[] = {13, 12, 11, 10, 9, 8, -1, -2, -1, 18, 17, 16, 15, 14, -1, 6, 5, 4, 3, 2, -1, 0};
constexpr int kStartFirst = 68;  // (the game's first entry: $0310)
constexpr uint8_t kAmpTile = 0x7a, kAmpAttr = 0x34;
// (its 8x8 tiles: top left, top right, bottom left, bottom right; VRAM words,
// planes 0-1 then 2-3; outlined, orange, yellow and white by row as the font)
const uint16_t kAmpGlyph[4][16] = {
    {0x1f00, 0x3000, 0x2200, 0x2700, 0x221d, 0x300f, 0x300f, 0x621d, 0x0000, 0x000f, 0x001d, 0x0018, 0x001d, 0x000f, 0x000f, 0x0000},
    {0xc000, 0x6000, 0x2000, 0x2000, 0x20c0, 0x7e80, 0xe21c, 0x629c, 0x0000, 0x0080, 0x00c0, 0x00c0, 0x00c0, 0x0080, 0x001c, 0x0000},
    {0x4738, 0x4d30, 0x4d30, 0x4738, 0x6200, 0x3000, 0x1f00, 0x0000, 0x0000, 0x0030, 0x0030, 0x0038, 0x001d, 0x000f, 0x0000, 0x0000},
    {0x0ef0, 0x8c70, 0x8678, 0x23dc, 0x3100, 0xf900, 0x8f00, 0x0000, 0x0000, 0x0070, 0x0078, 0x00dc, 0x00ce, 0x0006, 0x0000, 0x0000},
};
}  // namespace

void SmwEngine::startNames() {
  uint8_t* w = snes_.wram;
  int cols = 0;
  for (int c : kStartLine) cols += c == -2 ? 2 : 1;
  int sx = 128 - cols * 4, e = kStartFirst;
  auto put = [&](int x, int y, uint8_t tile, uint8_t attr) {
    const int a = 0x0200 + 4 * e;
    w[a] = (uint8_t)x;
    w[a + 1] = (uint8_t)y;
    w[a + 2] = tile;
    w[a + 3] = attr;
    w[0x0420 + e] = 0;
    e++;
  };
  for (int c : kStartLine) {
    if (c == -2) {
      for (int k = 0; k < 4; k++) put(sx + 8 * (k & 1), k < 2 ? 0x68 : 0x70, (uint8_t)(kAmpTile + k), kAmpAttr);
      sx += 16;
      continue;
    }
    if (c >= 0) {
      put(sx, 0x68, snes_.peek(0x0090d1 + c), snes_.peek(0x009139 + c));
      put(sx, 0x70, snes_.peek(0x009105 + c), snes_.peek(0x00916a + c));
    }
    sx += 8;
  }
  for (; e < kStartFirst + 28; e++) w[0x0201 + 4 * e] = 0xf0;  // (the game's own past ours)
}

// His update done: his variables kept, his sprites, pose and colours; the game's back.
void SmwEngine::endTurn() {
  uint8_t* w = snes_.wram;
  turn_ = 0;
  if (fireIn_) {
    fireSwap();
    fireIn_ = false;
  }
  const bool left = ram(kMode) != 0x14;  // (a pipe or a door he took: the level left)
  // ... his pose's tiles (bank $7E, from $0D85 / $0D8F: 64 bytes to
  // $6000 / $6100 each, $0D84 / 2 of them; $0D99: 32 bytes to $67F0)
  // and colours (6-15, from $0D82 in bank $00), as the upload would send them
  {
    // (with the player sprites patch, $7E:2000 holds the game's player's
    // tiles: his own from his bank)
    poseTiles(gfxBank_[roles_ ? 0 : 1]);
    if (ram(0x0d84)) {
      const uint16_t pal = ram16(0x0d82);
      for (int i = 6; i < 16; i++)
        pendPal_[i] = (uint16_t)(snes_.peek(pal + 2 * (i - 6)) | snes_.peek(pal + 2 * (i - 6) + 1) << 8);
    }
    std::memcpy(&w[kGfx], &keep_[kKeepCount], kGfxLen);  // (the game's player's to upload)
  }
  swapOut();
  for (int i = 0; i < kKeepCount; i++) w[kKeep[i]] = keep_[i];
  // his sprites: those his drawing put in the player's entries, and any
  // other it changed (his Yoshi's, drawn with him: see Yoshi's drawing, at the top), in their
  // order (the first in front: the rider on his Yoshi); those not in the
  // player's colours (palette 0) keep their own
  p2OamN_ = 0;
  p2Fresh_ = true;  // (his turn ran: see coopPack)
  for (int y = 0; y < 0x100; y += 4) {
    const bool player = (y >= kOamA && y < kOamAEnd) || (y >= kOamB && y < kOamBEnd);
    if (!player && std::memcmp(&w[0x0300 + y], &oamSave_[y], 4) == 0) continue;
    if (w[0x0301 + y] != 0xf0 && !p2Out_ && p2OamN_ < kMaxP2Oam) {
      std::memcpy(&p2Oam_[4 * p2OamN_], &w[0x0300 + y], 4);
      p2OamHi_[p2OamN_++] = (uint8_t)((w[0x0460 + y / 4] & 3) | (w[0x0303 + y] & 0x0e ? 0x80 : 0));
    }
    std::memcpy(&w[0x0300 + y], &oamSave_[y], 4);
    w[0x0460 + y / 4] = oamHiSave_[y / 4];
  }
  if (!p2Out_ && p2_[vix(0x0071)] != 9 && !bubble_) keepInView(1);
  tilesAlt_ = !p2Out_ && p2_[vix(0x18E2)] != 0;  // (his Yoshi drawn with him: the second set's Yoshi tiles its)
  p2Form_ = p2Out_ || p2_[vix(0x0071)] == 9 ? 0 : p2_[vix(0x0019)];
  if (left && !p2Out_) {
    // (the exit is picked from the game's player's screen: he's put where the other went in)
    for (uint16_t a : {0x0094u, 0x0095u, 0x0096u, 0x0097u}) w[a] = p2_[vix(a)];
  }
  p2Turns_++;
}

// (A turn the game's code never came back from: the message block's box
// opens by leaving the frame's loop from inside the player's update ($00:A1DA
// shows it from the next frame); his variables were left in, the game's
// player frozen as him. Ended at the next frame's start instead.)
void SmwEngine::cutShort() {
  if (turn_ == 1) endTurn();
  fireAbort();
  if (babyCap_ >= 0) babyCapEnd();
  if (sprSwap_ >= 0) {
    sprSwap_ = -1;
    swapOut();
  }
  ridePass_ = 0;  // (a platform's turn likewise: as it went)
  redraw_ = 0;
  if (camSwapped_) coopCam(false);
}

bool SmwEngine::coopExec(uint32_t pc) {
  CpuRegs& r = snes_.cpu.r;
  uint8_t* w = snes_.wram;
  const bool p2Here = p2Valid_ && !p2Out_ && p2_[vix(0x0071)] != 9;  // (in play: not out, not dying)
  switch (pc) {
    case kLevelFrame:
      cutShort();
      // (the current player: always Mario in a one-player game, co-op's; 1
      // only during a turn of Luigi's, see kDraw / kAfter. With the player
      // sprites patch, whose tiles go to $7E:2000 is picked by it here: Luigi
      // in the game's slot gets his, $0DB3 put back once they're copied.)
      if (!ram(0x0db2)) {
        gfxWindow_ = gfxBank_[1] >= 0 && roles_ && coopOn();
        w[0x0db3] = gfxWindow_ ? 1 : 0;
      }
      // (a message box up, $1426: closed by either brother's buttons, not
      // only the game's player's; it's read from $15-$18 this frame)
      if (coopOn() && ram(0x1426)) {
        for (int who = 0; who < 2; who++) {
          const uint8_t hi = w[0x0da2 + who], lo = w[0x0da4 + who], phi = w[0x0da6 + who], plo = w[0x0da8 + who];
          w[0x15] |= (uint8_t)((lo & 0xc0) | hi);
          w[0x16] |= (uint8_t)((plo & 0x40) | phi);
          w[0x17] |= lo;
          w[0x18] |= plo;
        }
      }
      return false;

    case kLevelFrameOn:
    case kLevelFrameBox:
      if (gfxWindow_) {
        gfxWindow_ = false;
        w[0x0db3] = 0;
      }
      return false;

    case kDraw:
      // (the game's slot holding Luigi: his controller and his colours)
      if (turn_ == 0 && roles_ && coopOn()) {
        padFor(1);
        w[0x0db3] = 1;
      }
      return false;

    case kAfter: {
      if (turn_ == 1) {
        endTurn();
        bumpFrame();
        bubbleFrame();
        doubleFrame();
        return false;
      }
      // The game's player's update done: the second brother's turn. (The
      // bubble, where his drawing in this turn puts him: drawn round him in
      // the next picture, as these sprites are; the last one's in this.)
      bubShow_ = bubPend_;
      bubPend_.on = coopOn() && bubble_ && p2Valid_ && !p2Out_;
      if (bubPend_.on) {
        bubPend_.x = (int16_t)(p2_[vix(0x0094)] | p2_[vix(0x0095)] << 8) + 8 - ram16(kCamX);
        const bool rides = p2_[vix(0x187A)] != 0;  // (his Yoshi in it with him: see canBubble)
        bubPend_.y = (int16_t)(p2_[vix(0x0096)] | p2_[vix(0x0097)] << 8) + (rides ? 28 : 24) - (int16_t)ram16(0x001c);
        bubPend_.r = rides ? 27 : 16;
      }
      if (!coopOn()) {
        p2OamN_ = 0;
        return false;
      }
      w[0x0db3] = 0;  // (the game's turn's, see kDraw: roles may have changed in it)
      // (LUIGI under MARIO: see coopLine. The level ended: the one who ended
      // it there, the course clear's name read from it, the other above.)
      if (!w[0x1493]) goalBy_ = -1;
      else if (goalBy_ < 0) goalBy_ = roles_ ? 1 : 0;
      for (int i = 0; i < 5; i++) w[0x0ef9 + i] = (uint8_t)((goalBy_ == 0 ? 0x30 : 0x40) + i);
      musicTick();
      // (his Yoshi kept as the game keeps its player's: riding one as the
      // area ends; a new area's brought in with him, see kYoshiSpawn)
      if (p2Valid_ && !p2Out_ && p2_[vix(0x0071)] != 9) {
        p2Carry_ = p2_[vix(0x0DC1)] != 0;
        if (p2Carry_) p2Color_ = p2_[vix(0x13C7)];
      }
      if (!p2Valid_) {
        coopSync();
        yoshiDue_ = p2Carry_ && !ram(0x1b9b);
      }
      // (the Yoshi tiles' sets: VRAM's the game's player's Yoshi's, drawn
      // with him; the second his, see endTurn; a baby's, see kSprRun)
      tilesReal_ = ram(0x18e2) != 0;
      tilesAlt_ = false;
      for (int c = 0; c < 2; c++)
        idle_[c] = (w[0x0da2 + c] | (w[0x0da4 + c] & 0xf0)) ? 0 : std::min(idle_[c] + 1, 1 << 20);
      if (!p2Out_ && p2_[vix(0x0071)] != 9 && ram(0x0071) != 9) keepInView(0);
      if (p2Out_) {
        // Out: back beside the other for a life, the other on his feet.
        p2OamN_ = 0;
        // (With bubbles: in one, the other needn't be on his feet.)
        if (++p2Wait_ < 90 || (ram(0x0072) && !bubble) || ram(0x0071) || ram(0x009d) || ram(0x0dbe) == 0 || ram(0x1493))
          return false;
        w[0x0dbe]--;
        coopSync();
        p2_[vix(0x0019)] = 0;
        p2_[vix(0x1497)] = 0x7f;  // (flashing, as after a hit)
        p2_[vix(0x0071)] = 0;
        // (the other riding a Yoshi too: he came back beside him with no
        // bubble, in the air if the Yoshi was)
        if (bubble) {
          bubbleStart((int16_t)ram16(0x0094) + (ram(0x0076) ? -26 : 26), (int16_t)ram16(0x0096) - 40);
          p2_[vix(0x1497)] = 0;
        }
      }
      for (int i = 0; i < kKeepCount; i++) keep_[i] = w[kKeep[i]];
      std::memcpy(&keep_[kKeepCount], &w[kGfx], kGfxLen);
      std::memcpy(oamSave_, &w[0x0300], 0x100);
      std::memcpy(oamHiSave_, &w[0x0460], 0x40);
      for (int y = kOamA; y < kOamAEnd; y += 4) w[0x0301 + y] = 0xf0;
      for (int y = kOamB; y < kOamBEnd; y += 4) w[0x0301 + y] = 0xf0;
      swapIn();
      // (in a bubble: only his drawing runs, and with it his Yoshi's, whose
      // tongue his Y would put out, $01:F1E5)
      if (bubble_) w[0x15] = w[0x16] = w[0x17] = w[0x18] = 0;
      if (pickMask_) {  // (his Y press picked the other up: not his fireball's, his cape's too)
        pickMask_ = false;
        w[0x16] &= (uint8_t)~0x40;
        w[0x18] &= (uint8_t)~0x40;
      }
      fireSwap();  // (his fireballs in slots 8 and 9: see fireLoop)
      fireIn_ = true;
      w[0x0db3] = roles_ ? 0 : 1;  // (his colours: the player's palette is picked by it, $00:E314)
      // (the level's end: the game walks its player off; he goes along)
      if (ram(0x1493)) std::memcpy(&w[0x15], pad_, 4);
      turn_ = 1;
      turnFrame_ = snes_.frameCount();
      r.pc = kDraw & 0xffff;
      // (his Yoshi brought in first, as the game's ($00:FC98-FCEB, X its
      // slot), returning to his drawing as from a JSL; no free slot: next frame)
      const int slot = yoshiDue_ && r.mf && r.xf ? freeSlot() : -1;
      if (slot >= 0) {
        yoshiDue_ = false;
        const uint16_t ret = (kDraw & 0xffff) - 1;
        snes_.poke(r.sp, 0x00);
        snes_.poke((uint16_t)(r.sp - 1), (uint8_t)(ret >> 8));
        snes_.poke((uint16_t)(r.sp - 2), (uint8_t)ret);
        r.sp = (uint16_t)(r.sp - 3);
        r.x = (uint16_t)slot;
        r.pc = kYoshiSpawn & 0xffff;
      }
      return true;
    }

    case kMain:
      // His update: not the frame's own work (the frame counter $14, the
      // keyhole, the shared timers $14A9-$14AE): his timers counted down,
      // his state's routine run.
      if (turn_ != 1) {
        bumpPickup();
        return false;
      }
      w[0x78] = 0;
      if (ram(0x13fb)) {
        r.pc = kMainEnd & 0xffff;
        return true;
      }
      // (as the game's: not while the game is frozen, $9D, which it is for
      // the player's death, growing, a pipe; his own such states, $71, don't
      // freeze it in co-op: his timers held through them all the same)
      if (!ram(0x009d) && !ram(0x0071))
        for (int a = 0x14a8; a >= 0x1496; a--)
          if (w[a]) w[a]--;
      r.pc = kMainTimers & 0xffff;
      return true;

    case kMainTimers:
      // (a brother being carried: his state's routine not run, the frame's
      // own work done; he's put in the other's hands, see bumpFrame)
      // (or in a bubble: see bubbleFrame)
      if (!coopOn() || !(carried(turn_ == 1 ? 1 : 0) || (turn_ == 1 && bubble_))) return false;
      r.pc = kMainEnd & 0xffff;
      return true;

    // The level's end in his turn: he walks, falls and poses with the other;
    // its timer, tally, fade and circle not run a second time (they went by at
    // twice the speed, the level left before its tune was over).
    case kEndBoss:
    case kEndVert:
      if (turn_ != 1) return false;
      r.pc = kEndRts & 0xffff;
      return true;
    case kEndGoal:
      if (turn_ != 1) return false;
      r.pc = kEndGoalOn & 0xffff;
      return true;
    case kEndStop:
      if (turn_ != 1) return false;
      r.pc = kEndStopOn & 0xffff;
      return true;
    case kEndPose:
      if (turn_ != 1) return false;
      r.pc = (ram(0x1492) ? kEndPoseRts : kEndWalk) & 0xffff;
      return true;
    case kEndWalked:
      if (turn_ != 1) return false;
      r.pc = kEndWalkRts & 0xffff;
      return true;

    case kDeathEnd:
      // His death's jump over: out (no life taken yet, the level goes on).
      if (turn_ != 1) return false;
      p2Out_ = true;
      p2Wait_ = 0;
      if (!ram(0x1b9b)) p2Carry_ = false;  // (his Yoshi lost, as the game's at $00:D0D0, unless waiting outside)
      r.pc = kDeathRts & 0xffff;
      return true;

    case kFallCheck: {
      if (!coopOn()) return false;
      const bool vlevel = ram(0x005b) & 1;
      const int maxY = vlevel ? std::max(0, (ram(0x005f) - 1) * 256) : 0xc0;
      const int d = (int16_t)ram16(0x0096) - maxY;
      r.pc = (uint16_t)(d >= 256 && d < 0x4000 ? kFallKill : kFallSafe);
      return true;
    }

    case kKill:
    case kKill2:
      if (!coopOn()) return false;
      {
        const uint16_t s = r.sp;
        lastKill_ = (uint32_t)(snes_.peek(s + 4) | snes_.peek(s + 5) << 8 | snes_.peek(s + 6) << 16) - 3 +
                    ((turn_ == 1 || sprSwap_ >= 0) ? 1u << 24 : 0);
      }
      if (!killing_) {
        // (who killed him: the JSL's return on the stack, less 3; the timer
        // run out, $00:8E6B, ends it for both. Not the timer reading 000: a
        // level without one, Yoshi's House, reads that all along.)
        const uint16_t s = r.sp;
        const uint32_t ret = (uint32_t)(snes_.peek(s + 1) | snes_.peek(s + 2) << 8 | snes_.peek(s + 3) << 16);
        timeUpKill_ = ret - 3 == 0x008e6b;
      }
      if (pc == kKill || !killing_) {
        deathHold_[0] = ram(0x009d);
        deathHold_[1] = ram(0x1dfb);
        deathHold_[2] = ram(0x0dda);
      }
      killing_ = true;
      if (p2Valid_ && (turn_ == 1 || sprSwap_ >= 0 || !p2Out_)) yoshiRunsOff();
      return false;

    case kStartName:
      // (This table goes to the PPU without kUpload: the map's last masks,
      // Luigi's picture on it, were still on, and the "&" went without its
      // tiles (see coopLine).)
      if (coop_) {
        altOn_ = false;
        altMask_[0] = altMask_[1] = altOwn_[0] = altOwn_[1] = 0;
      }
      if (coop_ && !ram(0x0db2) && !ram(0x1425)) startNames();
      return false;

    case kClearName:
      if (!coop_ || ram(0x0db2) || goalBy_ < 0) return false;
      r.pc = goalBy_ == 1 ? 0xccb6 : 0xccc8;
      return true;

    case kKillEnd: {
      if (!killing_) return false;  // (the hurt routine's way out, no kill)
      killing_ = false;
      if (!coopOn() || !p2Valid_) return false;
      const bool his = turn_ == 1 || sprSwap_ >= 0;
      // (time up kills both: as it is)
      if (!his && (p2Out_ || timeUpKill_ || p2_[vix(0x0071)] == 9)) {
        musicDrop();  // (the game's own death, the level left: its tune's the last)
        return false;
      }
      if (!his) coopSwapRoles();
      // the death's freeze and the music's end undone: the level goes on (its tune played, see deathTune)
      w[0x009d] = deathHold_[0];
      w[0x0dda] = deathHold_[2];
      deathTune();
      return false;
    }

    case kSprStart:
      if (!coopOn() || !p2Here) return false;
      // (the loop's own setup, $01:808F-80A4, for him)
      p2_[vix(0x1470)] = p2_[vix(0x148F)];
      p2_[vix(0x148F)] = 0;
      p2_[vix(0x1471)] = 0;
      p2_[vix(0x18C2)] = 0;
      p2_[vix(0x18E2)] = p2_[vix(0x18DF)];
      p2_[vix(0x18DF)] = 0;
      return false;

    case kSprRun: {
      if (!coopOn() || sprSwap_ >= 0) return false;
      const int x = r.x & 0xff;
      // (a baby Yoshi: VRAM's Yoshi tiles taken, the second set's; both
      // taken can't be, three Yoshis, see yoshis)
      if (x < 12 && babyCap_ < 0 && ram(0x009e + x) == 0x2d && ram(0x14c8 + x) >= 8) {
        if (!tilesReal_) {
          tilesReal_ = true;
        } else if (!tilesAlt_) {
          tilesAlt_ = true;
          babyCap_ = x;
          std::memcpy(babyPtr_, &w[0x0d8b], 4);
          std::memcpy(babyPtr_ + 4, &w[0x0d95], 4);
          std::memcpy(babyOam_, &w[0x0300], 0x100);
        }
      }
      if (!p2Here && x < 12 && ram(0x009e + x) == 0x87 && cloud_[x] == 1 && w[0x00c2 + x]) {
        // (his cloud, him out or dying: let go where it is, not gone to the
        // game's player)
        w[0x00c2 + x] = 0;
        cloud_[x] = -1;
      }
      if (!p2Here) {
        // (him out or dying: a Yoshi not the game's player's, his, would run
        // with the game's in and take its $18DF from the game's own Yoshi
        // (see nearer), which the game's player would then be riding. With
        // the game's player having one, it's gone.)
        if (p2Valid_ && x < 12 && ram(0x009e + x) == 0x35 && ram(0x14c8 + x) == 8 && ram(0x18e2) != x + 1 &&
            (ram(0x18e2) || (ram(0x18df) && ram(0x18df) != x + 1)))
          w[0x14c8 + x] = 0;
        return false;
      }
    }
      {
        const int x = r.x & 0xff;
        int who = nearer(x);
        if (ridePass_ == 2) {
          who = 1 - rideFirst_;
        } else if (rideStart(x)) {
          // (a platform: a turn with each, the further brother's first)
          if (rideRam_[0].empty()) rideRam_[0].resize(0x20000), rideRam_[1].resize(0x20000);
          ridePass_ = 1;
          rideFirst_ = who = 1 - who;
          rideRoles_ = roles_;
          rideNmis_ = rideNmis();
          rideRegs_[0] = r;
          std::memcpy(rideRam_[0].data(), w, 0x20000);
          rideTurns_++;
        }
        if (ridePass_)
          for (int i = 0; i < kVarCount; i++) rideVars_[i] = bv(who, kVars[i]);
        if (who) {
          sprSwap_ = x;
          turnFrame_ = snes_.frameCount();
          swapIn();
          // (in a bubble on his Yoshi: its turn not his buttons', nor the
          // press that popped it this frame: A let him off it, $01:ED9A)
          if (bubble_ || bubPopFrame_ == snes_.frameCount()) w[0x15] = w[0x16] = w[0x17] = w[0x18] = 0;
          p2Swaps_++;
        }
      }
      return false;

    case kSprRunEnd:
      if (babyCap_ >= 0) babyCapEnd();
      if (const int x = ram(0x15e9); x < 12 && ram(0x009e + x) == 0x87 && !ridePass_)
        cloud_[x] = (int8_t)(ram(0x14c8 + x) == 8 && ram(0x00c2 + x) ? (sprSwap_ >= 0 ? 1 : 0) : -1);
      if (sprSwap_ >= 0) {
        sprSwap_ = -1;
        swapOut();
      }
      if (ridePass_) return rideEnd();
      return false;

    case kMusicSend:
      // (other music sent in a death's tune, a star's or a switch's, begun or
      // run out: the game's own from here; the chip as it was before the tune
      // would bring back what it has ended)
      // (a pack's patch: $80 is its fade for a pause, the music to go on after)
      if (musicBack_ > 0 && (r.a & 0xff) != 0 && (r.a & 0xff) != 9 &&
          !((r.a & 0xff) == 0x80 && snes_.msu && ram(0x13d4)))
        musicDrop();
      return false;

    case kChainOver: {
      if (!coopOn() || !r.mf) return false;
      const int his = (int16_t)ram16(0x0080), its = (int16_t)(uint16_t)(ram16(0x14ba) - ram16(0x001c));
      r.pc = (uint16_t)(his + 0x18 >= its - 8 ? kChainOff : kChainOn);
      return true;
    }

    case kRedrawA:
    case kRedrawB:
    case kRedrawC:
      if (!coopOn() || turn_ || redraw_) return false;
      // (the game's slot holding Luigi: his colours, as when he's drawn in his
      // turn, see kDraw. On a turning platform, a chained one's, he was Mario
      // as long as his brother was dying or out.)
      if (sprSwap_ < 0) {
        if (roles_) {
          redraw_ = (uint8_t)(w[0x0db3] | 0x40);
          w[0x0db3] = 1;
        }
        return false;
      }
      // (not standing on it: where his turn drew him. The platform draws the
      // player once more as he leaves it, by its own flag, $160E,X; with a
      // turn each that's set by the brother on it, and the other, anywhere,
      // would be drawn again each frame, a frame ahead.)
      if (!w[0x1471]) {
        r.pc = (uint16_t)(pc + 4);
        return true;
      }
      std::memcpy(&keep_[kKeepCount], &w[kGfx], kGfxLen);
      std::memcpy(oamSave_, &w[0x0300], 0x100);
      std::memcpy(oamHiSave_, &w[0x0460], 0x40);
      for (int y = kOamA; y < kOamAEnd; y += 4) w[0x0301 + y] = 0xf0;
      for (int y = kOamB; y < kOamBEnd; y += 4) w[0x0301 + y] = 0xf0;
      redraw_ = (uint8_t)(w[0x0db3] | 0x80);
      w[0x0db3] = roles_ ? 0 : 1;  // (his colours)
      return false;

    case kRedrawA + 4:
    case kRedrawB + 4:
    case kRedrawC + 4: {
      if (!redraw_) return false;
      w[0x0db3] = redraw_ & 0x3f;
      if (redraw_ & 0x40) {
        redraw_ = 0;
        return false;
      }
      redraw_ = 0;
      redraws_++;
      poseTiles(gfxBank_[roles_ ? 0 : 1]);
      if (ram(0x0d84)) {
        const uint16_t pal = ram16(0x0d82);
        for (int i = 6; i < 16; i++)
          pendPal_[i] = (uint16_t)(snes_.peek(pal + 2 * (i - 6)) | snes_.peek(pal + 2 * (i - 6) + 1) << 8);
      }
      std::memcpy(&w[kGfx], &keep_[kKeepCount], kGfxLen);
      p2OamN_ = 0;
      for (int y = 0; y < 0x100; y += 4) {
        const bool player = (y >= kOamA && y < kOamAEnd) || (y >= kOamB && y < kOamBEnd);
        if (!player && std::memcmp(&w[0x0300 + y], &oamSave_[y], 4) == 0) continue;
        if (w[0x0301 + y] != 0xf0 && !p2Out_ && p2OamN_ < kMaxP2Oam) {
          std::memcpy(&p2Oam_[4 * p2OamN_], &w[0x0300 + y], 4);
          p2OamHi_[p2OamN_++] = (uint8_t)((w[0x0460 + y / 4] & 3) | (w[0x0303 + y] & 0x0e ? 0x80 : 0));
        }
        std::memcpy(&w[0x0300 + y], &oamSave_[y], 4);
        w[0x0460 + y / 4] = oamHiSave_[y / 4];
      }
      return false;
    }

    case kSprDone:
      if (!coopOn() || !p2Here) return false;
      // (carrying his brother: carrying, as a carried sprite's turn sets it
      // each frame, $01:A126, for his pose and what he can't do with it)
      if (carry_ >= 0) bv(carry_, 0x148F) = bv(carry_, 0x1470) = 1;
      if (!p2_[vix(0x18DF)]) p2_[vix(0x187A)] = p2_[vix(0x188B)] = 0;
      return false;

    case kCam:
      coopCam(true);
      return false;

    case kCamSet:
    case kCamEnd:
      coopCam(false);
      return false;

    case kEdgeDeath:
    case kEdgeRight:
    case kEdgeLeft:
      if (!coopOn() || (ram(0x005b) & 1)) return false;
      return wideEdges(pc);

    case kSparkleEnd:
      if (sprSwap_ == 0x200) {
        sprSwap_ = -1;
        swapOut();
        return false;
      }
      if (!coopOn() || !p2Here || sprSwap_ >= 0 || p2_[vix(0x1490)] < 8 || ram(0x009d)) return false;
      sprSwap_ = 0x200;
      turnFrame_ = snes_.frameCount();
      swapIn();
      r.pc = kSparkle & 0xffff;
      return true;

    case kCapeEnd:
      if (sprSwap_ == 0x201) {
        sprSwap_ = -1;
        swapOut();
        return false;
      }
      if (!coopOn() || !p2Here || sprSwap_ >= 0 || !p2_[vix(0x13E8)]) return false;
      sprSwap_ = 0x201;
      turnFrame_ = snes_.frameCount();
      swapIn();
      r.pc = kCape & 0xffff;
      return true;

    // Yoshi, one each (see yoshis): a new one ends itself only past two, a
    // block's egg holds a 1-up only then, an egg hatches a baby but then
    // (past one while he's out, as the game's: see kSprRun).
    case kYoshiInit:
      if (!coopOn() || !p2Valid_) return false;
      r.pc = yoshis(r.x & 0xff) >= (p2Here ? 2 : 1) ? 0x83eb : 0x83ee;
      return true;

    case kEggBlock:
      if (!coopOn() || !p2Valid_ || !r.xf) return false;
      r.y = (uint16_t)(yoshis(r.x & 0xff) >= (p2Here ? 2 : 1) ? 1 : 0);
      r.pc = 0x89fb;
      return true;

    case kBlockSprite:
      return doubleItem(r.x & 0xff);

    case kMidway: {
      // (the other brother's variables: the game's player's kept aside in
      // the second's turn, else the second's; not while he's dying or
      // changing form, $71 9 and 1-4, which set his form themselves)
      if (!doubleItems || !coopOn() || !p2Valid_ || p2Out_) return false;
      uint8_t* o = (turn_ == 1 || sprSwap_ >= 0) ? p1_ : p2_;
      const uint8_t st = o[vix(0x0071)];
      if (o[vix(0x0019)] == 0 && st != 9 && !(st >= 1 && st <= 4)) {
        o[vix(0x0019)] = 1;
        midways_++;
      }
      return false;
    }

    // A Yoshi's berry, its own (see kBerryBite): the slot's the sprite loop's, $15E9.
    case kBerryBite:
    case kBerryTongue: {
      const int s = ram(0x15e9);
      if (!coopOn() || s >= 12 || ram(0x009e + s) != 0x35) return false;  // (a Yoshi's: a baby one's is the game's)
      berryType_[s] = ram(0x18d6);
      berryKind_ |= (uint16_t)(1 << s);
      if (pc == kBerryBite) {
        std::memcpy(berryPos_[s], &w[0x18b0], 4);
        berryAt_ |= (uint16_t)(1 << s);
      }
      return false;
    }

    case kBerryGone: {
      const int s = ram(0x15e9);
      if (!coopOn() || s >= 12 || !(berryAt_ >> s & 1)) return false;
      berryAt_ &= (uint16_t)~(1 << s);
      if (std::memcmp(&w[0x18b0], berryPos_[s], 4) != 0) berryFixed_++;
      std::memcpy(&w[0x18b0], berryPos_[s], 4);
      return false;
    }

    case kBerryCount: {
      const int s = ram(0x15e9);
      if (!coopOn() || s >= 12) return false;
      // (kinds kept for Yoshis that are no more: not theirs to count)
      for (int i = 0; i < 12; i++)
        if ((berryKind_ >> i & 1) && (ram(0x009e + i) != 0x35 || ram(0x14c8 + i) < 8)) {
          berryKind_ &= (uint16_t)~(1 << i);
          berryAt_ &= (uint16_t)~(1 << i);
        }
      if (berryKind_ >> s & 1) {
        berryKind_ &= (uint16_t)~(1 << s);
        w[0x18d6] = berryType_[s];
      } else if (berryKind_) {
        w[0x18d6] = 0;  // (the other's berry, not yet eaten: its kind stays its)
      }
      return false;
    }

    case kEggHatch:
      if (!coopOn() || !p2Valid_) return false;
      r.pc = yoshis(r.x & 0xff) >= (p2Here ? 2 : 1) ? 0xf788 : 0xf78a;
      return true;

    case kMapPortraitRun:
      // (the state the map's picture is drawn from: see kMapPortrait)
      if (portraitPass_ == 0 && coop_ && !ram(0x0db2) && mapShown()) {
        portraitPre_.assign(w, w + 0x2000);
        portraitRegs_[0] = r.x;
        portraitRegs_[1] = r.y;
        portraitRegs_[2] = (uint16_t)((r.xf ? 1 : 0) | (r.mf ? 2 : 0) | (r.c ? 4 : 0) | (r.z ? 8 : 0) | (r.n ? 16 : 0) |
                                      (r.v ? 32 : 0));
      }
      return false;

    case kMapPortrait: {
      // The map's picture drawn: drawn again as him from the state before
      // it (his form), his kept for mapPictures, then all as the game's
      // drawing left it.
      if (!coop_ || ram(0x0db2) || !mapShown() || portraitPre_.size() != 0x2000) {
        portraitPass_ = 0;
        return false;
      }
      if (portraitPass_ == 0) {
        portraitPost_.assign(w, w + 0x2000);
        std::memcpy(w, portraitPre_.data(), 0x2000);
        w[0x0019] = p2Form_;
        r.x = portraitRegs_[0];
        r.y = portraitRegs_[1];
        const uint16_t p = portraitRegs_[2];
        r.xf = p & 1;
        r.mf = p & 2;
        r.c = p & 4;
        r.z = p & 8;
        r.n = p & 16;
        r.v = p & 32;
        portraitPass_ = 1;
        r.pc = kMapPortraitRun & 0xffff;
        return true;
      }
      portraitN_ = 0;
      for (int y = kOamB; y < kOamBEnd && portraitN_ < 4; y += 4)
        if (w[0x0301 + y] != 0xf0 && w[0x0300 + y] < 0x48 && w[0x0301 + y] < 0x30 && !(w[0x0460 + y / 4] & 1)) {
          std::memcpy(&portraitOam_[4 * portraitN_], &w[0x0300 + y], 4);
          portraitHi_[portraitN_++] = w[0x0460 + y / 4];
        }
      poseTiles(gfxBank_[1]);
      portraitTiles_ = true;
      std::memcpy(w, portraitPost_.data(), 0x2000);
      portraitPre_.clear();
      portraitPass_ = 0;
      return false;
    }

    case kUpload:
      // (the frame's sprites and the player's tiles go to the PPU now: his
      // with them. A frame that made none (paused, a message box): the table
      // as it was, his in it as he was.)
      if (!packed_) return false;
      packed_ = false;
      altOwn_[0] = pendOwn_[0];
      altOwn_[1] = pendOwn_[1];
      pendOwn_[0] = pendOwn_[1] = 0;
      altMask_[0] = pendMask_[0];
      altMask_[1] = pendMask_[1];
      std::memcpy(altTiles_, pendTiles_, sizeof altTiles_);
      std::memcpy(altPal_, pendPal_, sizeof altPal_);
      altOn_ = coop_ && (altMask_[0] | altMask_[1]);
      pendMask_[0] = pendMask_[1] = 0;
      return false;
  }
  for (const ObjLoop& o : kObjLoops) {
    if (pc == o.call) {
      if (!coopOn() || !p2Here || sprSwap_ >= 0) return false;
      const int x = r.x & 0xff;
      if (nearerAt(ram(o.xl + x) | ram(o.xh + x) << 8, ram(o.yl + x) | ram(o.yh + x) << 8)) {
        sprSwap_ = 0x100 + x;
        turnFrame_ = snes_.frameCount();
        swapIn();
        p2Swaps_++;
      }
      return false;
    }
    if (pc == o.ret) {
      if (sprSwap_ >= 0) {
        sprSwap_ = -1;
        swapOut();
      }
      if (pc == kExtLoopNext && (r.x & 0xff) == 8) return fireLoop();
      return false;
    }
  }
  return false;
}

// The player held inside the view ($00:E9A1-E9CC: pushed back past camera +
// 8 / + 232, crushed in the 16 px past either side): the wide view's edges
// instead (not past the level's ends). Co-op's, the camera being the two's;
// and a room the camera doesn't scroll in ($1411 0), whose view is wide too.
bool SmwEngine::wideEdges(uint32_t pc) {
  CpuRegs& r = snes_.cpu.r;
  const int cam = ram16(0x1462);
  const int left = std::max(cam - extL_, 0) + 8;
  // (an auto-scrolling room's right edge the 4:3 picture's: see autoLimit_)
  const int edgeR = autoLimit_ ? 256 : 256 + extR_;
  const int right = std::min(cam + edgeR, std::max(256, ram(kScreens) * 256)) - 24;
  if (pc == kEdgeDeath) {
    // (a resting brother: neither held nor crushed by the view's edges;
    // left behind, brought to the other, see keepInView)
    const int slot = (turn_ == 1 || sprSwap_ >= 0) ? 1 : 0;
    if (p2Valid_ && !p2Out_ && rests(slot)) {
      r.pc = 0xea0d;
      return true;
    }
    const int sx = (int16_t)ram16(0x007e);
    const bool dead = (sx >= edgeR - 16 && sx < edgeR) || (sx >= -extL_ - 16 && sx < -extL_);
    r.pc = (uint16_t)(dead ? kEdgeKill : 0xe9a7);
  } else if (pc == kEdgeRight) {
    r.a = (uint16_t)(right - 0xe8);
    r.pc = 0xe9b4;
  } else {
    const uint16_t a = r.a, base = (uint16_t)(left - 8), d = (uint16_t)(a - base);
    r.n = (d & 0x8000) != 0;
    r.z = d == 0;
    r.c = a >= base;
    r.pc = 0xe9c8;
  }
  return true;
}

// The frame's sprites done ($00:8494, before the table's high bits are
// packed): his into free entries (Y $F0), their size and X bit 8 with them.
void SmwEngine::coopPack() {
  pendMask_[0] = pendMask_[1] = 0;
  pendOwn_[0] = pendOwn_[1] = 0;
  packed_ = true;
  uint8_t* w = snes_.wram;
  // (a baby Yoshi drawn from the second set, in place: see babyCapEnd)
  for (int i = 0; i < 64 && babyMask_ && coopOn(); i++)
    if (((babyMask_ >> i) & 1) && w[0x0301 + 4 * i] != 0xf0) {
      pendMask_[1] |= 1ull << i;
      pendOwn_[1] |= 1ull << i;
    }
  babyMask_ = 0;
  if (coop_ && mapShown() && !ram(0x0db2)) mapPictures();
  // (A message box up ($1426): the game goes on drawing its own player and
  // packing the table, the players' turns not run; he had no sprites for it
  // and was gone until it closed (the QA's runs). His last turn's again.
  // Blinking after a hit, one of the turns he shows in: opened on another, he
  // was gone all the same (some boxes' frames don't make the table again: from
  // the one it opens in).)
  const bool blinkOff = p2Fresh_ && !p2OamN_ && p2_[vix(0x1497)] && p2KeepAge_ < 8;
  if (p2Fresh_) {
    if (p2OamN_ || !p2_[vix(0x1497)] || ++p2KeepAge_ > 8) {
      p2KeepAge_ = 0;
      p2KeepN_ = p2OamN_;
      std::memcpy(p2KeepOam_, p2Oam_, sizeof p2Oam_);
      std::memcpy(p2KeepHi_, p2OamHi_, sizeof p2OamHi_);
    }
  }
  if ((!p2Fresh_ || blinkOff) && coopOn() && p2Valid_ && !p2Out_ && !p2OamN_ && ram(0x1426) && ram(kMode) == 0x14) {
    p2OamN_ = p2KeepN_;
    std::memcpy(p2Oam_, p2KeepOam_, sizeof p2Oam_);
    std::memcpy(p2OamHi_, p2KeepHi_, sizeof p2OamHi_);
  }
  p2Fresh_ = false;
  if (!coopOn() || !p2Valid_ || p2Out_ || !p2OamN_) return;
  int k = 0;
  // (a message box's own, the first 8: a switch's pictures ($05:B2EB), and all
  // 8 put away as it closes ($05:B31B): he was gone while it did)
  for (int e = ram(0x1426) ? 8 : 0; e < 128 && k < p2OamN_; e++) {
    if (w[0x0201 + 4 * e] != 0xf0) continue;
    std::memcpy(&w[0x0200 + 4 * e], &p2Oam_[4 * k], 4);
    w[0x0420 + e] = p2OamHi_[k] & 3;
    pendMask_[e >> 6] |= 1ull << (e & 63);
    if (p2OamHi_[k] & 0x80) pendOwn_[e >> 6] |= 1ull << (e & 63);
    k++;
  }
  p2OamN_ = 0;
}

// Each line: his sprites drawn with his tiles and colours (those sent with
// the frame's sprites, see kUpload); colours 1-5 the player's palette's own.
// (a level's 8x8 tile whose every pixel is black, or clear, just now)
bool SmwEngine::darkTile(const Ppu& ppu, uint16_t e) const {
  const uint16_t gfx = (uint16_t)(ppu.bgCharBase(0) + (e & 0x3ff) * 16);
  const uint16_t* pal = &ppu.cgram[((e >> 10) & 7) * 16];
  for (int y = 0; y < 8; y++) {
    const uint16_t a = ppu.vram[(gfx + y) & 0x7fff], b = ppu.vram[(gfx + 8 + y) & 0x7fff];
    for (int x = 0; x < 8; x++) {
      const int c = (a >> x & 1) | (a >> (x + 8) & 1) << 1 | (b >> x & 1) << 2 | (b >> (x + 8) & 1) << 3;
      if (c && pal[c]) return false;
    }
  }
  return true;
}

void SmwEngine::coopLine(Ppu& ppu, int row) {
  // A goal's walk-off, the level faded to black round the brothers: the one
  // behind walked past the goal's front pole with it black already, in front
  // of him: gone for a second in the middle of the dark (a player alone is
  // past it before). The level's tiles that are all black then (not a coin's:
  // it keeps its colours) not drawn: the same picture, but for him.
  if (row == 0) {
    goalDark_ = level_ && coopOn() && ram(0x1493) && ram(0x1495) == 0x40 && !ram(0x1b99) && !ram(0x13c6) &&
                !ram(0x13d2) && !(ram(0x005b) & 1) && !ram16(0x0701);
  }
  if (goalDark_) ppu.wideFetchAll[0] = true;
  // The status bar's names (layer 3, map $5000): co-op shows both, MARIO on
  // the empty row above the name (row 1, columns 2-6: tiles $30-$34) and
  // LUIGI in the name's place (row 2: $40-$44, as the two-player game shows
  // him; the game writes that row from its buffer at $0EF9, see kAfter).
  if (row == 0) {
    uint16_t* v = &ppu.vram[0x5000 + 32 + 2];
    const bool show = coop_ && !ram(0x0db2) && screen_ == kScene;
    if (show) {
      for (int i = 0; i < 5; i++) v[i] = (uint16_t)((goalBy_ == 0 ? 0x2840 : 0x2830) + i);
      hudNames_ = true;
    } else if (hudNames_) {
      for (int i = 0; i < 5; i++)
        if (v[i] == 0x2830 + i || v[i] == 0x2840 + i) v[i] = 0x38fc;
      hudNames_ = false;
    }
  }
  // The start's "&" (see startNames): while it shows (game mode $11, and $12
  // till that turns the screen off: up to a frame), its sprites found in the
  // PPU's table, their tiles the glyph's in the second set, their colours
  // their palette's. Nothing else uses the set then.
  if (row == 0) {
    ampMask_[0] = ampMask_[1] = 0;
    if (coop_ && (ram(kMode) == 0x11 || ram(kMode) == 0x12) && !ram(0x0db2) && !altOn_) {
      for (int i = kStartFirst; i < 128; i++) {
        const uint8_t* o = &ppu.oam[4 * i];
        if (o[2] >= kAmpTile && o[2] < kAmpTile + 4 && o[3] == kAmpAttr && (o[1] == 0x68 || o[1] == 0x70))
          ampMask_[i >> 6] |= 1ull << (i & 63);
      }
      if (ampMask_[0] | ampMask_[1]) {
        std::memcpy(ppu.objAltTiles, &ppu.vram[0x6000], sizeof ppu.objAltTiles);
        for (int k = 0; k < 4; k++) std::memcpy(&ppu.objAltTiles[(kAmpTile + k) * 16], kAmpGlyph[k], sizeof kAmpGlyph[k]);
        ppu.objAltTileBase = 0x6000;
        ppu.objAltTileWords = 0x800;
      }
    }
  }
  ppu.objAltMask[0] |= ampMask_[0];
  ppu.objAltMask[1] |= ampMask_[1];
  ppu.objAltOwnMask[0] |= ampMask_[0];
  ppu.objAltOwnMask[1] |= ampMask_[1];
  if (!altOn_) return;
  if (row == 0) {
    // (VRAM's tiles, the player's and the Yoshi's his own: a Yoshi's tongue,
    // or any other tile drawn with him, as VRAM has it)
    std::memcpy(ppu.objAltTiles, &ppu.vram[0x6000], sizeof ppu.objAltTiles);
    for (const auto& run : kTileRuns)
      std::memcpy(&ppu.objAltTiles[run[0]], &altTiles_[run[0]], (run[1] - run[0]) * sizeof altTiles_[0]);
    ppu.objAltTileBase = 0x6000;
    ppu.objAltTileWords = 0x800;
    ppu.objAltColors[0] = 0;
    for (int i = 1; i < 6; i++) ppu.objAltColors[i] = ppu.cgram[128 + i];
    for (int i = 6; i < 16; i++) ppu.objAltColors[i] = altPal_[i];
  }
  ppu.objAltMask[0] |= altMask_[0];
  ppu.objAltMask[1] |= altMask_[1];
  ppu.objAltOwnMask[0] |= altOwn_[0];
  ppu.objAltOwnMask[1] |= altOwn_[1];
  if (map_) ppu.objAltInPlace = true;  // (the map's picture: in front of the border's box, see mapPictures)
}

// Any screen but a level being played (a pipe, a door, a death, the map):
// the next area starts with him beside the game's player again.
void SmwEngine::coopFrame() {
  if (!coop_ || ram(kMode) == 0x14) return;
  // (the level fading in, $13: the status bar's second name LUIGI already,
  // as kAfter writes it once it's played)
  if (ram(kMode) == 0x13 && !ram(0x0db2))
    for (int i = 0; i < 5; i++) snes_.wram[0x0ef9 + i] = (uint8_t)(0x40 + i);
  if ((turn_ || sprSwap_ >= 0 || camSwapped_) && snes_.frameCount() - turnFrame_ < 2) return;  // (mid-turn: see cutShort)
  cutShort();
  if (!ram(0x0db2)) snes_.wram[0x0db3] = 0;
  carry_ = -1;  // (the area left: each on his own feet in the next)
  berryAt_ = berryKind_ = 0;
  dblSlot_ = -1;  // (and no item's second brought into it)
  dblDue_ = false;
  bubble_ = false;
  bubbleWant_ = -1;
  pinned_[0] = pinned_[1] = 0;
  climbPin_[0] = climbPin_[1] = 0;
  bubPend_.on = bubShow_.on = false;
  bumpWait_ = 0;
  squash_[0] = squash_[1] = 0;
  pickMask_ = false;
  p2Valid_ = false;
  p2OamN_ = 0;
  std::memset(p2Fire_, 0, sizeof p2Fire_);  // (his fireballs gone with the area's, as the game clears its own)
  p2FireN_ = 0;
  // (A death's tune still playing as the area's left by a pipe or a door,
  // mode $0F: the chip back now. The next area, its music the same, sends
  // none ($05:855C), and the tune's end left it silent from there on.)
  if (musicBack_ > 0 && ram(kMode) == 0x0f) musicPutBack();
  musicDrop();
  // (The map, Luigi having taken over the game's slot: Mario back in it, each
  // with his own form; the map's player is Mario.)
  const uint8_t mode = ram(kMode);
  if (mode < 0x0b) p2Carry_ = false;  // (the title, a game loaded: no Yoshi, as the game's $0DC1)
  if (roles_ && mode >= 0x0c && mode <= 0x0e) {
    uint8_t* w = snes_.wram;
    const uint8_t f = ram(0x0019);
    w[0x0019] = p2Form_;
    p2Form_ = f;
    // (and their Yoshis: the map's is the player's store's, $0DBA, see $04:91C9)
    const bool c = ram(0x0dc1) != 0;
    const uint8_t col = ram(0x13c7);
    w[0x0dc1] = p2Carry_ ? 1 : 0;
    w[0x13c7] = p2Color_;
    w[0x0dba] = w[0x187a] = p2Carry_ ? std::max<uint8_t>(p2Color_, 1) : 0;
    p2Carry_ = c;
    p2Color_ = col;
    roles_ = false;
  }
}

bool SmwEngine::rests(int slot) const {
  const int ctl = slot == 0 ? (roles_ ? 1 : 0) : (roles_ ? 0 : 1);
  return idle_[ctl] >= 180 && idle_[1 - ctl] < 180;
}

// A brother past the view's sides: held at its edge (the camera can't show
// both further apart). One resting there is brought to the other once that
// one stands on the ground (not on a vine: he'd fall from it); so is one
// resting the camera left under or over the view (the other up a vine, see
// coopCam: the camera's with the one playing alone).
void SmwEngine::keepInView(int slot) {
  holdClimb(slot);
  if (vertical_) return;
  uint8_t* w = snes_.wram;
  uint8_t* v[3] = {};
  for (int k = 0; k < 3; k++) {
    const uint16_t a = k == 0 ? 0x0094 : k == 1 ? 0x0095 : 0x007B;
    v[k] = slot == 0 ? &w[a] : &p2_[vix(a)];
  }
  const int cam = ram16(kCamX);
  int x = *v[0] | *v[1] << 8;
  const int lo = cam - extL_, hi = cam + 256 + extR_ - 16;
  const bool outX = (int16_t)(x - lo) < 0 || (int16_t)(x - hi) > 0;
  const int sy = (int16_t)(bv(slot, 0x0096) | bv(slot, 0x0097) << 8) - (int16_t)ram16(0x001c);
  const bool out = outX || (rests(slot) && (sy >= 224 || sy <= -48));
  if (!out) {
    pinned_[slot] = 0;
    return;
  }
  // (Bubbles: one resting left behind, or held at the edge a while, dragged
  // along: in a bubble instead, see bubbleFrame; held at the edge till then.)
  if (bubble && canBubble(slot) && (rests(slot) || ++pinned_[slot] >= kBubblePinned)) {
    bubbleWant_ = slot;
  } else if (rests(slot)) {
    const bool otherDown = !bv(1 - slot, 0x0072) && !bv(1 - slot, 0x0071) && !bv(1 - slot, 0x0074);
    if (otherDown) {
      for (uint16_t a : {0x0094u, 0x0095u, 0x0096u, 0x0097u}) {
        const uint8_t val = slot == 0 ? p2_[vix(a)] : w[a];
        (slot == 0 ? w[a] : p2_[vix(a)]) = val;
      }
      // (their feet at one height: one riding a Yoshi sits 16 px higher. Put
      // at his brother's Y riding one, its feet were in the ground: through
      // a cloud's blocks, out under them, and brought again.)
      const int y = (int16_t)(bv(slot, 0x0096) | bv(slot, 0x0097) << 8) + (bv(1 - slot, 0x187A) ? 16 : 0) -
                    (bv(slot, 0x187A) ? 16 : 0);
      bv(slot, 0x0096) = (uint8_t)y;
      bv(slot, 0x0097) = (uint8_t)(y >> 8);
      bv(slot, 0x007D) = 0;
      *v[2] = 0;
      return;
    }
  }
  if (!outX) return;
  if ((int16_t)(x - lo) < 0) {
    x = lo;
    if ((int8_t)*v[2] < 0) *v[2] = 0;
  } else {
    x = hi;
    if ((int8_t)*v[2] > 0) *v[2] = 0;
  }
  *v[0] = (uint8_t)x;
  *v[1] = (uint8_t)(x >> 8);
}

// A brother climbing (a vine, a net) out of the view's top: the camera goes
// up with the two (see coopCam) only as far as the lower one stays in the
// view, 176 px under its top; held there, the one climbing is held at the
// view's top, as at its sides. (Not with one of them resting: the camera's
// the other's alone.) Bubbles: held a while, the other's put in a bubble,
// after him.
void SmwEngine::holdClimb(int slot) {
  const int o = 1 - slot;
  const bool scrolls = (ram(0x005b) & 1) || ram(0x1412);
  if (!scrolls || !inPlay(0) || !inPlay(1) || bubble_ || rests(0) || rests(1) || !bv(slot, 0x0074)) {
    climbPin_[slot] = 0;
    return;
  }
  const int y = (int16_t)(bv(slot, 0x0096) | bv(slot, 0x0097) << 8), oy = (int16_t)(bv(o, 0x0096) | bv(o, 0x0097) << 8);
  const int camY = (int16_t)ram16(0x001c);
  if (y >= camY || camY > oy - 176) {  // (in the view; or the camera still free to go up)
    climbPin_[slot] = 0;
    return;
  }
  bv(slot, 0x0096) = (uint8_t)camY;
  bv(slot, 0x0097) = (uint8_t)(camY >> 8);
  climbHeld_++;
  if (bubble && canBubble(o) && ++climbPin_[slot] >= kBubblePinned) bubbleWant_ = o;
}

// The scroll up's own conditions ($00:F82C-F85C: the player wall-running,
// $1410 a winged Yoshi's, taking off, climbing, a P-balloon, $18C2, $1406;
// riding a winged Yoshi; swimming), a brother's.
bool SmwEngine::scrollsUp(int s) const {
  return bv(s, 0x13E3) >= 6 || (bv(s, 0x1410) >> 1) || bv(s, 0x149F) || bv(s, 0x0074) || bv(s, 0x13F3) ||
         bv(s, 0x18C2) || bv(s, 0x1406) || (bv(s, 0x187A) && bv(s, 0x141E) >= 2) || (bv(s, 0x0075) && bv(s, 0x0072));
}

// The camera ($00:F6DB keeps the player's screen X within 12 px of
// $142A): aimed at the point between them (one resting: the other), the
// player's X and $142A swapped for it during the call; then held so that
// both stay in the view.
void SmwEngine::coopCam(bool before) {
  uint8_t* w = snes_.wram;
  const bool vlevel = ram(0x005b) & 1;
  if (before) {
    camSwapped_ = false;
    // (where it was: see camFollow; only a frame after one it ran in, the
    // same area's: a new one's camera is set afresh)
    const uint32_t f = snes_.frameCount();
    camStep_ = coopOn() && p2Valid_ && !vlevel && ram(kMode) == 0x14 && f - camFrame_ <= 2;
    camFrame_ = f;
    camPrev_ = ram16(kCamX);
    if (!coopOn() || !p2Valid_ || p2Out_ || p2_[vix(0x0071)] == 9 || ram(0x0071) == 9) return;
    const int x1 = ram16(0x0094), x2 = p2_[vix(0x0094)] | p2_[vix(0x0095)] << 8;
    const int y1 = ram16(0x0096), y2 = p2_[vix(0x0096)] | p2_[vix(0x0097)] << 8;
    const bool r1 = rests(0), r2 = rests(1);
    if (r2 || bubble_) return;  // (the game's player alone: as it is; the other resting, or in a bubble)
    camRest_ = r1;
    const int ax = r1 ? x2 : (x1 + x2) / 2, ay = r1 ? y2 : ((int16_t)y1 + (int16_t)y2) / 2;
    std::memcpy(camHold_, &w[0x0094], 4);
    std::memcpy(camHold_ + 4, &w[0x142a], 2);
    // (the look-ahead pan off, $00:F8AB: it goes by the game's player's
    // facing and $142A, not the point between them; it sped the scroll up a
    // frame and stopped it the next, 3 0 3 / 0 4, a stutter)
    camHold_[6] = w[0x13fd];
    w[0x13fd] = 1;
    // (the scroll up, $00:F82C: begun by the player climbing, flying, ...,
    // $13F1 then keeping it on till the camera's back down: the game's
    // player's. The other brother's too: he climbed out of the view's top,
    // the camera left at the level's bottom.)
    camHold_[7] = w[0x0074];
    if (scrollsUp(1)) w[0x0074] |= 0x1f;
    w[0x0094] = (uint8_t)ax;
    w[0x0095] = (uint8_t)(ax >> 8);
    w[0x0096] = (uint8_t)ay;
    w[0x0097] = (uint8_t)(ay >> 8);
    w[0x142a] = 0x78;
    w[0x142b] = 0;
    camSwapped_ = true;
    return;
  }
  if (!camSwapped_) {
    camFollow();
    return;
  }
  camSwapped_ = false;
  std::memcpy(&w[0x0094], camHold_, 4);
  std::memcpy(&w[0x142a], camHold_ + 4, 2);
  w[0x13fd] = camHold_[6];
  w[0x0074] = camHold_[7];
  // Both in the view as far as the level has room: across (a horizontal
  // level's; a vertical one is 512 px wide); down, where the level scrolls
  // that way ($1412, or a vertical level), the lower brother kept above the
  // view's bottom (a higher one going off its top is harmless; one climbing
  // is held there, see holdClimb).
  const int x2 = p2_[vix(0x0094)] | p2_[vix(0x0095)] << 8;
  const int x1 = camRest_ ? x2 : ram16(0x0094);  // (resting: left behind, brought along, see keepInView)
  int cam = ram16(kCamX);
  if (vlevel) {
    cam = std::clamp(cam, 0, 256);
  } else {
    const int left = std::min(x1, x2), right = std::max(x1, x2);
    const int maxCam = std::max(0, ram(kScreens) * 256 - 256);
    cam = std::min(cam, left + extL_ - 8);
    cam = std::max(cam, right + 24 - 256 - extR_);
    cam = std::clamp(cam, 0, maxCam);
  }
  w[kCamX] = (uint8_t)cam;
  w[kCamX + 1] = (uint8_t)(cam >> 8);
  camFollow();
  if (vlevel || ram(0x1412)) {
    const int y2 = (int16_t)(p2_[vix(0x0096)] | p2_[vix(0x0097)] << 8);
    const int low = camRest_ ? y2 : std::max((int)(int16_t)ram16(0x0096), y2);
    const int maxY = vlevel ? std::max(0, (ram(0x005f) - 1) * 256) : 0xc0;
    int camY = (int16_t)ram16(0x001c);
    if (camY < low - 176) camY = std::min(low - 176, maxY);
    w[0x1c] = (uint8_t)camY;
    w[0x1d] = (uint8_t)(camY >> 8);
  }
}

// Layer 1's new column ($05:877E, each frame: the one past the camera's left
// or right side, by $55: 0 or 2) and the sprites' loader ($02:A7F6) go by
// $55, which $00:F728 sets by the player's side of the camera's middle. In
// co-op the camera's moved by both (aimed between them, then held to keep
// both in): $55 said left while the camera went right, and the column coming
// into view was never drawn (gaps ahead), nor its sprites loaded. Set by
// where the camera went instead; and by no more than 15 px a frame (the game
// snaps it to one brother when the other dies or rests): a column a frame,
// none skipped. (Each frame the camera ran, the same area's: see coopCam.)
void SmwEngine::camFollow() {
  if (!camStep_) return;
  camStep_ = false;
  uint8_t* w = snes_.wram;
  int cam = ram16(kCamX);
  const int d = (int16_t)(cam - camPrev_);
  if (d > kCamStep) cam = camPrev_ + kCamStep;
  else if (d < -kCamStep) cam = camPrev_ - kCamStep;
  w[kCamX] = (uint8_t)cam;
  w[kCamX + 1] = (uint8_t)(cam >> 8);
  if (cam != camPrev_) w[0x0055] = w[0x0056] = cam > camPrev_ ? 2 : 0;
}

namespace {
// (15: an MSU-1 pack's chip, and as it was before a death's tune)
// (2: his form; 3: the spawn retries; 4: the spare slot's sprites (20
// entries); 5: ... their count's; 6: the spare slots given out; 7: his
// Yoshi, 24 entries of his, colours of their own; 8: his fireballs, smoke's X;
// 9: Brothers Collide's carrying; 10: a bubble; 11: each Yoshi's berry;
// 16: the sprites up early, see earlyLoad; 17: his place on Iggy's platform)
constexpr uint8_t kSaveVersion = 17;
// An MSU-1 pack's patch (Conn's and NTI's, the one Super Mario World's packs
// come with) keeps the song it has playing in RAM the game leaves free: the
// track's song ($1E00), its repeat setting ($1DEF: 1 once, 3 over; with 1 the
// next level's loading waits for the track's end), its fade ($140A), the
// map's ($140B, $140C), a level's own track ($58), the chip busy ($87). Put
// back with the chip after a death's tune (see deathTune).
constexpr uint16_t kMsuRam[7] = {0x1e00, 0x1def, 0x140a, 0x140b, 0x140c, 0x0058, 0x0087};
}  // namespace

void SmwEngine::coopSave(std::vector<uint8_t>& out) const {
  ExtWriter w{out};
  w.v(kSaveVersion);
  const uint8_t variant = (uint8_t)romVariant();  // (first: see stateVariant)
  w.v(variant);
  const uint8_t flags = (uint8_t)((coop_ ? 1 : 0) | p2Valid_ << 1 | p2Out_ << 2 | roles_ << 3 | altOn_ << 4);
  w.v(flags);
  w.v(p2Wait_);
  w.v(idle_);
  const uint16_t n = (uint16_t)kVarCount;
  w.v(n);
  for (int i = 0; i < kVarCount; i++) w.v(p2_[i]);
  w.v(p2OamN_);
  w.v(p2Oam_);
  w.v(p2OamHi_);
  w.v(pendMask_);
  w.v(altMask_);
  w.v(pendPal_);
  w.v(altPal_);
  for (const auto& run : kTileRuns)
    for (int i = run[0]; i < run[1]; i++) {
      w.v(pendTiles_[i]);
      w.v(altTiles_[i]);
    }
  w.v(p2Form_);
  const uint8_t rn = (uint8_t)retryN_;
  w.v(rn);
  for (int i = 0; i < retryN_; i++) {
    w.v(retry_[i].idx);
    w.v(retry_[i].col);
    w.v(retry_[i].list);
  }
  w.v(xtraN_);
  for (int i = 0; i < xtraN_ * 4; i++) w.v(xtraOam_[i]);
  for (int i = 0; i < xtraN_; i++) w.v(xtraHi_[i]);
  w.v(xtraStart_);
  w.v(xtraSize_);
  if (xtraStart_ >= 0) {
    for (int i = 0; i < xtraSize_; i++) w.v(xtraSave_[i]);
    for (int i = 0; i < xtraSize_ / 4; i++) w.v(xtraSaveHi_[i]);
  }
  w.v(spareOwned_);
  const uint8_t carry = p2Carry_ ? 1 : 0;
  w.v(carry);
  w.v(p2Color_);
  w.v(pendOwn_);
  w.v(altOwn_);
  w.v(p2Fire_);
  w.v(smokeKnown_);
  w.v(smokeX_);
  w.v(minorKnown_);
  w.v(minorX_);
  w.v(carry_);
  w.v(bumpWait_);
  w.v(squash_);
  const uint8_t bub = bubble_ ? 1 : 0;  // (10)
  w.v(bub);
  w.v(bubX_);
  w.v(bubY_);
  w.v(bubT_);
  w.v(berryAt_);  // (11)
  w.v(berryKind_);
  w.v(berryPos_);
  w.v(berryType_);
  // (12: a death's tune playing, the chip to put back after it)
  const int32_t back = musicBack_ > 0 && !apuSnap_.empty() ? musicBack_ : 0;
  w.v(back);
  const uint32_t snap = back ? (uint32_t)apuSnap_.size() : 0;
  w.v(snap);
  out.insert(out.end(), apuSnap_.begin(), apuSnap_.begin() + snap);
  w.v(cloud_);  // (13)
  const uint8_t bubNear = bubNear_ ? 1 : 0;  // (14)
  w.v(bubNear);
  const int32_t bubGround = bubGroundY_;
  w.v(bubGround);
  // (15: the pack's chip - its track and place - and, in a death's tune, what to put back)
  const std::vector<uint8_t> chip = snes_.msu ? snes_.msu->saveState() : std::vector<uint8_t>();
  const uint8_t chipN = (uint8_t)std::min<size_t>(chip.size(), 255);
  w.v(chipN);
  out.insert(out.end(), chip.begin(), chip.begin() + chipN);
  const uint8_t snapN = (uint8_t)(back ? std::min<size_t>(msuSnap_.size(), 255) : 0);
  w.v(snapN);
  out.insert(out.end(), msuSnap_.begin(), msuSnap_.begin() + snapN);
  w.v(msuRam_);
  w.v(camSpeed_);  // (16)
  for (const EarlySprite& e : early_) {
    w.v(e.side);
    w.v(e.idx);
    w.v(e.dir);
    w.v(e.air);
    w.v(e.due);
    w.v(e.col);
    w.v(e.x0);
  }
  w.v(p2Plat_);  // (17)
}

bool SmwEngine::coopLoad(const uint8_t* p, size_t size) {
  boxOpen_ = false;  // (a box open in the state: its layer 3 left as the game leaves it)
  boxAfter_ = 0;
  ExtReader r{p, p + size};
  uint8_t ver = 0, flags = 0;
  r.v(ver);
  if (!r.ok || ver < 1) return false;
  if (ver >= 4) {
    uint8_t variant = 0;
    r.v(variant);
  }
  r.v(flags);
  int wait = 0, idle[2] = {};
  r.v(wait);
  r.v(idle);
  uint16_t n = 0;
  r.v(n);
  uint8_t vars[kMaxVars] = {};
  for (int i = 0; i < n; i++) {
    uint8_t b = 0;
    r.v(b);
    if (i < kMaxVars) vars[i] = b;
  }
  int oamN = 0;
  r.v(oamN);
  uint8_t oam[sizeof p2Oam_] = {}, oamHi[sizeof p2OamHi_] = {};
  const int oamMax = ver >= 7 ? kMaxP2Oam : kMaxP2OamV6;  // (12 entries before)
  for (int i = 0; i < oamMax * 4; i++) r.v(oam[i]);
  for (int i = 0; i < oamMax; i++) r.v(oamHi[i]);
  if (ver < 7) oamN = std::min(oamN, kMaxP2OamV6);
  uint64_t pend[2], alt[2];
  uint16_t pendPal[16], altPal[16];
  r.v(pend);
  r.v(alt);
  r.v(pendPal);
  r.v(altPal);
  for (const auto& run : kTileRuns)
    for (int i = run[0]; i < run[1]; i++) {
      r.v(pendTiles_[i]);
      r.v(altTiles_[i]);
    }
  uint8_t form = 0;
  if (ver >= 2) r.v(form);
  uint8_t rn = 0;
  SpawnRetry retry[kRetryMax] = {};
  if (ver >= 3) {
    r.v(rn);
    for (int i = 0; i < rn && i < kRetryMax; i++) {
      r.v(retry[i].idx);
      r.v(retry[i].col);
      r.v(retry[i].list);
    }
  }
  int xn = 0, xst = -1, xsize = 0;
  uint8_t xoam[sizeof xtraOam_] = {}, xhi[sizeof xtraHi_] = {}, xsave[sizeof xtraSave_] = {}, xsaveHi[sizeof xtraSaveHi_] = {};
  if (ver >= 5) {
    r.v(xn);
    if (xn < 0 || xn > kXtraOam) return false;
    for (int i = 0; i < xn * 4; i++) r.v(xoam[i]);
    for (int i = 0; i < xn; i++) r.v(xhi[i]);
    r.v(xst);
    r.v(xsize);
    if (xsize < 0 || xsize > kXtraRegion * 4) return false;
    if (xst >= 0) {
      for (int i = 0; i < xsize; i++) r.v(xsave[i]);
      for (int i = 0; i < xsize / 4; i++) r.v(xsaveHi[i]);
    }
  } else if (ver == 4) {  // (20 entries each, all kept)
    r.v(xn);
    for (int i = 0; i < 80; i++) r.v(xoam[i]);
    for (int i = 0; i < 20; i++) r.v(xhi[i]);
    r.v(xst);
    r.v(xsize);
    for (int i = 0; i < 80; i++) r.v(xsave[i]);
    for (int i = 0; i < 20; i++) r.v(xsaveHi[i]);
  }
  uint16_t owned = 0;
  if (ver >= 6) r.v(owned);
  else owned = legacySpares();  // (then: the one spare slot holding its kind)
  uint8_t carry = 0, color = 0;
  uint64_t pendOwn[2] = {}, altOwn[2] = {};
  if (ver >= 7) {
    r.v(carry);
    r.v(color);
    r.v(pendOwn);
    r.v(altOwn);
  }
  uint8_t fire[12][2] = {}, smokeKnown = 0;
  int smokeX[4] = {}, minorX[12] = {};
  uint16_t minorKnown = 0;
  if (ver >= 8) {
    r.v(fire);
    r.v(smokeKnown);
    r.v(smokeX);
    r.v(minorKnown);
    r.v(minorX);
  }
  int carry2 = -1, bumpWait = 0, squash[2] = {};
  if (ver >= 9) {
    r.v(carry2);
    r.v(bumpWait);
    r.v(squash);
  }
  uint8_t bub = 0;
  int bubX = 0, bubY = 0, bubT = 0;
  if (ver >= 10) {
    r.v(bub);
    r.v(bubX);
    r.v(bubY);
    r.v(bubT);
  }
  uint16_t berryAt = 0, berryKind = 0;
  uint8_t berryPos[12][4] = {}, berryType[12] = {};
  if (ver >= 11) {
    r.v(berryAt);
    r.v(berryKind);
    r.v(berryPos);
    r.v(berryType);
  }
  int32_t back = 0;
  uint32_t snap = 0;
  const uint8_t* snapAt = nullptr;
  if (ver >= 12) {
    r.v(back);
    r.v(snap);
    if (!r.ok || snap > (size_t)(r.end - r.p)) return false;
    snapAt = r.p;
    r.p += snap;
  }
  int8_t cloud[12];
  std::memset(cloud, 0xff, sizeof cloud);
  if (ver >= 13) r.v(cloud);
  uint8_t bubNear = 1;
  int32_t bubGround = 0;
  if (ver >= 14) {
    r.v(bubNear);
    r.v(bubGround);
  }
  const uint8_t *chipAt = nullptr, *msuSnapAt = nullptr;
  uint8_t chipN = 0, msuSnapN = 0, msuRam[7] = {};
  if (ver >= 15) {
    r.v(chipN);
    if (!r.ok || chipN > (size_t)(r.end - r.p)) return false;
    chipAt = r.p;
    r.p += chipN;
    r.v(msuSnapN);
    if (!r.ok || msuSnapN > (size_t)(r.end - r.p)) return false;
    msuSnapAt = r.p;
    r.p += msuSnapN;
    r.v(msuRam);
  }
  EarlySprite early[12] = {};
  int16_t camSpeed = 0;
  if (ver >= 16) {
    r.v(camSpeed);
    for (EarlySprite& e : early) {
      r.v(e.side);
      r.v(e.idx);
      r.v(e.dir);
      r.v(e.air);
      r.v(e.due);
      r.v(e.col);
      r.v(e.x0);
    }
  }
  uint8_t plat[4];  // (before: the one)
  std::memcpy(plat, &snes_.wram[0x1436], 4);
  if (ver >= 17) r.v(plat);
  if (!r.ok || n > kVarCount || rn > kRetryMax || xn < 0 || xn > kXtraOam || xsize < 0 || xsize > kXtraRegion * 4 ||
      xst < -1 || xst + xsize > 0x100)
    return false;
  spareOwned_ = owned;
  std::copy(early, early + 12, early_);
  std::fill(railN_, railN_ + 12, 0);  // (a rail's way back not kept: where it is, its start now)
  camSpeed_ = camSpeed;
  camHistN_ = 0;
  p2Carry_ = carry != 0;
  p2Color_ = color;
  retryN_ = rn;
  xtraN_ = xn;
  xtraStart_ = xst;
  xtraSize_ = xsize;
  std::memcpy(xtraOam_, xoam, sizeof xoam);
  std::memcpy(xtraHi_, xhi, sizeof xhi);
  std::memcpy(xtraSave_, xsave, sizeof xsave);
  std::memcpy(xtraSaveHi_, xsaveHi, sizeof xsaveHi);
  std::copy(retry, retry + kRetryMax, retry_);
  smokeKnown_ = smokeKnown;
  std::memcpy(smokeX_, smokeX, sizeof smokeX);
  minorKnown_ = minorKnown;
  std::memcpy(minorX_, minorX, sizeof minorX);
  coopReset();
  // (the sound chip is the loaded one now: none kept from before it)
  musicDrop();
  lastApu_.clear();
  // (the pack's track and place; a state from before it: none playing)
  if (snes_.msu) snes_.msu->loadState(chipN ? chipAt : nullptr, chipN);
  if (!(flags & 1)) return true;  // (saved with one player)
  if (back > 0 && snap > 0) {
    musicBack_ = std::min<int32_t>(back, 1000);
    apuSnap_.assign(snapAt, snapAt + snap);
    if (msuSnapN) msuSnap_.assign(msuSnapAt, msuSnapAt + msuSnapN);
    std::memcpy(msuRam_, msuRam, sizeof msuRam_);
  }
  for (int i = 0; i < 12; i++) cloud_[i] = (int8_t)(cloud[i] == 0 || cloud[i] == 1 ? cloud[i] : -1);
  std::memcpy(p2Fire_, fire, sizeof fire);
  p2Valid_ = flags & 2;
  p2Out_ = flags & 4;
  roles_ = flags & 8;
  altOn_ = (flags & 16) && coop_;
  p2Wait_ = wait;
  p2Form_ = form;
  idle_[0] = idle[0];
  idle_[1] = idle[1];
  std::memcpy(p2_, vars, kMaxVars);
  std::memcpy(p2Plat_, plat, sizeof plat);
  if (n < kVarCount) p2Valid_ = false;  // (an older list: beside the game's player again)
  p2OamN_ = std::clamp(oamN, 0, kMaxP2Oam);
  std::memcpy(p2Oam_, oam, sizeof oam);
  std::memcpy(p2OamHi_, oamHi, sizeof oamHi);
  std::memcpy(pendMask_, pend, sizeof pend);
  std::memcpy(altMask_, alt, sizeof alt);
  std::memcpy(pendOwn_, pendOwn, sizeof pendOwn);
  std::memcpy(altOwn_, altOwn, sizeof altOwn);
  std::memcpy(pendPal_, pendPal, sizeof pendPal);
  std::memcpy(altPal_, altPal, sizeof altPal);
  carry_ = p2Valid_ && carry2 >= 0 && carry2 <= 1 ? carry2 : -1;
  bumpWait_ = std::clamp(bumpWait, 0, 255);
  squash_[0] = std::clamp(squash[0], 0, 255);
  squash_[1] = std::clamp(squash[1], 0, 255);
  bubble_ = p2Valid_ && !p2Out_ && bub;
  bubX_ = bubX;
  bubY_ = bubY;
  bubT_ = std::max(bubT, 0);
  bubNear_ = bubNear != 0;
  if (ver >= 14) bubGroundY_ = std::clamp<int32_t>(bubGround, -0x8000, 0x7fff);
  berryAt_ = (uint16_t)(berryAt & 0x0fff);
  berryKind_ = (uint16_t)(berryKind & 0x0fff);
  std::memcpy(berryPos_, berryPos, sizeof berryPos);
  std::memcpy(berryType_, berryType, sizeof berryType);
  return true;
}

void SmwEngine::coopPoke(uint16_t adr, uint8_t v) {
  const int i = vix(adr);
  if (i < kVarCount) p2_[i] = v;
}

int SmwEngine::coopPeek(uint16_t adr) const {
  const int i = vix(adr);
  return i < kVarCount ? p2_[i] : -1;
}

// (The death's tune, $1DFB = 9, as the game sends it at the next vblank;
// the chip as it was before (lastApu_, see musicTick) put back after it.
// Another death in the tune: the chip as it was before the first.)
// (With an MSU-1 pack the level's music is the pack's track: the chip, and
// the patch's notes on it, as they are now, the tune not yet begun.)
void SmwEngine::deathTune() {
  if (musicBack_ <= 0 || apuSnap_.empty()) {
    apuSnap_ = lastApu_.empty() ? snes_.apu.saveState() : lastApu_;
    msuSnap_.clear();
    if (snes_.msu) {
      msuSnap_ = snes_.msu->saveState();
      for (int i = 0; i < 7; i++) msuRam_[i] = ram(kMsuRam[i]);
    }
  }
  musicBack_ = 200;
  msuWait_ = 0;
}

// The chip back as it was before the tune (its clock kept, going on from now
// rather than catching up), so the level's music goes on from where it
// stopped. Not with the game frozen for its own player's death, or the
// level's end begun. Nothing due after it either way.
bool SmwEngine::musicPutBack() {
  bool done = false;
  if (!apuSnap_.empty() && ram(0x0071) != 9 && !ram(0x1493) && ram(0x1dfb) == 0) {
    const uint64_t now = snes_.apu.cycles();
    if (snes_.apu.loadState(apuSnap_.data(), apuSnap_.size())) {
      snes_.apu.setCycles(now);
      musicBacks_++;
      done = true;
    }
    // (the pack's track on from where it stopped, its patch's notes with it)
    if (done && snes_.msu && !msuSnap_.empty()) {
      snes_.msu->loadState(msuSnap_.data(), msuSnap_.size());
      for (int i = 0; i < 7; i++) snes_.wram[kMsuRam[i]] = msuRam_[i];
    }
  }
  musicDrop();
  return done;
}

void SmwEngine::musicDrop() {
  musicBack_ = 0;
  apuSnap_.clear();
  msuSnap_.clear();
}

// Each frame (before the second brother's turn): the chip kept while no
// music is on its way to it; a death's tune over, the chip back. Other music
// the game has sent since (a star, a P-switch, begun or run out) stays: see
// kMusicSend.
void SmwEngine::musicTick() {
  if (musicBack_ > 0) {
    if (snes_.msu && !msuSnap_.empty()) {
      // (a pack's tune: not put back in a pause, its music faded out for it;
      // and heard out, a while longer than the game's own if it is)
      if (ram(0x13d4)) return;
      if (musicBack_ == 1 && snes_.msu->playing() && msuWait_ < 240) {
        msuWait_++;
        return;
      }
    }
    if (--musicBack_ == 0) musicPutBack();
    return;
  }
  if (ram(0x1dfb) == 0 && ram(0x1dfa) == 0 && ram(0x1df9) == 0 && ram(0x1dfc) == 0) lastApu_ = snes_.apu.saveState();
}

// ---- The player select (game mode $0A, after the file select): 1 PLAYER
// GAME, 2 PLAYER GAME and, added, CO-OP GAME (a one-player game with the
// second brother in it; the app keeps the choice). The menu is the game's
// own ($00:9ACB, menu 4): its options' count ($00:9E6A,Y) made 3, the cursor
// a row further down; the pick ($00:9E0D, STX $0DB2: the number of players
// less one) taken as one player. Its text, on layer 3's row 20 under the
// others, from the menu's own letters ($16D-$176, colours 4) and C, O and
// "-" drawn into three of the layer's tiles the title doesn't show
// ($177-$179: put back when it goes).
namespace {
constexpr uint32_t kMenuCount = 0x009e9d;   // LDA $9E6A,Y (A 16-bit): the options
constexpr uint32_t kMenuPick = 0x009e0d;    // STX $0DB2: picked
constexpr uint32_t kStartLives = 0x009e2c;  // STA $0DBE (A: 4, the lives less one)
constexpr uint16_t kTitleChr = 0x4000, kTitleMap = 0x5000, kRow = 20, kCol = 10;
constexpr uint16_t kBorrow = 0x177;
const char* const kGlyphs[3][8] = {
    {".333333.", "33222233", "32233223", "32233333", "3223....", "32233333", "33222233", ".333333."},  // C
    {".333333.", "33222233", "32233223", "32233223", "32233223", "32233223", "33222233", ".333333."},  // O
    {"........", "........", "........", ".333333.", ".322223.", ".333333.", "........", "........"},  // -
};
// C O - O P _ G A M E
const uint16_t kCoopText[10] = {0x3177, 0x3178, 0x3179, 0x3178, 0x316F, 0x38FC, 0x3175, 0x3171, 0x3176, 0x3173};
}  // namespace

void SmwEngine::titleFrame() {
  uint16_t* v = snes_.ppu.vram;
  const uint8_t mode = ram(kMode);
  const bool show = mode == 0x0a || (mode == 0x0b && titleShown_ && ram(0x0db2) == 0 && pickPending_ >= 0);
  if (show && v[kTitleMap + 16 * 32 + kCol + 2] != 0x316f) return;  // (not the menu's screen: its 1 PLAYER GAME's P)
  if (show) {
    if (!titleShown_) {
      std::memcpy(titleTiles_, &v[kTitleChr + 8 * kBorrow], sizeof titleTiles_);
      std::memcpy(titleRow_, &v[kTitleMap + kRow * 32 + kCol], sizeof titleRow_);
      // (the cursor on CO-OP GAME when co-op is on)
      if (coop_ && ram(0x1b92) == 0) snes_.wram[0x1b92] = 2;
      titleShown_ = true;
    }
    for (int t = 0; t < 3; t++)
      for (int y = 0; y < 8; y++) {
        uint16_t w = 0;
        for (int x = 0; x < 8; x++) {
          const int p = kGlyphs[t][y][x] == '.' ? 0 : kGlyphs[t][y][x] - '0';
          w |= (uint16_t)(((p & 1) << (7 - x)) | ((p >> 1) << (15 - x)));
        }
        v[kTitleChr + 8 * (kBorrow + t) + y] = w;
      }
    for (int i = 0; i < 10; i++) v[kTitleMap + kRow * 32 + kCol + i] = kCoopText[i];
    return;
  }
  if (!titleShown_) return;
  titleShown_ = false;
  // (the row as the game had it: whatever it held before)
  for (int i = 0; i < 10; i++) v[kTitleMap + kRow * 32 + kCol + i] = titleRow_[i];
  pickPending_ = -1;
  std::memcpy(&v[kTitleChr + 8 * kBorrow], titleTiles_, sizeof titleTiles_);
}

bool SmwEngine::titleExec(uint32_t pc) {
  CpuRegs& r = snes_.cpu.r;
  if (ram(kMode) != 0x0a) return false;
  if (pc == kMenuCount) {
    if ((r.y & 0xff) != 4 || !titleShown_) return false;
    r.a = 3;
    r.pc = (uint16_t)(kMenuCount + 3);
    return true;
  }
  if (pc == kMenuPick) {
    pickPending_ = (r.x & 0xff) == 2 ? 1 : 0;
    titlePick_ = pickPending_;
    if (pickPending_) r.x = 0;  // (one player)
    return false;
  }
  if (pc == kStartLives) {
    // (co-op: ten lives to share, as the other games' co-op starts)
    if (pickPending_ == 1) {
      r.a = (uint16_t)((r.a & 0xff00) | 9);
      snes_.wram[0x0db4] = 9;
    }
    return false;
  }
  return false;
}

// (Live blocks, layer 1: air is $25. A player's body, big or small: 16 px
// across from x, the 32 px below y.)
bool SmwEngine::clearAt(int x, int y) const {
  const bool vlevel = ram(0x005b) & 1;
  for (int px : {x + 2, x + 13})
    for (int py : {y + 4, y + 18, y + 28}) {
      if (px < 0 || py < 0) return false;
      const int bx = px >> 4, by = py >> 4;
      int i;
      if (vlevel) {
        if (bx >= 32) return false;
        i = ((by >> 4) * 2 + (bx >> 4)) * 256 + (by & 15) * 16 + (bx & 15);
      } else {
        if (by >= kRows) return false;
        i = (bx >> 4) * kScreenBlocks + by * 16 + (bx & 15);
      }
      if (i >= kBlocks) return false;
      const int b = snes_.wram[0xc800 + i] | snes_.wram[0x1c800 + i] << 8;
      if (b != 0x25) return false;
    }
  return true;
}

// ---- Brothers Collide (the bump option)
// One coming down on the other's head bounces off it as off an enemy
// ($01:A8D8: the contact's star, $01:AA33: Y speed $D0, $A8 with B / A held),
// the stomp's sound ($13; a spin jump's or Yoshi's, $02); the one under, on
// the ground, ducks a moment. Y / X newly pressed touching him, he in front
// (4-15 px ahead the way the other faces; not on the same spot), picks him up,
// as a shell is ($01:AA58: $1498 8, the picking up pose): his state's routine
// not run while he's held (see kMainTimers), he's put in the other's hands
// each frame as a shell is ($01:A0B1: 11 px ahead, 4 turning; as high as a
// shell, ducked), the one carrying him carrying ($148F, see kSprDone: no
// climbing, no spin jump), sprites meeting only him (see nearerAt). Y / X let
// go throws him as a shell is kicked ($01:A079: $2E ahead, with half the
// thrower's speed his way; $149A the kick's pose, sound $03), spinning (a
// spin jump: what he lands on spin-killed), a little up; with Up held thrown
// up ($01:A068: Y speed $90, half the thrower's X speed), with Down set down
// ahead ($01:A047: 13 px, 4 px a frame and the thrower's speed). B / A
// pressed: he wriggles free, jumping. Dropped where he is when the one
// carrying him is hurt or killed, gets on a Yoshi, climbs, takes a pipe, or
// the level ends.
namespace {
constexpr int kBumpWait = 8, kThrowWait = 20, kSquash = 10;
constexpr uint8_t kDuckPose = 0x3c;
constexpr uint8_t kRidePose = 0x20;  // (sitting on a Yoshi)
}  // namespace

uint8_t& SmwEngine::bv(int slot, uint16_t a) { return slot == 0 ? snes_.wram[a] : p2_[vix(a)]; }
uint8_t SmwEngine::bv(int slot, uint16_t a) const { return slot == 0 ? snes_.wram[a] : p2_[vix(a)]; }

void SmwEngine::padOf(int slot, uint8_t* p) const {
  const int who = slot ^ (roles_ ? 1 : 0);
  const uint8_t hi = ram(0x0da2 + who), lo = ram(0x0da4 + who), phi = ram(0x0da6 + who), plo = ram(0x0da8 + who);
  p[0] = (uint8_t)((lo & 0xc0) | hi);
  p[1] = (uint8_t)((plo & 0x40) | phi);
  p[2] = lo;
  p[3] = plo;
}

bool SmwEngine::inPlay(int slot) const {
  if (!p2Valid_ || p2Out_) return false;
  return bv(slot, 0x0071) == 0;
}

// (as $03:B664: X + 2, 12 wide; Y + 6 and 26 high big, + 20 and 12 small or
// ducking; riding a Yoshi + 16 and 32, + 24 and 24. prev: where he was as
// his update began, $D1 / $D3)
void SmwEngine::clip(int slot, int* x, int* top, int* bottom, bool prev) const {
  static const int kOff[4] = {0x06, 0x14, 0x10, 0x18}, kHigh[4] = {0x1a, 0x0c, 0x20, 0x18};
  int i = (bv(slot, 0x0073) || !bv(slot, 0x0019)) ? 1 : 0;
  if (bv(slot, 0x187A)) i += 2;
  const uint16_t xa = prev ? 0x00D1 : 0x0094, ya = prev ? 0x00D3 : 0x0096;
  *x = (bv(slot, xa) | bv(slot, (uint16_t)(xa + 1)) << 8) + 2;
  *top = (int16_t)(bv(slot, ya) | bv(slot, (uint16_t)(ya + 1)) << 8) + kOff[i];
  *bottom = *top + kHigh[i];
}

void SmwEngine::contactStar(int x, int y) {
  uint8_t* w = snes_.wram;
  int s = 3;
  while (s > 0 && w[0x17c0 + s]) s--;
  w[0x17c0 + s] = 2;
  w[0x17c8 + s] = (uint8_t)x;
  w[0x17c4 + s] = (uint8_t)y;
  w[0x17cc + s] = 8;
  smokeX_[s] = x;  // (its whole X: see onLowWrite)
  smokeKnown_ |= (uint8_t)(1 << s);
}

// Before the game's player's update: one picking the other up (his Y press
// spent on it, not on a fireball or the cape's spin).
void SmwEngine::bumpPickup() {
  if (!bump || !coopOn() || carry_ >= 0 || bumpWait_ || bubble_ || !inPlay(0) || !inPlay(1)) return;
  if (ram(0x009d) || ram(0x1493) || ram(0x13fb)) return;
  const auto free = [&](int s) {
    return !bv(s, 0x148F) && !bv(s, 0x1470) && !bv(s, 0x187A) && !bv(s, 0x0074) && !bv(s, 0x1407) &&
           !bv(s, 0x13F3) && !bv(s, 0x1419);
  };
  for (int c = 0; c < 2; c++) {
    const int t = 1 - c;
    uint8_t p[4];
    padOf(c, p);
    if (!(p[1] & 0x40) || !free(c) || !free(t) || bv(c, 0x0075)) continue;
    int cx, ct, cb, tx, tt, tb;
    clip(c, &cx, &ct, &cb, false);
    clip(t, &tx, &tt, &tb, false);
    // (touching, and in front of him the way he faces: not standing on the
    // same spot, as both do at a level's start, where the Y press to run
    // would pick him up)
    const int ahead = bv(c, 0x0076) ? tx - cx : cx - tx;
    if (ahead < 4 || ahead >= 16 || ct >= tb || tt >= cb) continue;
    carry_ = c;
    bv(c, 0x148F) = bv(c, 0x1470) = 1;
    bv(c, 0x1498) = 8;
    if (c == 0) {
      snes_.wram[0x16] &= (uint8_t)~0x40;
      snes_.wram[0x18] &= (uint8_t)~0x40;
    } else {
      pickMask_ = true;  // (see kAfter)
    }
    return;
  }
}

void SmwEngine::bumpLetGo(int how) {
  const int c = carry_, t = 1 - c;
  carry_ = -1;
  bumpWait_ = kThrowWait;
  const int cvx = (int8_t)bv(c, 0x007B);
  const bool right = bv(c, 0x0076) != 0;
  int vx = 0, vy = 0;
  bool spin = false;
  switch (how) {
    case 1: {  // thrown
      const int k = right ? 0x2e : -0x2e;
      vx = k;
      if ((k ^ cvx) >= 0) vx = k + (cvx >> 1);
      vy = -0x38;
      spin = true;
      break;
    }
    case 2:  // thrown up
      vx = cvx >> 1;
      vy = -0x70;
      spin = true;
      break;
    case 3: {  // set down ahead
      const int x = (bv(c, 0x0094) | bv(c, 0x0095) << 8) + (right ? 13 : -13);
      bv(t, 0x0094) = (uint8_t)x;
      bv(t, 0x0095) = (uint8_t)(x >> 8);
      vx = (right ? 4 : -4) + cvx;
      break;
    }
    case 4:  // wriggled free
      vx = cvx;
      vy = -0x50;
      snes_.wram[0x1dfa] = 0x01;  // (a jump's sound)
      break;
    default:
      break;
  }
  bv(t, 0x007B) = (uint8_t)std::clamp(vx, -0x7f, 0x7f);
  bv(t, 0x007D) = (uint8_t)vy;
  bv(t, 0x0072) = 0x0b;  // (in the air)
  bv(t, 0x0073) = 0;
  bv(t, 0x140D) = spin ? 1 : 0;
  if (how >= 1 && how <= 3) bv(c, 0x149A) = 0x0c;  // (the kick's pose)
  if (how == 1 || how == 2) {
    snes_.wram[0x1df9] = 0x03;  // (a kick's sound)
    throws_++;
  }
}

// Both brothers updated, before the sprites: the one carried put in the
// other's hands, or let go; one coming down on the other's head bounced off.
void SmwEngine::bumpFrame() {
  if (bumpWait_ > 0) bumpWait_--;
  if (!coopOn()) return;
  if (carry_ >= 0) {
    const int c = carry_, t = 1 - c;
    uint8_t p[4], q[4];
    padOf(c, p);
    padOf(t, q);
    const bool frozen = ram(0x009d) != 0;
    if (!bump || !inPlay(c) || bv(t, 0x0071) || bv(c, 0x187A) || bv(c, 0x0074) || ram(0x1493)) {
      bumpLetGo(0);
    } else if (!frozen && ((q[1] & 0x80) || (q[3] & 0x80))) {
      bumpLetGo(4);
    } else if (!frozen && !(p[0] & 0x40)) {
      bumpLetGo((p[0] & 0x08) ? 2 : (p[0] & 0x04) ? 3 : 1);
    } else {
      // (as $01:A0B1 puts a carried shell: ahead by his facing, nearer
      // turning, at his middle climbing; its top 13 px under his position,
      // 15 small, ducking or picking it up)
      static const int kHand[6] = {11, -11, 4, -4, 4, 0};
      int i = bv(c, 0x0076) ? 0 : 1;
      const int turn = bv(c, 0x1499);
      if (turn) i += turn >= 5 ? 3 : 2;
      if (bv(c, 0x1419) == 2 || bv(c, 0x13DD) || bv(c, 0x0074)) i = 5;
      const int dy = (!bv(c, 0x0073) && bv(c, 0x0019) && !bv(c, 0x1498)) ? 0x0d : 0x0f;
      const int x = (bv(c, 0x0094) | bv(c, 0x0095) << 8) + kHand[i];
      const int y = (int16_t)(bv(c, 0x0096) | bv(c, 0x0097) << 8) + dy - 0x10;
      for (uint16_t a : {0x0094u, 0x00D1u}) {
        bv(t, a) = (uint8_t)x;
        bv(t, (uint16_t)(a + 1)) = (uint8_t)(x >> 8);
      }
      for (uint16_t a : {0x0096u, 0x00D3u}) {
        bv(t, a) = (uint8_t)y;
        bv(t, (uint16_t)(a + 1)) = (uint8_t)(y >> 8);
      }
      bv(t, 0x007B) = bv(t, 0x007D) = 0;
      bv(t, 0x0072) = 0x0b;
      bv(t, 0x0073) = 4;
      bv(t, 0x0076) = bv(c, 0x0076);
      bv(t, 0x13E0) = kDuckPose;
      bv(t, 0x140D) = bv(t, 0x1407) = bv(t, 0x13E8) = bv(t, 0x14A6) = 0;
    }
  }
  // (landed on: ducked a moment, on the ground and nothing else his pose)
  for (int s = 0; s < 2; s++) {
    if (!squash_[s]) continue;
    squash_[s]--;
    if (inPlay(s) && !carried(s) && !bv(s, 0x0072) && !bv(s, 0x187A) && !bv(s, 0x0074) && !bv(s, 0x148F) &&
        !bv(s, 0x0075) && !bv(s, 0x1407) && !bv(s, 0x140D) && !bv(s, 0x149A) && !bv(s, 0x14A6))
      bv(s, 0x13E0) = kDuckPose;
  }
  if (!bump || carry_ >= 0 || bumpWait_ || bubble_ || !inPlay(0) || !inPlay(1) || ram(0x009d) || ram(0x1493)) return;
  for (int a = 0; a < 2; a++) {
    const int b = 1 - a;
    if (bv(a, 0x0074) || bv(a, 0x1407) || bv(a, 0x13F3)) continue;  // (climbing, flying, a P-balloon's)
    int ax, at, ab, bx, bt, bb, pax, pat, pab, pbx, pbt, pbb;
    clip(a, &ax, &at, &ab, false);
    clip(b, &bx, &bt, &bb, false);
    clip(a, &pax, &pat, &pab, true);
    clip(b, &pbx, &pbt, &pbb, true);
    if (std::abs(ax - bx) >= 12 || ab < bt || at >= bb) continue;  // (not touching)
    if (pab > pbt + 4) continue;                                     // (his feet weren't above the other's head)
    if ((ab - pab) - (bt - pbt) <= 0) continue;                      // (not coming down on him)
    uint8_t p[4];
    padOf(a, p);
    bv(a, 0x007D) = (p[0] & 0x80) ? 0xa8 : 0xd0;
    if (!bv(a, 0x0072)) bv(a, 0x0072) = 0x0b;
    snes_.wram[0x1df9] = (bv(a, 0x140D) || bv(a, 0x187A)) ? 0x02 : 0x13;
    contactStar(ax - 2, (bv(a, 0x0096) | bv(a, 0x0097) << 8) + (bv(a, 0x187A) ? 0x1e : 0x14));
    if ((int8_t)bv(b, 0x007D) < 0) bv(b, 0x007D) = 0;  // (knocked out of his jump)
    if (!bv(b, 0x0072)) squash_[b] = kSquash;
    bumpWait_ = kBumpWait;
    bumps_++;
    break;
  }
}

// ---- Bubbles (the bubble option)
// A brother left behind (resting while the other went on, or dragged along
// at the view's edge a while), back after losing a life, or asking for it
// (L / R): in a bubble, as the second slot's brother (the game's player swapped
// there first). His update isn't run (as one carried: see kMainTimers), only
// his drawing, ducked; sprites meet only the other (see nearerAt) and the
// camera follows the other alone (see coopCam). It floats to just behind and
// above the other, through walls, bobbing, kept in the view. B or A pops it
// (not inside a wall: held till it's clear), or the other touching it; out
// with a hop and a moment's flashing.
namespace {
constexpr int kBubbleGrace = 30;  // (frames before it can be popped: not by the press that made it)
}  // namespace

// (One riding a Yoshi too, the Yoshi in it with him: its own turn puts it
// under him where he is, 16 px below his Y, as each frame he rides; a larger
// ring, see bubbleRides. He couldn't be once: left under the view he was put
// on his brother instead, see keepInView, over and over.)
bool SmwEngine::canBubble(int slot) const {
  (void)slot;
  return bubble && !bubble_ && carry_ < 0 && inPlay(0) && inPlay(1) && !ram(0x009d) && !ram(0x1493) &&
         ram(kMode) == 0x14;
}

// (the one in it riding a Yoshi: the two 48 px high, his Y the top)
bool SmwEngine::bubbleRides() const { return p2Valid_ && bv(1, 0x187A) != 0; }

// (no solid block where he'd come out: his middle and his feet; his Yoshi's)
bool SmwEngine::bubbleFree(int x, int y) const {
  const bool rides = bubbleRides();
  for (int dy : {16, 28, 44}) {
    if (dy == 44 && !rides) break;
    const int bx = (x + 8) >> 4, by = (y + dy) >> 4;
    const int b = vertical_ ? vblock(bx, by) : block(bx, by);
    if (b >= 0x100) return false;
  }
  return true;
}

// (him in it: where it is, bobbing, still, ducked, facing the other)
void SmwEngine::bubbleApply() {
  const int ox = (int16_t)(bv(0, 0x0094) | bv(0, 0x0095) << 8);
  const int bob = (int)std::lround(3.0 * std::sin(bubT_ * 0.1));
  const int x = bubX_, y = bubY_ + bob;
  for (uint16_t a : {0x0094u, 0x00D1u}) {
    bv(1, a) = (uint8_t)x;
    bv(1, (uint16_t)(a + 1)) = (uint8_t)(x >> 8);
  }
  for (uint16_t a : {0x0096u, 0x00D3u}) {
    bv(1, a) = (uint8_t)y;
    bv(1, (uint16_t)(a + 1)) = (uint8_t)(y >> 8);
  }
  bv(1, 0x007B) = bv(1, 0x007D) = 0;
  bv(1, 0x0072) = 0x0b;
  bv(1, 0x0076) = ox >= x ? 1 : 0;
  if (bubbleRides()) {
    // (on his Yoshi: sitting on it, not turning it round)
    bv(1, 0x0073) = 0;
    bv(1, 0x13E0) = kRidePose;
    bv(1, 0x187A) = 1;
    bv(1, 0x18DC) = 0;  // (nor it ducked under him)
  } else {
    bv(1, 0x0073) = 4;
    bv(1, 0x13E0) = kDuckPose;
  }
  bv(1, 0x140D) = bv(1, 0x1407) = bv(1, 0x13E8) = bv(1, 0x14A6) = 0;
  bv(1, 0x1497) = 0;
}

void SmwEngine::bubbleStart(int x, int y) {
  bubble_ = true;
  bubX_ = x;
  bubY_ = y;
  bubT_ = 0;
  bubNear_ = true;  // (begun on him: no touch till it's been away)
  bubbles_++;
  snes_.wram[0x1df9] = 0x0e;  // (a swim's stroke: a bubbly sound)
  bubbleApply();
}

void SmwEngine::bubblePop(bool hop) {
  bubble_ = false;
  bubPopFrame_ = snes_.frameCount();
  pops_++;
  if (!hop || !inPlay(1)) return;
  bv(1, 0x007D) = 0xc0;
  bv(1, 0x0072) = 0x0b;
  bv(1, 0x0073) = 0;
  bv(1, 0x13E0) = 0;
  bv(1, 0x1497) = 0x30;  // (flashing a moment: not hurt on coming out onto something)
  snes_.wram[0x1df9] = 0x03;
}

// Once a frame, after the second brother's turn.
// ---- Double Items (the option)
// A block's item out (kBlockSprite, X its slot): a mushroom, a flower, a
// star, a feather, a 1-up ($74-$78) or a Yoshi egg ($2C): its tables kept as
// it starts to rise. Watched after both turns (doubleFrame): gone with a
// brother on it (taken), or an egg hatched (its number changed): the second
// due; gone otherwise (off the screen, in a pit): forgotten. Due: set out in
// a free slot as the first was, rising from the block, the block sprite's
// sound; an egg a 1-up if both brothers have Yoshis.
bool SmwEngine::doubleItem(int slot) {
  if (!doubleItems || !coopOn() || !p2Valid_ || slot < 0 || slot > 11) return false;
  const int num = ram(0x009e + slot);
  if (!((num >= 0x74 && num <= 0x78) || num == 0x2c)) return false;
  for (int i = 0; i < kSprTabCount; i++) dblSnap_[i] = ram(kSprTabs[i] + slot);
  dblSlot_ = slot;
  dblNum_ = num;
  dblLastX_ = ram(0x00e4 + slot) | ram(0x14e0 + slot) << 8;
  dblLastY_ = ram(0x00d8 + slot) | ram(0x14d4 + slot) << 8;
  dblDue_ = false;
  return false;
}

void SmwEngine::doubleFrame() {
  if (!coopOn() || !p2Valid_) {
    dblSlot_ = -1;
    dblDue_ = false;
    return;
  }
  uint8_t* w = snes_.wram;
  if (dblSlot_ >= 0) {
    const int s = dblSlot_;
    const bool alive = ram(0x14c8 + s) >= 8 && ram(0x009e + s) == dblNum_;
    if (alive) {
      dblLastX_ = ram(0x00e4 + s) | ram(0x14e0 + s) << 8;
      dblLastY_ = ram(0x00d8 + s) | ram(0x14d4 + s) << 8;
    } else {
      bool taken = dblNum_ == 0x2c && ram(0x14c8 + s) >= 8 && (ram(0x009e + s) == 0x35 || ram(0x009e + s) == 0x2d);
      for (int r = 0; r < 2 && !taken; r++) {
        const int px = r ? (p2_[vix(0x0094)] | p2_[vix(0x0095)] << 8) : ram16(0x0094);
        const int py = r ? (int16_t)(p2_[vix(0x0096)] | p2_[vix(0x0097)] << 8) : (int16_t)ram16(0x0096);
        taken = std::abs(px - dblLastX_) < 32 && std::abs(py + 16 - dblLastY_) < 40;
      }
      dblSlot_ = -1;
      dblDue_ = taken && doubleItems;
      dblWait_ = 4;
    }
  }
  if (dblDue_ && dblWait_ > 0) dblWait_--;
  if (!dblDue_ || dblWait_ || ram(0x0071) || ram(0x009d)) return;  // (an animation, the game halted: later)
  int free = -1;
  for (int k = 9; k >= 0 && free < 0; k--)
    if (!ram(0x14c8 + k)) free = k;
  if (free < 0) return;
  const bool twoYoshis = dblNum_ == 0x2c && yoshis(-1) >= 2;  // (before the egg: one holding a Yoshi counts)
  for (int i = 0; i < kSprTabCount; i++) w[kSprTabs[i] + free] = dblSnap_[i];
  w[0x161a + free] = 0xff;
  if (dblNum_ == 0x2c) {
    // (an egg isn't a rising item (status 9, thrown up): the first went up
    // through the bouncing block, the second would be stuck in the block now
    // solid, so it's set on top; a 1-up in it if both brothers have Yoshis)
    const int y = (w[0x00d8 + free] | w[0x14d4 + free] << 8) - 16;
    w[0x00d8 + free] = (uint8_t)y;
    w[0x14d4 + free] = (uint8_t)(y >> 8);
    if (twoYoshis) w[0x151c + free] = 0x78;
  }
  w[0x1dfc] = 0x02;  // (an item out of a block)
  dblDue_ = false;
  doubles_++;
}

void SmwEngine::bubbleFrame() {
  if (!coopOn() || !p2Valid_ || p2Out_) {
    bubble_ = false;
    bubbleWant_ = -1;
    return;
  }
  // (the other dying: out with him, see coopSwapRoles; hurt, growing, a
  // pipe's: held as it is)
  const bool ended = !bubble || ram(0x1493) || ram(kMode) != 0x14 || bv(0, 0x0071) == 9;
  if (bubble_ && ended) bubblePop(false);
  int want = bubbleWant_;
  bubbleWant_ = -1;
  if (!bubble_) {
    if (ended) return;
    uint8_t p[4];
    for (int s = 0; s < 2 && want < 0; s++) {
      padOf(s, p);
      if (p[3] & 0x30) want = s;  // (L or R, newly pressed)
    }
    if (want >= 0 && canBubble(want)) {
      if (want == 0) coopSwapRoles();  // (the one bubbled always the second slot's)
      bubbleStart((int16_t)(bv(1, 0x0094) | bv(1, 0x0095) << 8), (int16_t)(bv(1, 0x0096) | bv(1, 0x0097) << 8));
    }
    return;
  }
  if (ram(0x009d)) {  // (the game frozen: held where it is)
    bubbleApply();
    return;
  }
  bubT_++;
  const int ox = (int16_t)(bv(0, 0x0094) | bv(0, 0x0095) << 8), oy = (int16_t)(bv(0, 0x0096) | bv(0, 0x0097) << 8);
  // (behind him, or above him where behind's past the level's end or the
  // view's edge: a jump reaches it; above where he last stood, not rising
  // with each jump, so he can jump up into it)
  const int lvW = vertical_ ? 512 : std::max(1, (int)ram(0x005d)) * 256;
  const int camL = ram16(kCamX) - extL_ + 12, camR = ram16(kCamX) + 256 + extR_ - 28;
  // (riding a Yoshi: the two 16 px taller, a larger ring with a longer
  // touch, 34 for 24: as much further behind and above him, just out of it
  // while he stands)
  const bool rides = bubbleRides();
  const int tall = rides ? 16 : 0;
  int tx = ox + (bv(0, 0x0076) ? -1 : 1) * (rides ? 36 : 26);
  if (tx < std::max(8, camL) || tx > std::min(lvW - 24, camR)) tx = ox;
  if (!bv(0, 0x0072) || bubT_ == 1) bubGroundY_ = oy;
  int ty = bubGroundY_ - (rides ? 44 : 30);
  // (In something solid there, the other by a wall, a ledge or under a low
  // ceiling: it can't be popped inside it, and his B did nothing till the
  // other went on. Above him instead; else before him; else beside him; else
  // on him, where there's always room.)
  if (!bubbleFree(tx, ty)) {
    const int fx = 2 * ox - tx, gy = ty + (rides ? 44 : 30);
    const std::pair<int, int> at[] = {{ox, ty}, {fx, ty}, {tx, gy}, {fx, gy}, {ox, gy}};
    for (const auto& c : at) {
      if (c.first < std::max(8, camL) || c.first > std::min(lvW - 24, camR) || !bubbleFree(c.first, c.second)) continue;
      tx = c.first;
      ty = c.second;
      break;
    }
  }
  const auto step = [](int d) {
    int s = d / 10;
    if (s == 0 && d) s = d > 0 ? 1 : -1;
    return std::clamp(s, -3, 3);
  };
  bubX_ += step(tx - bubX_);
  bubY_ += step(ty - bubY_);
  const int cam = ram16(kCamX), camY = (int16_t)ram16(0x001c);
  bubX_ = std::clamp(bubX_, cam - extL_ + 12, cam + 256 + extR_ - 28);  // (the ring, 16 px round his middle, whole)
  // (and in the level: popped past its ends he'd be lost)
  bubX_ = std::clamp(bubX_, 8, lvW - 24);
  bubY_ = std::clamp(bubY_, camY - 4, camY + 224 - 48 - tall);
  uint8_t p[4];
  padOf(1, p);
  const bool press = bubT_ > kBubbleGrace && ((p[1] & 0x80) || (p[3] & 0x80));
  const int dx = (ox + 8) - (bubX_ + 8), dy = (oy + 20) - (bubY_ + (rides ? 28 : 24));
  const int reach = rides ? 34 : 24;
  // (The other's touch: his coming to it, not its coming to rest on him. Not
  // one climbing's: it comes up to him from below, through him, and the one
  // popped beside a vine fell to where he came from, into the next bubble;
  // nor as he leaves the vine with it still on him. His own button still.)
  const bool near = dx * dx + dy * dy < reach * reach;
  const bool touch = bubT_ > kBubbleGrace && !bv(0, 0x0074) && near && !bubNear_;
  bubNear_ = near;
  bubbleApply();
  if (!press && !touch) return;
  // (out at the nearest free place, a little way: not inside a wall)
  for (int r = 0; r <= 16; r += 2)
    for (const auto& d : {std::make_pair(0, -1), std::make_pair(0, 1), std::make_pair(-1, 0), std::make_pair(1, 0),
                          std::make_pair(-1, -1), std::make_pair(1, -1), std::make_pair(-1, 1), std::make_pair(1, 1)}) {
      const int x = bubX_ + d.first * r, y = bubY_ + d.second * r;
      if (x < std::max(8, camL) || x > std::min(lvW - 24, camR) || y < camY - 4 || y > camY + 224 - 48 - tall ||
          !bubbleFree(x, y))
        continue;
      if (r) {
        bubX_ = x;
        bubY_ = y;
        bubbleApply();
      }
      bubblePop(true);
      return;
    }
}

// The bubble round him, into a finished picture (the one his sprites in it
// were drawn for: bubShow_, see kAfter): a pale ring edged darker, a faint fill, a glint.
// (bright: the picture's own brightness, 0-15: it fades with it)
void SmwEngine::drawBubble(uint32_t* frame, int bright) const {
  if (!bubShow_.on || bright <= 0) return;
  const int kR = bubShow_.r;
  const int cx = bubShow_.x, cy = bubShow_.y;
  const auto blend = [bright](uint32_t c, int r, int g, int b, int a) {
    r = r * bright / 15, g = g * bright / 15, b = b * bright / 15;
    const int cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
    return (uint32_t)(((cr + (r - cr) * a / 256) << 16) | ((cg + (g - cg) * a / 256) << 8) | (cb + (b - cb) * a / 256));
  };
  for (int y = cy - kR - 1; y <= cy + kR + 1; y++) {
    if (y < 0 || y >= 224) continue;
    for (int x = cx - kR - 1; x <= cx + kR + 1; x++) {
      if (x < -kMaxExt || x >= 256 + kMaxExt) continue;
      const double d = std::sqrt((double)(x - cx) * (x - cx) + (double)(y - cy) * (y - cy));
      if (d > kR + 0.7) continue;
      uint32_t& px = frame[y * kLineW + kMaxExt + x];
      if (d > kR - 0.5) {
        px = blend(px, 50, 100, 185, 170);  // (a darker edge: seen on pale skies too)
      } else if (d > kR - 2.0) {
        px = blend(px, 215, 240, 255, 230);  // (the ring)
      } else {
        px = blend(px, 170, 215, 255, 52);  // (the fill)
        // (a glint, up and to the left)
        const double ang = std::atan2((double)(y - cy), (double)(x - cx));
        if (d > kR - 6 && d < kR - 3 && ang < -1.9 && ang > -2.9) px = blend(px, 255, 255, 255, 230);
      }
    }
  }
}
