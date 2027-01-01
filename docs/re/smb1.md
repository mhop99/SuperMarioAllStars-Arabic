# SMB1 / Lost Levels engine (All-Stars) — findings

Both titles share one engine port. SMB1 code: banks `$03-$05`; Lost Levels: `$0D-$10`.
The port locates everything by byte signature (`src/game/smb1.cpp`), so addresses
below are SMB1's unless noted.

## RAM (same for SMB1 and LL)
| addr | meaning |
|---|---|
| `$0770` / `$0772` | OperMode (0 title, 1 game, 2 ending, 3 game over) / OperMode_Task (3 = gameplay) |
| `$075A` | lives (displayed value - 1) |
| `$075F` `$075C` `$0760` | world, level, area number |
| `$0750` | area pointer; `$0751` entrance page, `$0752` alt entrance, `$075B` halfway page |
| `$0757` | fetch-new-timer flag, `$0774` disable-screen flag |
| `$0756` / `$0754` | power (0 small, 1 super, 2 fire) / size (0 big, 1 small) |
| `$07AF` | star timer (NES `$079F` + `$10`), `$07AE` injury timer |
| `$07E9-$07EB` | level timer digits |
| `$071A/$071B/$071C/$071D` | screen left page, right page, left x, right x |
| `$0725/$0726` | area parser page / column |
| `$0219,x` `$0078,x` `$0237,x` | object X, page, Y (x = 0 player, 1-6 enemies, ...) |
| `$00A0` | player Y speed |
| `$03AD-$03B3` | relative X per object class (player, enemy, fireball, ...) |
| `$0B45+` | per-object OAM offset (enemies at `$0B46,x`, base `$0900`) |
| `$0500` / `$05D0` | block buffer (collision), 2 pages of 16x13 metatiles |
| `$0800-$0A1F` | OAM buffer; `$0C00+4n` per-sprite high bits (bit0 = X bit 8), packed by `$05:DD7A` |
| `$1602` | music queue (e.g. `$0D` = star music) |
| `$5C` | BG3 mode (1 = cloud panorama streaming, only while `$0EDC` != 0: night levels have `$5C`=1, `$0EDC`=0) |
| `$0ED9` | next cloud metatile column index (`page*$E0 + col`, 12 pages, wraps at `$A80`) |
| `$7F3000` | cloud metatile map (14 rows x 16 cols per page) |
| `$7E2000` | hill panorama: 16 pages of 32x32 tilemap words (`$800` each, up to `$7E9FFF`); page = `$0EFE & $0F` (`$04:9B7D`). Streamed into BG2 in strips of 8 columns (one every 64 BG2 px). Night levels (3-1, 6-2) don't stream at all: BG2 is a 512 px map drawn once, shown as screen column c → map column c mod 64; the WRAM pages beyond the first two are stale. An area entered mid-level (a pipe's way out) has its pages written from its entry page on; earlier pages keep the previous area's (8-4). Verified 2026-10-21 with vramlog and WRAM/VRAM column fits. |

## Code
* Flagpole's flag (`$30`): the area object `$03:AAFA` puts it in slot 5 whatever is there; its routine `$03:B8F5` (RTS `$03:B98C`) looks at slot 5 only, the slide `$03:B309` asks `$21`=`$30` (else straight to the walk, no points). Its sprites are its own, `$08F0`-`$08FB` (`$05:EAA0`). In the wide view a lift or enemy still in view can hold slot 5 (3-1, 3-3, 6-3, 8-2): the port keeps the flag aside and lends it the slot while its routine runs (`flagExec`/`lendFlag`/`placeFlag`), so both show; it moves in once the object has gone. The Lost Levels' area object `$0D:A88D` (X + 8, not - 8) is left to the game: in its 6-1 the flag takes a Piranha Plant's slot at 4:3 too. Verified 2026-12-27.
* Jumpspring area object `$03:ABD5` (LL `$0D:A967`): it takes the first free object slot (`FindEmptyEnemySlot` `$03:AA5E` searches 8 slots; LL's inline search covers 7), without checking that one was found. It then sets X `$021A`, page `$79`, Y `$0238` and `$5E` (fixed Y), ID `$32` in `$1C`, `$BC`=1 and flag `$10`, and writes metatiles `$6F`/`$70`. Slot 5 is also used by the flagpole's flag (`$30`) and by power-ups: a spring set up there is overwritten (2-1 at 21:9, with five enemies alive; the player then stood on its tiles, stuck). `EraseEnemyObject` is `$03:CE00` (LL `$0D:CD08`): it zeroes `$10,$1C,$29,$0110,$012E,$0792,$03A2` and sets `$0257`=`$20`. Verified 2026-10-21.
* Bowser (All-Stars): `BowserGfxHandler` (`$03:D647`) runs `ProcessBowserHalf` (`$03:D6D4`) for the
  front only. It moves the rear copy (`$06CF`), but the rear is never drawn. The whole of Bowser is six
  sprites drawn by `$05:D055` (LL `$0F` copy), called from `EnemyGfxHandler` at `$03:EF22`: four
  16x16 and two 8x8, X from `Enemy_Rel_XPos`. `$05:D14E` then sets X bit 8 in the `$0C00+4n` high
  bytes for each 8 px column past the 256 px screen, with a 16-bit position. It writes `$03` for the
  first column but `$01` (8x8) for the last column's two 16x16 sprites: hidden at 4:3, cut in half in a
  margin. Verified 2026-10-21 with watch/trace in 1-4.
* VictoryMode (`$0770` = 2) runs from the axe through the walk to Toad or the princess, the
  messages and the time tally. The area parser stops 96 px past the screen at 1-4's end.
  All-Stars' 8-4 ending writes its text on BG3 (map `$5800`); the Toad message is on BG1.
  In 8-4 the walk to the cage uploads no BG1 columns while the camera moves on about 277 px
  (parser `$0725` still advancing). The screen shows what the 512 px VRAM ring holds there.
  1-4's walk uploads its columns as usual.
* Vine (All-Stars):
  * The handler at `$03:BA36` (LL `$0D:B7F9`) works on the vine object, slot index `$039A,Y` (9 here), with flag count `$0398` and height `$0399`.
  * It draws the vine by `JSL $05:DA72`: X from `Enemy_Rel_XPos`, X bit 8 from a 16-bit position.
  * At `$03:BA6B` it erases the vine once `Enemy_OffscreenBits & $0F == $0F`, i.e. fully off the 4:3 screen.
* Castle maze loop (4-4, 7-4, 8-4): camera, parser and player go back exactly 1024 px.
  * The hills/backdrop layer (half speed) goes back its whole 512 px map, so on screen nothing changes. From then on the map no longer follows the panorama's own order, so the margins show the map itself (`bg2Looped_`; checked over three laps of 7-4, 4-4 and 8-4, 2026-12-26).
  * The camera can briefly be left of 0 (4-4: 897 to -107). Level columns left of 0 are then real: VRAM still holds them.
* The freed Toads' row at the end of 7-4: `$04:F962` (LL 7-4 and C-4: `$00:E162`), counter `$0F7F` up to `$D0`, 8-bit X. In the wide view they are placed with the ninth X bit so they run on to its edge (`toadRow_`).
* Lifts `$26`/`$27` that go round in a shaft are two enemy-data entries in the same column. They move 1 px a frame and wrap after 256, so their distance is set by when each starts. If the second has to wait for a slot, `phaseLift` starts it at the height that keeps the data's distance (wide view only).
* The title screen is `$0770` = 0, `$0772` = 3 (GameMenuRoutine). It shows 1-1's start with the
  logo; the attract demo plays there too.
* Cloud bonus areas (area pointer `$2B`; `$34` at night) have the "BONUS" Mario picture on BG2,
  written into the hill panorama pages, and plain sky after it.
* The card between levels (and TIME UP) is `$0772` = 1 (ScreenRoutines, `$073C` its step). Its grey
  is BG1 tiles filling map columns 0-31. The other 32 columns are empty, and BG2 keeps the last
  level's hills there. Text is on BG3, and the level picture is BG1 framed by BG2.
* The intro scene before x-2's pipe is area pointer `$29` (SMB1 worlds 1/2/4/7; LL 1/3/5/6), LL A/B `$3F`:
  a scroll-locked screen at camera 0, built out to x 384. The level select skips it.
* Castle step metatiles `$F5`/`$F6` are below `CheckForSolidMTiles`' group-3 threshold `$FC` (All-Stars' table, not the NES `$C4`), yet the player stands on them.
* `GetXOffscreenBits` `$03:FE1E` (screen-edge loads at `$FE22`, `$FE2B`).
* `CheckRightBounds` (enemy spawn at ScreenRight+`$30`) `$03:C4FA`; LL `$0D:C387`.
* `OffscreenBoundsCheck` (erase at left-`$48`, right+`$48`) `$03:DC09`; LL `$0D:DB06`.
* `GetBlockBufferAddr` `$03:ACF6` (table `$ACF2`), `BlockBufferCollision` `$03:EB81`.
* Area pointer lookup `$04:C034` (world tbl `$04:C11C`, area tbl `$04:C124`); LL `$0E:C389`
  (world tbl `$0E:C499`, 13 worlds, area tbl `$0E:C4A6`). Worlds with 5 areas have an
  intro area at index 1; the last area of each world has type bits `$60`.
* Cloud column builder `$04:8B87` (metatile table `$04:BD09`), hill column builder `$04:9B35`.
* NMI `$03:8308`; OAM DMA from `$0800` at `$03:9B1D`.

## Streaming limits (what the widescreen margins rely on)
* Level (BG1, 64x32 map at VRAM `$0000`): the parser runs 93-110px ahead of the right edge;
  the 512px ring leaves ~146px of history on the left. Margins: right <= 64, left <= 144.
* Hills (BG2, map `$0800`, 1/2 speed): 256px periodic, mirrored from the visible area.
* Clouds (BG3 rows 4-31, map `$5800`, 1/4 speed): built from `$7F3000` in the margins.
* HUD: BG3 rows 0-3 (scanlines 0-31), fixed scroll.

## Enemies the wide view has early (SMB1 and Lost Levels; src/game/earlyhold.h, 2026-12-28)

The console loads an enemy once `(ScreenRight + $30) & ~15` reaches its data column (camera + `$12F`); the wide range does so a margin's width sooner. So that it is where the console has it when met, an enemy keeps to its start till then (`takeEarly`, `earlyTurn`, around the enemy loop's `JSR EnemiesAndLoopsCore`): Koopas, Buzzy Beetles, Goombas and Spinies step on the spot or pace, Paratroopas and Hammer Bros hop in place. A group's members (`$37`-`$3E`) are due with their group's data column. (They fill any free slot of nine, `$CA42`/`$03:CB62`: `CPX #$09`; single enemies use 0-4 in LL. All nine are held, or a member not held walks into its waiting neighbour and turns both round.) One that starts in the air falls as it would and waits where it lands, its fall's frames longer. (SMB1 since 2026-12-28 too, at the user's word.) A late enemy placed beyond the view's edge (`placeLate`) goes by the area's age, `areaAge_`, kept in save states: `areaFrames_` starts again at a load, and LL 3-3's Koopa came in 57 px sooner after one, in view.

Per enemy, slot X: X `$021A`/`$79`, X fraction `$0402`, X speed `$5E`, way `$47` (1 right, 2 left), Y `$0238`/`$BC`, Y fraction `$041D`, Y speed `$A1`, Y force `$043D`, state `$29` (bits 0, 6: in the air). Hammer Bro timers: `$0792` (the ground is ignored while it runs, a jump down through the bricks) and `$020F` (till the next jump). Undoing a jump with `$0792` still running drops him through the floor.

## Co-op playtest fixes (2026-12-29; src/game/smb1.cpp, smb1coop.cpp)

* Lifts in the margins: the game gives an object past the 4:3 screen no collision box (LargePlatformBoundBox: GetXOffscreenBits), so a player there fell through. A brother left behind at the left edge met this each time he jumped back onto his lift. They have their box there now, solo too (the one change outside co-op: only the box, `$0F9C` up, differs).
* The screen, held for a brother at its left edge, went 3 px and none by turns as the other walked on: scrollSet_ now lets it go as far as that brother has room for.
* A brother's death tune ending inside a pipe, or while the game is not in play: the area's music was never sent again (8-4's rooms share one song). It is sent once play goes on.
* Star and fire colours were read as the picture came; on a busy frame that is inside the other's turn. Taken with his turn now.
* His left half stood alone at the far side when he went out over the right edge of the 4:3 screen.

### The pause menu in widescreen (2026-12-29)

- `$0776` bit 0 = paused (menu up); `$0B77` is only the menu's line (0-2) and keeps its value after the menu closes;
  `$0B74` = window HDMA (channel 3, `$2126`) on, `$0B75` = step (0 opening, 1 open, 2/3 picked).
- The menu is all sprites: text in entries 0-33, its panel 40 of tile `$1CD` in 34-73, everything else put away. The
  panel shows through a window (TMW = `$10`).
- `menuDx_` (set at the OAM upload) moves its sprites and, in `beginLine`, the window to the display's middle. It used to
  be done by moving the view, told by `$0B77`: off centre until the cursor moved, and the view stayed moved in play.
- Game Over menus of all games, SMB2's and SMB3's pause boxes: checked, in the 4:3 game's place at 0/46/112.

### Rope lifts ($24) and their other half (2026-12-29)

- The pair are two objects, the right one further along the level. The half loaded last has its partner's slot in
  `$29,X` and tests / moves both; the first keeps `$29,X` = `$FF`, and LargePlatformCollision (`$03:E1E7`, LL `$0D:E137`)
  skips a lift with bit 7 set: alone it isn't solid. Off the 4:3 screen that is never seen; in the right margin it is
  (about 70 px of scrolling), and a co-op brother ahead fell through. `liftLone_` stands him on it till the partner loads.
