// Widescreen for Super Mario World (its own ROM: see SmasGame::smw). Work in
// progress: level backgrounds in the margins first.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "core/snes.h"

class SmwEngine {
public:
  explicit SmwEngine(Snes& snes);
  // active: enemies and objects live in the whole wide view (else as on
  // 4:3: Original Timing, the game unchanged but for the scenery)
  void frameStart(int want, bool active, bool hudAnchor);
  int extL() const { return extL_; }
  int extR() const { return extR_; }
  bool gameplay() const { return gameplay_; }
  bool auto43 = false;  // (option, 4:3 Autoscroll: see autoLimit_)
  bool bump = false;    // (option, Brothers Collide: co-op's brothers meet, see bumpFrame)
  bool bubble = true;   // (option, Bubbles: one left behind floats after the other, see bubbleFrame)
  bool doubleItems = false;  // (option, Double Items: a block's item out again once the first is taken, see doubleFrame; a midway gate's for both, see kMidway)
  void drawBubble(uint32_t* frame, int bright) const;  // (the bubble into a finished picture: see SmasGame::afterFrame)
  // Cheats (SmasGame's cheat bits 32-39, shifted down): applied each frame.
  void applyCheats(uint32_t mask);
  // Level select: translevel tl entered from the world map (the title and
  // file select driven there first; anything else reset to them); -1 cancels.
  void requestWarp(int tl);
  bool warpFrame(uint16_t* pad);  // (each frame: true = the controller held at *pad)
  bool warpBusy() const { return warpTl_ >= 0; }
  bool warpMessage() {
    const bool f = warpFail_;
    warpFail_ = false;
    return f;
  }
  void beginLine(Ppu& ppu, int row);
  bool coop() const { return coop_; }
  void markExec();             // the exec hooks (see onExec)
  bool onExec(uint32_t pc);
  int fetchWideTile(Ppu& ppu, int layer, int tx, int ty, int screenX, uint16_t* entry);
  void reset() {
    fillKey_ = -1;
    retryN_ = 0;
    xtraN_ = 0;
    xtraKnown_ = 0;
    xtraStart_ = -1;
    spareOwned_ = 0;
    for (EarlySprite& e : early_) e.side = 0;
    camHistN_ = camSpeed_ = 0;
    smokeKnown_ = 0;
    minorKnown_ = 0;
    lowN_ = 0;
    coopReset();
  }
  std::string debug() const;
  std::string verify() const;  // (development: the 4:3 picture's layer 1 against the level's blocks)
  std::string fillDump() const;  // (development: each row's fill past either end, see planFill)
  // (save states: which ROM, 1 with the player sprites patch; and a state's)
  // (bit 0: the player sprites patch; bit 1: an MSU-1 pack's patch, its chip attached)
  int romVariant() const { return (gfxBank_[1] >= 0 ? 1 : 0) | (snes_.msu ? 2 : 0); }
  static int stateVariant(const uint8_t* p, size_t n) { return n >= 2 && p[0] >= 4 ? p[1] : 0; }

  // ---- two players at once (an experimental test: see smwcoop.cpp)
  void setCoop(bool on);
  // the player select's CO-OP GAME: 1 picked, 0 another, -1 none since asked
  int takeTitlePick() {
    const int p = titlePick_;
    titlePick_ = -1;
    return p;
  }
  bool coopMidTurn() const { return turn_ != 0 || sprSwap_ >= 0 || camSwapped_ || firePass_ != 0 || ridePass_ != 0; }
  // (save states: the second brother and what's on its way to the screen)
  void coopFrame();  // (each frame: a new area, see frameStart)
  void coopSave(std::vector<uint8_t>& out) const;
  void coopPoke(uint16_t adr, uint8_t v);  // (testing: one of the second brother's variables)
  int coopPeek(uint16_t adr) const;        // (... -1: not one of them)
  void coopYoshi(bool carry, uint8_t color) {  // (testing: the Yoshi he brings into the next area)
    p2Carry_ = carry;
    p2Color_ = color;
  }
  bool coopLoad(const uint8_t* p, size_t n);

private:
  Snes& snes_;
  int extL_ = 0, extR_ = 0;
  bool gameplay_ = false;
  bool level_ = false;
  bool active_ = false;  // (see frameStart)
  int vbgAdj_ = 0;       // (a vertical level's background moved by the view: see beginLine)
  bool map_ = false;     // the overworld map, shown wide
  bool title_ = false;   // the title (and the file select over it): a level behind a frame (see fetchWideTile)
  bool black_ = false;
  bool hudAnchor_ = true;  // (the status bar's two sides at the view's edges: see beginLine)   // any other screen: black margins (see frameStart)
  enum Screen { kOther, kScene, kTitle, kMap, kEnding, kCastle };
  Screen screen_ = kOther;  // (what the screen showed last frame: see frameStart)
  int titleTile(Ppu& ppu, int tx, int ty, int screenX, uint16_t* entry);
  // a horizontal level's layer 1 drawn from its blocks (see fetchWideTile)
  bool vertical_ = false;  // ... a vertical one's (512 px wide: the game's tilemap holds it all)
  bool shaft_ = false;     // ... one the camera doesn't scroll across: its walls in the margins (see frameStart)
  int shaftBlock_ = 0x25;  // (their block)
  bool shaftNine_ = false;  // (and its edges and corners round it: shaftBlock_ -4 to +4, see shaftEdge)
  int shaftFill();
  int shaftEdge(bool up, bool down, bool left, bool right) const;
  // (block row by: bit 0 its left edge open, bit 1 its right; only a gap
  // that starts on its last screen, the way in at the bottom: higher up, the
  // gaps its walls slide through (one reaching down into the last screen
  // too), the stone as solid)
  int shaftOpen(int by) const {
    const int c = camX_ >> 4;
    const int screens = ram(0x005d) < 1 ? 1 : ram(0x005d) > 16 ? 16 : ram(0x005d);
    const int last = screens * 16 - 16;
    if (by < last || by >= screens * 16) return 0;
    int open = 0;
    for (int side = 0; side < 2; side++) {
      const int bx = side ? c + 15 : c;
      int top = by;
      while (top >= last && vblock(bx, top) == 0x25) top--;
      if (top < by && vblock(bx, top) != 0x25) open |= 1 << side;  // (empty from by up to a block, the last screen's top or below)
    }
    return open;
  }
  int camX_ = 0, camY_ = 0;
  bool hudLine_ = false;  // a status bar line moved (see beginLine), by hudShift_
  int hudShift_ = 0;  // layer 1's X and Y for this frame's picture
  int width_ = 0;       // the level's width (px)
  uint8_t ram(uint16_t a) const { return snes_.wram[a]; }
  uint16_t ram16(uint16_t a) const { return snes_.wram[a] | (snes_.wram[a + 1] << 8); }
  // The level's blocks (Map16 numbers, low bytes at $7EC800, high at
  // $7FC800: 16 columns by 27 rows a screen, screen after screen) as they
  // were when this frame's picture began: the game's tile changes reach VRAM
  // at the next vblank, so the margins change on the same frame as the middle.
  static constexpr int kRows = 27, kScreenBlocks = 16 * kRows, kMaxScreens = 32;
  static constexpr int kBlocks = kScreenBlocks * kMaxScreens;
  uint8_t blkLo_[kBlocks] = {}, blkHi_[kBlocks] = {};
  // (a vertical level: screens of 16 x 16 blocks, two side by side)
  int vblock(int bx, int by) const {
    if (bx < 0 || bx >= 32 || by < 0) return 0x25;
    const int i = ((by >> 4) * 2 + (bx >> 4)) * 256 + (by & 15) * 16 + (bx & 15);
    return i < kBlocks ? blkLo_[i] | (blkHi_[i] << 8) : 0x25;
  }
  int block(int bx, int by) const {
    const int i = (bx >> 4) * kScreenBlocks + by * 16 + (bx & 15);
    return i >= 0 && i < kBlocks ? blkLo_[i] | (blkHi_[i] << 8) : 0x25;
  }
  // A block's 8x8 tile (dx, dy: 0 or 1) as a tilemap entry: its four from the
  // Map16 pointer table at $0FBE (into bank $0D), top-left, bottom-left,
  // top-right, bottom-right.
  uint16_t blockTile(int b, int dx, int dy, int bx = -1) const;
  // Past the level's ends, per block row: the pattern reaching the edge
  // (1-4 blocks repeating over the 8 columns nearest it: ground, water,
  // bridges), carried on; anything else (a bush, a tree, a wall's edge) not,
  // the row empty there (see planFill).
  int fillKey_ = -1;
  struct FillRow {
    int p = 0;            // the pattern's length (0: empty)
    int16_t b[16] = {};   // its blocks, from the edge outward
    bool open = false;    // (none: the edge block itself empty)
    bool mirror = false;  // (b[] the edge's own blocks inward, shown flipped outward: see planRows)
    bool end = false;     // (a floor carried on past its end piece: never a wall's material, see planFill)
    bool front = false;   // (its tiles in front of sprites with priority 0-1: a front scene's building, Mario walking in behind it)
  };
  FillRow fill_[2][kRows];
  void latticeFill();       // (a room the same 8 columns over and over: see there)
  int latticeStat_[2] = {};  // (rows with something in them << 16 | repeating every 8 << 8 | left unfilled: smastool smwfill)
  // A layer 2 level ($1925 $01, horizontal; $02 with $5B bit 7, its layer 2 solid): its layer 2 blocks
  // from screen 16 on ($7EC800 + $1B00), kL2Cols columns past layer 1's;
  // drawn past the view's middle from them, as layer 1 is (see fetchWideTile)
  static constexpr int kL2Cols = 256;
  bool layer2Level_ = false;
  bool pipeLogs_ = false;  // (a sideways pipe lying on a log bridge in view: see fetchWideTile)
  bool lavaBoss_ = false;  // (Iggy's or Larry's room: see frameStart)
  bool hallBoss_ = false;  // (Morton's, Roy's, Ludwig's or Reznor's: see frameStart)
  int hallTile(Ppu& ppu, int tx, int ty, int screenX, uint16_t* entry);
  bool goalDark_ = false;  // (a goal's walk-off in the dark, co-op: see coopLine)
  bool darkTile(const Ppu& ppu, uint16_t e) const;
  int fetchTile(Ppu& ppu, int layer, int tx, int ty, int screenX, uint16_t* entry);
  int castle_ = 0;  // (the scene after a castle's boss, 1-7: see frameStart)
  int castleTile(Ppu& ppu, int tx, int ty, uint16_t* entry);
  void castleTools();
  int16_t boxEntry() const;  // (the reserve item's OAM entry: see beginLine)
  void hallWall();
  void bowserRoof();
  bool cast_ = false;  // (the cast of enemies: see frameStart)
  int castRow_ = 0, castTop_ = 0, castSplit_ = 224;  // (the line drawn; the cast's scroll at the top, and where it turns round: see fetchWideTile)
  bool roofBoss_ = false;  // (Bowser's roof: see frameStart)
  bool autoLimit_ = false;  // (an auto-scrolling room: the player kept to the 4:3 right edge, see frameStart)
  int autoDim_ = 0;         // (its right margin dimmed this much, faded in and out)
  void lavaRow();
  // Growing / shrinking pipes (sprite $49): their rim a sprite, not drawn
  // until the level runs and the pipe has cleared its rows ($1534 counting
  // down), the room fading in without it. Drawn here till then (see pipeRims).
  uint16_t rimJust_ = 0, rimWant_ = 0;  // (slots new last pack; the last pack's to draw)
  bool rimPacked_ = false;               // (a pack since the table was last sent)
  struct RimSave {
    uint8_t e, oam[4], hi;
  };
  static constexpr int kMaxRims = 16;
  RimSave rimSave_[kMaxRims] = {};
  int rimN_ = 0;
  void pipeRimsPack();
  void pipeRimsSend(bool after);
  int camX2_ = 0;
  uint16_t l2Xor_ = 0;  // (a layer 2 level's tiles: the game's colours and priority against its blocks', see frameStart)
  FillRow fill2_[2][kRows];
  void planRows(int off, FillRow (*out)[kRows]);
  void frontFill();  // (a castle's or ghost house's front scene: see planFill)
  void planFill();

  // ---- sprites: the game's ranges widened by the margin (see applyRanges)
  int rangeL_ = 0, rangeR_ = 0;  // the margins the ROM's ranges are patched for now
  bool rangeV_ = false;           // ... for a vertical level (the loader's rows: as the game's)
  // (orig - left, + left, + right, + both; a draw range a routine sets X bit 8 for itself: widened
  // only as far as the PPU's 9-bit X places sprites, its left reach and its width (aux: the left's original))
  enum { kLeftOut = -1, kLeftIn = 1, kRight = 2, kBoth = 3, kSafeLeft = 4, kSafeWidth = 5, kByteLeft = 6, kByteColumns = 7 };
  static constexpr uint32_t kNoHigh = 0xffffffffu;  // (a one-byte patch: kByteLeft, kByteColumns)
  struct RomPatch {
    uint32_t at;   // file offset
    int16_t orig;  // the original 16-bit value
    int16_t per;   // what it gains with the margins (kLeftOut ..)
    bool word;     // 16-bit operand (else a low byte at `at` and its high byte at `hiAt`)
    uint32_t hiAt;
    int16_t aux;
  };
  std::vector<RomPatch> patches_;
  void addTablePatch(uint32_t lo, uint32_t hi, int per);
  void addWordPatch(uint32_t at, int per, int aux = 0);
  void addBytePatch(uint32_t at, int per);
  void applyRanges(int l, int r, bool vertical = false);
  // Level sprites the loader turned away, every slot of their range taken
  // (see spawnRefused): their column tried again on the loader's idle frames.
  struct SpawnRetry {
    uint8_t idx;    // the sprite's index in the level's list
    uint16_t col;   // its column (level X)
    uint32_t list;  // the list ($CE)
  };
  static constexpr int kRetryMax = 8;
  SpawnRetry retry_[kRetryMax] = {};
  int retryN_ = 0;
  unsigned spawnRefusedN_ = 0, spawnEvictN_ = 0, spawnRetryN_ = 0, spawnLostN_ = 0, spawnExtraN_ = 0, spawnTrailN_ = 0;  // (debugging)
  bool spawnRetry();
  bool spawnRefused();
  bool goalTapeSlot();  // (the goal tape given a slot out of the view: see smw.cpp)
  bool groupSlots(int need, uint16_t rts);
  bool pipeGap(int lx, int by, int py) const;  // (a loader group's slots made first: see smw.cpp)
  bool spawnHold();     // (a line-guided saw's start kept out of the view: see smw.cpp)
  bool holdSpawn_ = false;
  // Level sprites the wide view has up before the 256 px would: kept by their
  // start till their time comes (see earlyLoad in smw.cpp).
  struct EarlySprite {
    int8_t side;    // the side it came in from (1 right, -1 left; 0: as any other)
    uint8_t idx;    // its index in the level's list
    uint8_t dir;    // its way as it starts ($157C)
    uint8_t back;   // (on a rail: on its way back)
    uint8_t air;    // (no ground under its start)
    uint8_t due;    // (frames since the console would have loaded it)
    uint16_t col;   // its column (level X)
    uint16_t x0;    // where it starts
  };
  static constexpr int8_t kEarlyScan = 2;  // (side: loaded as the level starts)
  EarlySprite early_[12] = {};
  bool levelScan_ = false;
  void earlyLoad();
  void earlyTurn(bool start);
  void earlyFrame();
  static constexpr int kEarlyVars = 30, kRailMax = 48;
  uint8_t earlyWas_[kEarlyVars] = {}, earlyNum_ = 0, earlySt_ = 0;  // (as its turn began)
  int earlyAt_ = -1;
  uint8_t rail_[12][kRailMax][kEarlyVars] = {};
  int railN_[12] = {};
  int camHist_[16] = {}, camHistAt_ = 0, camHistN_ = 0;
  int16_t camSpeed_ = 0;
  uint32_t cheats_ = 0;
  int warpTl_ = -1, warpT_ = 0, warpArmT_ = 0;
  int warpHold_ = -1;  // (the level select's translevel, kept for its reloads until the map: see onExec)
  bool warpArmed_ = false, warpReset_ = false, warpFail_ = false;
  void warpFill();  // (the map as played up to the level select's level, the player on its tile)
  int drawnOnCore(int x) const;  // (slot x drew a tile on the 4:3 picture this frame: 1 yes, 0 no, -1 not known)
  // Spare sprite slots (see kSpares): a level sprite turned away, its
  // range's slots all taken, in a slot no range of the setting reaches; its
  // turn drawn into its range's top slot's OAM entries, those kept as they
  // were; its sprites into the frame's free entries at the pack.
  bool spareHeld(int s) const;                       // (a spare slot given out, holding one)
  bool spareFits(int s, uint8_t kind, int top) const;  // (s spare for this sprite: its kind, its range's top)
  int spareFor(uint8_t kind, int top) const;         // (a free spare slot for it: -1 none)
  int spareRegion(int s, int* size) const;           // (the OAM entries it draws in, $0300 + ...)
  int spareWigglerBuffer(int x) const;
  uint16_t legacySpares() const;                     // (a state from before spareOwned_: see coopLoad)
  bool spareYoung(uint32_t pc);                      // (see kYoung)
  void extraTurn(bool start);                        // (a spare's turn begins / ends: see onExec)
  void extraPack();
  static constexpr int kXtraRegion = 24;  // (entries: a Big Boo's range is 21)
  static constexpr int kXtraOam = 64;     // (all the spares' sprites in a frame)
  uint16_t spareOwned_ = 0;               // (the spare slots given out)
  int xtraStart_ = -1, xtraSize_ = 0;     // (the entries held during a spare's turn: -1 none)
  uint8_t xtraSave_[kXtraRegion * 4] = {}, xtraSaveHi_[kXtraRegion] = {};
  uint8_t xtraOam_[kXtraOam * 4] = {}, xtraHi_[kXtraOam] = {};
  int xtraN_ = 0;  // (their sprites this frame, for the pack)
  uint8_t xtraFrom_[12] = {}, xtraTo_[12] = {};  // (each spare's among them, this frame: see drawnOnCore)
  uint16_t xtraKnown_ = 0;                       // (the spares whose those are, this frame)
  void hideWrapped();  // (a sprite's tiles past the 9-bit X, at the pack)
  uint8_t hideLive_[12] = {};  // (each slot's status at the last pack: see hideWrapped)
  uint8_t turnOam_[12] = {};   // (each slot's $15EA as its turn began, this frame: see hideWrapped)
  uint16_t turnSeen_ = 0;      // (the slots whose turn began this frame)
  // Objects that are erased or not drawn once off the 256 px (fireballs and
  // other extended sprites, brick pieces, cannons that fire only on screen):
  // their test (SBC $1B / BNE, X's high byte on the screen) let through in
  // the wide view, and their sprite's X bit 8 set (the game leaves it 0)
  // when the game packs its sprite table ($00:8494).
  struct Gate {
    uint32_t pc;     // the BNE
    uint16_t lo, hi;  // the object's X tables (indexed by X); lo 0: its screen X's low byte in the
                      // sprite just written ($0300,Y), lo 2: its level X's low byte at $02
    uint8_t oam;     // its sprite: 0 none, 1 Y / 4 (the $0200 table), 2 64 + Y / 4 (the $0300 one),
                     // 3 at the next STA $0200,Y (deferPc)
    uint32_t deferPc;
    uint32_t passPc = 0;  // (on the wide view: here; else past the BNE)
  };
  static const Gate kGates[];
  static constexpr int kMaxGates = 16;
  unsigned gatePass_[kMaxGates] = {};  // (each gate's let-throughs: debugging)
  bool hiBit_[128] = {};
  int deferGate_ = -1;
  bool onGate(const Gate& g);
  // Sprites the game writes from an X's low byte alone (smoke, a block's
  // coin): wrapped round into the other margin. Their screen X (rel) taken
  // where they're drawn (see kLowSites), each sprite's by its low byte's
  // difference from the first's; X bit 8 set at the pack off the 256 px.
  struct LowDraw {
    int16_t rel;
    uint8_t entry, n;  // (the first sprite: 0-63 the $0200 table's, 64- the $0300 one's)
  };
  static constexpr int kMaxLowDraws = 16;
  LowDraw lowDraws_[kMaxLowDraws] = {};
  int lowN_ = 0;
  bool onLowSite(uint32_t pc);
  void lowPack();
  // Smoke ($17C0-$17CF: puffs, a hit's star, skid dust, a coin's glitter)
  // keeps only its X's low byte ($17C8): the whole X, worked out as it's
  // written (see onLowWrite); kept in save states.
  int smokeX_[4] = {};
  uint8_t smokeKnown_ = 0;
  int minorX_[12] = {};      // (the same for sparkles, minor extended sprites: $1808)
  uint16_t minorKnown_ = 0;

public:
  void onLowWrite(uint32_t adr, uint8_t v, uint32_t pc);  // (a write to $17C8-$17CB or $1808-$1813)

private:
  struct OffRead {
    uint32_t pc;  // a read of $15A0 (the sprite's off-screen flag)
    uint8_t op;   // 0 LDA, 1 ORA, 2 LDY
    bool byY;     // indexed by Y (else X)
  };
  static const OffRead kOffReads[];
  bool onOffRead(const OffRead& o);
  bool onNearTest(uint32_t pc);  // (a sprite in the margins testing the player's distance by its low byte)

  // ---- co-op (smwcoop.cpp)
  // The Separated Player Sprites patch (see App::applySmwLuigi): each
  // player's tiles in a ROM bank of their own (0 Mario, 1 Luigi; -1 not
  // patched), copied to $7E:2000 by the current player $0DB3 at each frame's
  // start ($00:A1DA). Co-op's second brother's pose comes from his.
  int gfxBank_[2] = {-1, -1};
  bool gfxWindow_ = false;  // ($0DB3 set for that copy only: see kLevelFrame)
  void findPlayerGfx();
  bool coop_ = false;
  bool coopOn() const;               // (a level being played, one player's game)
  int titlePick_ = -1, pickPending_ = -1;
  uint16_t titleRow_[10] = {};
  bool titleShown_ = false;          // (CO-OP GAME drawn on the player select: see titleFrame)
  uint16_t titleTiles_[24] = {};     // (the three tiles it borrows, as they were)
  bool titleExec(uint32_t pc);
  void titleFrame();
  void messageFrame();  // (layer 3's scrolling given back after a message box)
  bool boxOpen_ = false;
  uint8_t boxAfter_ = 0;  // (frames layer 3 is still drawn as kept after the box: see beginLine)
  bool irqFast_ = false;   // (the CPU's speed as the IRQ handler began: see onExec)
  bool boxLine_ = false;   // (this line's layer 3 drawn where it was, from boxMap_: see fetchWideTile)
  uint16_t boxMap_[0x1000] = {};  // (layer 3's tile map as the box opened, before its text)
  uint8_t boxL3_[5] = {};  // ($22-$25 and $13D5 as the box opened)
  void coopReset();
  void coopMarkExec();
  bool coopExec(uint32_t pc);        // (from onExec: false = not one of its hooks)
  void coopLine(Ppu& ppu, int row);  // (from beginLine)
  void coopPack();                   // (from onExec: his sprites into the frame's)
  void coopSync();                   // the second brother put beside the game's
  bool clearAt(int x, int y) const;  // (no block where a player would stand there)
  void coopSwapRoles();
  void padFor(int who);              // a brother's controller where the game reads the player's ($15-$18)
  void swapIn();                     // the second brother's variables in (the game's kept)
  void swapOut();                    // ... and back
  int nearer(int slot) const;        // which brother a sprite meets (0 the game's, 1 the second)
  bool touching(int slot, int x) const;  // (a brother's box on a sprite's, the game's own boxes)
  int nearerAt(int x, int y) const;  // ... the one nearer a place
  int turn_ = 0;                     // 1: the second brother's update running
  uint32_t turnFrame_ = 0;           // (the frame it, or a sprite's swap, began)
  void endTurn();                    // his update over: his kept, the game's back
  void poseTiles(int gb);            // (the pose's tiles into pendTiles_)
  bool wideEdges(uint32_t pc);       // (the player held inside the wide view: see smwcoop.cpp)
  void mapPictures();                   // (the map: Luigi's picture beside Mario's)
  bool mapShown() const;                // (the map on screen, fades included)
  void startNames();                 // (MARIO START ! and LUIGI START !)
  void cutShort();                   // ... or a swap the game's code never came back from
  int sprSwap_ = -1;                 // a sprite slot running with him in
  // A platform's turn with each brother in a frame (see rideEnd):
  int ridePass_ = 0;                 // 1 / 2: its turn with the first, with the second
  int rideFirst_ = 0;                // (the first's slot)
  int rideActed_ = 0;                // (what it did to the first: 2 he stands on it, 1 moved by it)
  bool rideRoles_ = false;           // (roles_ as they began)
  uint64_t rideNmis_ = 0;            // (the vertical blanks begun before them: see rideNmis)
  uint64_t rideNmis() const;
  CpuRegs rideRegs_[2];              // the CPU as they began; after the first
  std::vector<uint8_t> rideRam_[2];  // the memory likewise
  uint8_t rideVars_[160];            // (the brother's variables before his turn)
  unsigned rideTurns_ = 0, rideBoth_ = 0, rideFirsts_ = 0;  // (testing: platforms given both; both on one; the first's kept)
  bool rideStart(int x);             // (a sprite the brothers stand on: both turns due)
  bool rideEnd();                    // one of the two over
  void rideWorld(const uint8_t* from);  // (the memory put back, each brother's own kept)
  int rideDid(int slot) const;       // (what the turn just run did to him)
  uint8_t redraw_ = 0;               // (his drawing from a sprite's turn under way: $0DB3 kept | $80, the game's player's own | $40, see kRedrawA)
  unsigned redraws_ = 0;             // (testing: how many)
  bool roles_ = false;               // the game's slot holds Luigi (Mario died, Luigi played on)
  bool p2Valid_ = false, p2Out_ = false;
  uint8_t p2Form_ = 0;               // (his form, kept from area to area)
  int p2Wait_ = 0;                   // (out: frames since)
  static constexpr int kMaxVars = 160, kMaxKeep = 48;
  uint8_t p2_[kMaxVars] = {}, p1_[kMaxVars] = {}, keep_[kMaxKeep] = {};
  uint8_t pad_[4] = {};              // (swapIn's: the game's $15-$18)
  uint8_t deathHold_[3] = {};
  bool timeUpKill_ = false;          // (that kill the timer's, $00:8E6B: both brothers' end)
  bool killing_ = false;             // (a kill on its way: kKill to kKillEnd, see coopExec)        // ($9D, $1DFB, $0DDA before a swap: a death in it undone)
  uint8_t stateBefore_ = 0;
  uint8_t freezeBefore_ = 0;  // ($9D as a swap began: see swapOut)
  bool gameDied_ = false;            // the game's player killed ($00:F606) while the other plays on
  uint8_t gameDeath_[3] = {};
  // his sprites (from the player's entries, see coopExec) and the frame's
  // tiles and colours they're drawn with: pending at his turn, shown from
  // the upload ($00:A300) that sends the frame's sprites to the PPU
  // (p2OamHi_ bit 7: an entry in colours of its own, his Yoshi's)
  static constexpr int kMaxP2Oam = 24, kMaxP2OamV6 = 12;
  uint8_t p2Oam_[kMaxP2Oam * 4] = {}, p2OamHi_[kMaxP2Oam] = {};
  // (his last turn's, kept: shown again on frames the game draws without
  // running the players, a message box's: see coopPack)
  uint8_t p2KeepOam_[kMaxP2Oam * 4] = {}, p2KeepHi_[kMaxP2Oam] = {};
  int p2KeepN_ = 0;
  int p2KeepAge_ = 0;  // (turns since the kept sprites were taken, while he blinks)
  bool p2Fresh_ = false;
  int p2OamN_ = 0;
  uint8_t p2Plat_[4] = {};  // (his place on Iggy's / Larry's platform: see platSwap)
  void platSwap();
  uint8_t oamSave_[0x100] = {}, oamHiSave_[0x40] = {};
  uint16_t pendTiles_[2048] = {}, pendPal_[16] = {};
  uint64_t pendMask_[2] = {}, altMask_[2] = {};
  uint64_t pendOwn_[2] = {}, altOwn_[2] = {};  // (of those: their own colours, a Yoshi's; his tiles)
  uint16_t altTiles_[2048] = {}, altPal_[16] = {};
  void copyTiles(uint16_t src, int word, int words, int gb);  // (into pendTiles_: see poseTiles)
  // Yoshi in co-op: one each (see yoshis). The second brother's, kept from
  // area to area as the game keeps its player's ($0DC1 riding, $13C7 its
  // colour), brought in with him (yoshiDue_, at his next turn).
  bool p2Carry_ = false;
  uint8_t p2Color_ = 0;
  bool yoshiDue_ = false;
  int yoshis(int but) const;        // Yoshis in the level, babies, eggs hatching one (slot but not counted)
  int freeSlot() const;             // (a free slot as $02:A9E4 finds one, -1 none)
  bool ridden(int slot) const;      // (a Yoshi ridden by either)
  void yoshiRunsOff();              // (the one being killed: his Yoshi runs off)
  // A baby Yoshi draws itself in its turn ($02:EA41) with the Yoshi upload
  // pointers too: VRAM's set taken already this frame (an adult drawn with
  // the game's player), into the second (none drawn with him): see kSprRun.
  bool tilesReal_ = false, tilesAlt_ = false;
  int babyCap_ = -1;
  uint8_t babyPtr_[8] = {};         // ($0D8B-$0D8E, $0D95-$0D98 before its turn)
  uint8_t babyOam_[0x100] = {};
  uint64_t babyMask_ = 0;           // (its entries, of the $0300 table's 64)
  void babyCapEnd();
  // His fireballs: two of his own (see kFireSlots), kept here; in the
  // extended sprites' slots 8 and 9 for his turn and a second run of their
  // loop, their sprites put in free entries at the pack.
  uint8_t p2Fire_[12][2] = {};
  bool fireIn_ = false;             // (his in the slots for his turn)
  int firePass_ = 0;                // (1: the loop's second run, his in the slots)
  uint8_t fireSave_[0x200] = {}, fireSaveHi_[0x80] = {}, fireRef_[0x200] = {};
  bool fireSaveBit_[128] = {};
  static constexpr int kMaxP2Fire = 8;
  uint8_t p2FireOam_[kMaxP2Fire * 4] = {}, p2FireHi_[kMaxP2Fire] = {};
  int p2FireN_ = 0;
  void fireSwap();
  bool fireLoop();                  // ($02:9B12 with X 8: the second run begun or ended)
  void firePack();
  void fireAbort();
  // The map's picture of him (see kMapPortrait): drawn again as him, the
  // game's state before it put back.
  int portraitPass_ = 0;
  int portraitN_ = 0;
  bool portraitTiles_ = false;
  uint8_t portraitOam_[16] = {}, portraitHi_[4] = {};
  uint16_t portraitRegs_[3] = {};   // (X, Y, P at the drawing's start)
  std::vector<uint8_t> portraitPre_, portraitPost_;
  bool altOn_ = false;
  bool packed_ = false;
  bool hudNames_ = false;
  uint64_t ampMask_[2] = {};  // (the start's "&": its sprites, this frame; see startNames)
  int goalBy_ = -1;
  bool goalBefore_ = false;  // ($1493 as a swap began: see swapOut)  // (who ended the level, $1493 set: 0 Mario, 1 Luigi; his name the course clear's)  // (co-op: MARIO / LUIGI on the status bar, see coopLine)  // (a frame's sprites made since the last upload: see coopPack)
  unsigned p2Turns_ = 0, p2Swaps_ = 0;
  uint32_t lastKill_ = 0;
  // A brother's death while the other plays on: the death's tune, then the
  // sound chip back as it was before it, the level's music going on.
  std::vector<uint8_t> lastApu_, apuSnap_;
  // (an MSU-1 pack's music: its chip and its patch's notes as they were before the tune)
  std::vector<uint8_t> msuSnap_;
  uint8_t msuRam_[7] = {};
  int msuWait_ = 0;
  int musicBack_ = 0;
  unsigned musicBacks_ = 0;  // (testing: the music put back)
  void deathTune();
  bool musicPutBack();  // (the chip back now, if the game's music is still the one it held)
  void musicDrop();     // (nothing to put back: the game's own music since)
  void musicTick();  // (testing: where the last kill was called from, | 1 << 24 his)
  // the camera (see coopCam): aimed between them; one resting (his
  // controller untouched 3 s) left out of it, brought along
  int idle_[2] = {1 << 20, 1 << 20};  // (per controller: frames untouched)
  bool rests(int slot) const;         // (slot 0 the game's player, 1 the second)
  uint8_t camHold_[8] = {};  // ($94-$97, $142A-B, $13FD, $74: see coopCam)
  bool camSwapped_ = false;
  bool camRest_ = false;  // (the game's player resting: the camera the other's alone)
  void coopCam(bool before);
  void camFollow();  // ($55 by where the camera went, at most kCamStep a frame: see there)
  static constexpr int kCamStep = 15;
  int camPrev_ = 0;
  uint32_t camFrame_ = 0;
  bool camStep_ = false;
  void keepInView(int slot);
  // Brothers Collide (the bump option): one landing on the other bounces
  // off his head; Y / X pressed touching him picks him up, as a shell, let go
  // throws him spinning (see bumpFrame).
  int carry_ = -1;           // (the slot carrying the other: -1 none)
  int8_t cloud_[12] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};  // (the slot riding each Lakitu's cloud, by sprite: -1 none)
  // Bubbles (the bubble option): the second slot's brother in a bubble,
  // floating after the other (see bubbleFrame).
  bool bubble_ = false;
  // (Double Items: the block's item as it came out, its tables; its slot,
  // where it was last; due; counts)
  uint8_t dblSnap_[64] = {};
  int dblSlot_ = -1, dblNum_ = 0, dblLastX_ = 0, dblLastY_ = 0, dblWait_ = 0;
  bool dblDue_ = false;
  uint32_t doubles_ = 0;
  unsigned midways_ = 0;     // (testing: the other brother made big by a midway gate, see kMidway)
  bool doubleItem(int slot);
  void doubleFrame();
  int bubX_ = 0, bubY_ = 0;  // (his position in it, the level's)
  int bubT_ = 0;             // (frames in it)
  int bubGroundY_ = 0;       // (Bubbles: where the other last stood: see bubbleFrame)
  bool bubNear_ = false;     // (the other within its touch last frame: a touch is his coming to it)
  uint32_t bubPopFrame_ = 0xffffffff;  // (the frame it was popped in: see kSprRun)
  int bubbleWant_ = -1;      // (the slot asking for one this frame: left behind, see keepInView)
  int pinned_[2] = {};       // (frames held at the view's edge, per slot)
  int climbPin_[2] = {};     // (frames held at the view's top climbing, per slot: see holdClimb)
  unsigned climbHeld_ = 0;   // (testing: frames one was held there)
  void holdClimb(int slot);
  bool scrollsUp(int slot) const;
  struct BubbleShot { bool on = false; int x = 0, y = 0, r = 16; };
  BubbleShot bubPend_, bubShow_;  // (where it's drawn: this frame's, for the next picture; the shown one's)
  unsigned bubbles_ = 0, pops_ = 0;  // (testing)
  void bubbleFrame();
  void bubbleStart(int x, int y);
  void bubblePop(bool hop);
  void bubbleApply();
  bool bubbleFree(int x, int y) const;
  bool bubbleRides() const;
  bool canBubble(int slot) const;
  // (each Yoshi's berry, by its slot: the bitten one's place, $18B0-$18B3,
  // and its kind, $18D6: see kBerryBite; the slots' bits holding them)
  uint16_t berryAt_ = 0, berryKind_ = 0;
  uint8_t berryPos_[12][4] = {}, berryType_[12] = {};
  unsigned berryFixed_ = 0;  // (testing: places put back that the other Yoshi had written over)
  int bumpWait_ = 0;         // (frames before they meet again: after a bounce, a throw)
  int squash_[2] = {};       // (frames of the ducked pose left, per slot: landed on)
  bool pickMask_ = false;    // (the second brother picked up the other this frame: his Y press spent)
  unsigned bumps_ = 0, throws_ = 0;  // (testing: bounces, throws)
  bool carried(int slot) const { return carry_ >= 0 && carry_ != slot; }
  uint8_t& bv(int slot, uint16_t a);  // (a brother's variable: slot 0 the game's, 1 the second's)
  uint8_t bv(int slot, uint16_t a) const;
  void padOf(int slot, uint8_t* p) const;  // (his $15-$18 as padFor makes them)
  bool inPlay(int slot) const;
  void clip(int slot, int* x, int* top, int* bottom, bool prev) const;  // (the game's, $03:B664)
  void bumpPickup();         // (each frame, before the game's player's update)
  void bumpFrame();          // (each frame, both updated)
  void bumpLetGo(int how);   // (0 dropped, 1 thrown, 2 thrown up, 3 set down, 4 wriggled free)
  void contactStar(int x, int y);
};
