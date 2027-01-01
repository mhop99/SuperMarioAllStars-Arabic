SUPER MARIO WORLD - PC, STEAM DECK, MAC & ANDROID PORT
Version 1.0

A native Windows, Linux (Steam Deck), macOS and Android version of Super Mario
World (SNES), with true widescreen, simultaneous two-player co-op, a launcher,
save states, rewind, achievements, cheats, level select, a music player and
MSU-1 music packs.

Made from the Super Mario All-Stars port (which also plays Super Mario
World, beside the four All-Stars games).


=====================================================================
 IMPORTANT: YOU NEED YOUR OWN ROM
=====================================================================

This download contains NO game data. It runs from a ROM of your own copy of
the cartridge:

    Super Mario World (USA).sfc          (CRC32 B19ED489, 512 KB)

Without it the game will not start. Other dumps of Super Mario World may run
(the launcher shows their file name in amber), but widescreen, co-op, cheats
and the level select are made for the USA version.

This is an unofficial fan project. It is not affiliated with, endorsed by or
connected to Nintendo. Super Mario and all related names are trademarks of
Nintendo. Please do not ask for, or share, ROM files.


=====================================================================
 WINDOWS
=====================================================================

Requirements: Windows 10 or 11 (64-bit), a graphics card with Direct3D 11.
Nothing else needs installing.

1. Unzip the folder anywhere you like (not inside Program Files).
2. Put "Super Mario World (USA).sfc" in the same folder as
   SuperMarioWorld.exe (or in a "roms" folder next to it).
3. Run SuperMarioWorld.exe.

The ROM's location is remembered. If it isn't found, the launcher's card says
"ROM not found" - copy the ROM in while the launcher is open and it is picked
up within a second.

Optional shortcut: start the game directly with
    SuperMarioWorld.exe --game smw

Files the game creates next to the exe:
    smw_port.ini         your settings (delete it to reset all settings)
    achievements.ini     your achievements
    saves\               battery save (smw.srm) and save states
    screenshots\         screenshots (F12)

It can share a folder with the Super Mario All-Stars port: the two keep their
own settings, and share saves and achievements.


=====================================================================
 ANDROID
=====================================================================

Requirements: Android 6.0 or later, 64-bit phone or tablet.

1. Copy the APK to your device and open it. Android will ask you to allow
   installing apps from that source - allow it, then install.
2. On first launch the card says "ROM not found": tap it and pick your
   "Super Mario World (USA).sfc" in the file picker. It is copied into the
   app, so you only do this once.
   (Or copy the ROM with a computer into
    Android/data/com.darhkfox.marioworld/files, or a "roms" folder there.)

It is an app of its own: it installs beside the Super Mario All-Stars port,
with its own saves and settings, kept in the app's own storage. Screenshots go
to Android/data/com.darhkfox.marioworld/files/screenshots. Leaving the app
saves your game progress.


=====================================================================
 STEAM DECK / LINUX
=====================================================================

Requirements: a 64-bit Linux PC or Steam Deck with OpenGL ES 3 graphics
drivers (any recent Mesa or NVIDIA driver; SteamOS has them).

1. Download SuperMarioWorld-Linux-x86_64.AppImage and make it executable
   (Properties > Permissions > "Is executable", or chmod +x in a terminal).
2. Run it. On first launch, click the "ROM not found" card and pick your
   "Super Mario World (USA).sfc" in the file dialog; it is copied in, so you
   only do this once. (Or drop the file on the window, or put it in a "roms"
   folder beside the AppImage.)

Steam Deck: do step 1 and 2 in Desktop Mode, then add the AppImage to Steam
(Add a Non-Steam Game) to play it in Gaming Mode. The Deck's controls work as
a controller; the touch screen works too.

F11 or Alt+Enter switches between windowed and fullscreen. Saves, states and
settings are kept in ~/.local/share/SuperMarioWorld. On Linux the slang shader
presets and High Frame Rate aren't available (the built-in CRT filters are).


=====================================================================
 MAC
=====================================================================

Requirements: macOS 11 Big Sur or later, on an Apple silicon or Intel Mac.

1. Open SuperMarioWorld-macOS.zip and move Super Mario World to your
   Applications folder.
2. Open it. The app isn't signed with an Apple developer account, so the
   first time macOS says it can't check it for malware. On macOS 15 or later,
   click Done, then System Settings > Privacy & Security > Open Anyway. On
   macOS 11 to 14, right-click the app, choose Open, then Open again. You only
   do this once.
3. Click the "ROM not found" card and pick your "Super Mario World (USA).sfc";
   it is copied in, so you only do this once. (Or drop the file on the window,
   or put it in a "roms" folder beside the app.)

Option+Return or Ctrl+Cmd+F switches between windowed and fullscreen. Saves,
states and settings are kept in ~/Library/Application Support/SuperMarioWorld.
The slang shader presets work on the Mac too (your own go in a "shaders" folder
there); High Frame Rate is Windows-only.


=====================================================================
 CONTROLS
=====================================================================

                      Keyboard (player 1)    Controller (Xbox layout)
  D-pad               Arrow keys             D-pad / left stick
  B / A / Y / X       Z / X / A / S          bottom / right / left / top
  L / R               Q / W                  LB / RB
  Start               Enter                  Menu / Start
  Open the menu       Esc or Right Shift     View / Select
  Game's Select       (Menu > Press Select)  Left stick press
  Save / load state   F5 / F8
  Fast forward (hold) Tab                    RT
  Rewind (hold)       Backspace              LT
  Fullscreen          F11 or Alt+Enter
  Screenshot          F12

  Player 2 keyboard:  I J K L (D-pad), N = B (jump), H = Y (run), M = A,
                      U = X, P = Start

PlayStation, Switch Pro and USB/SNES-style controllers work too. Everything can
be rebound under Menu > Options > Controls (keyboard and controller, both
players). Each controller keeps its player number when others are plugged in or
out.

Super Mario World uses Select to drop the item in the reserve box: use the
left stick press, or "Press Select In Game" in the menu, or set Controls >
Select Button to "Tap: Game Select - Hold: Menu".



=====================================================================
 TWO-PLAYER CO-OP
=====================================================================

Mario and Luigi play at the same time: Menu > Options > Multiplayer >
Two-Player Co-op. Player 1 (controller 1) is Mario, player 2 (controller 2,
or the player 2 keys) Luigi. Both can ride Yoshis (two at most), and the screen
follows both.

  - Lives are shared. A brother who loses a life while the other plays on
    comes back beside him.
  - Left idle: a brother whose controller hasn't been touched for 3 seconds
    is brought along if the screen leaves him behind (so one person can play
    with co-op left on).
  - To keep co-op smooth, the emulated console runs at double speed while
    co-op is on. One-player games keep the original console timing exactly.
  - Save states and rewind keep both players.

Co-op options (Options > Multiplayer):
  - Bubbles (on by default): a brother left behind, or coming back after
    losing a life, floats after the other in a bubble. Press B or A to pop
    it, or have your brother touch it. L or R puts yourself in a bubble.
  - Brothers Collide (off by default): land on your brother to bounce off
    his head. Facing him, Y picks him up: throw him, or let go (Up: throw him
    up, Down: set him down). The one carried jumps to wriggle free.
  - Double Items (off by default): a block's mushroom, flower, feather, star,
    1-up or Yoshi egg comes out a second time once the first is taken, one
    for each brother. A midway gate makes both brothers big.

All-Stars Luigi (Options > Gameplay): Luigi with his own sprites from Super
Mario All-Stars + Super Mario World instead of a green Mario. It needs the
"Super Mario World Separated Player Sprites" patch (SMW Central, the "Fixed
Yoshi arms" version) as a .bps file in a "patches" folder next to the exe (on
other systems, in the folder its files are kept in, beside "msu" below); it is
applied as the game starts and your ROM file is never changed.


=====================================================================
 WIDESCREEN
=====================================================================

The game can fill a 16:9, 16:10 or 21:9 screen with real game content, not
stretched (Menu > Options > Display > Aspect Ratio; "Auto" fills your
display). The status bar moves to the screen edges.

  Widescreen Enemies: "Active In Full View" (enemies come in from the edges of
  the wide picture and are active across it) or "Original Timing" (enemies
  behave exactly as in the 4:3 original).
  4:3 Autoscroll (Options > Gameplay, off by default): in levels that scroll
  by themselves the player can't run ahead past the original screen's right
  edge, so timed hazards meet him where they were made to.

Some full-screen scenes (boss rooms, some rooms) stay 4:3 or are shown
centred, as they were designed as a single screen.


=====================================================================
 MENU & OPTIONS (highlights)
=====================================================================

  Save states    9 slots (choose the slot in the menu); F5 saves to it, F8
                 loads it.
  Rewind         hold Backspace / LT to go back about the last minute of play.
  Level Select   any level, played from your file's world map.
  Cheats         infinite lives, power-ups, invincibility and more.
  Music Player   the game's songs (and a music pack's).
  Display        window / borderless / fullscreen, window size, aspect ratio,
                 scaling, VSync (turn it off for G-SYNC / FreeSync), black
                 frame insertion, high frame rate (Windows, 100 Hz+ displays).
  Graphics       filters (sharp bilinear, CRT scanlines, aperture grille, LCD
                 grid, ...), screen curvature, sprite-limit removal, and
                 Slang Shader (Windows and Mac): RetroArch slang presets from
                 the "shaders" folder (seven CRT presets included; on Windows
                 it needs librashader.dll).
  Colour         colour profiles, brightness, contrast, gamma, colour-vision
                 assist.
  Launcher       Game Covers / Custom Background: your own pictures (PNG or
                 JPG) in the covers folder (Open Covers Folder), named smw
                 (the card) and background.
  Menu Style     Storybook, Retro, Themed Dark or Classic.
  Controls       bindings for both players, Select Button, Menu Buttons.
  Audio          volume, Music Volume and Sound Effects Volume, latency, and
                 Music Pack (custom soundtracks, below).
  Updates        "Check for Updates" (on by default): once a day the launcher
                 looks up the latest release on GitHub (nothing about you or
                 your game is sent) and shows a badge when there's a newer
                 one. "Check Now" looks straight away.


=====================================================================
 CUSTOM SOUNDTRACKS (MSU-1)
=====================================================================

MSU-1 music packs replace the music with CD-quality tracks. None are
included. A pack is an MSU-1 patch for Super Mario World (USA) (.bps or .ips)
and its music tracks (files named like smw_msu1-1.pcm, smw_msu1-2.pcm, ...).

Put each pack in its own folder inside the "msu" folder:

  Windows:    the "msu" folder next to SuperMarioWorld.exe
              (Menu > Options > Audio > Open MSU-1 Folder opens it)
  Steam Deck: ~/.local/share/SuperMarioWorld/msu
  Mac:        ~/Library/Application Support/SuperMarioWorld/msu
              (Menu > Options > Audio > Open MSU-1 Folder opens it)
  Android:    Android/data/com.darhkfox.marioworld/files/msu
              (copy it in from a PC over USB)

Then choose it under Options > Audio > Music Pack. Don't patch your ROM
yourself: the patch is applied as the game starts. Tracks a pack doesn't have
play the game's own music, and the Music Player plays the pack's songs too.
Save states remember the track playing: load them with the same pack chosen.


=====================================================================
 ACHIEVEMENTS
=====================================================================

27 achievements (Menu > Achievements): the Koopalings and Bowser, the switch
palaces, Star World and the Special Zone, secret exits, Yoshis of every
colour and some fun ones. None are hidden.

Fair play: while achievements are on, cheats, level select, fast forward and
rewind are switched off. Turn achievements off under Options to use them.
A run counts when the game is started from the launcher or with Reset Game.


=====================================================================
 TROUBLESHOOTING
=====================================================================

"ROM not found"
    Windows: put the .sfc file next to SuperMarioWorld.exe. Steam Deck, Mac
    and Android: click or tap the card and pick it. The name doesn't matter;
    the contents do.

Controller not working
    Menu > Options > Controls: check which controller each player uses and
    rebind if needed.

Uneven scrolling / tearing
    Turn VSync on (or off on a G-SYNC / FreeSync display). Fullscreen usually
    gives the smoothest result.

Reset all settings
    Close the game and delete smw_port.ini (achievements and saves are kept).
    Android: Settings > Apps > Mario World > Clear storage resets everything,
    saves included.


=====================================================================
 CREDITS & LICENCES
=====================================================================

Super Mario World Port (from the Super Mario All-Stars Port)
  YouTube   youtube.com/adhgaming
  Reddit    u/Darhkwing
  GitHub    github.com/Darhkfox
  X         x.com/ADH_Gaming
  Patreon   patreon.com/c/TeamRedTail
  The macOS version is by peiikai (github.com/peiikai).

Third-party components:
  SDL2 (Android, Linux and Mac builds) - Sam Lantinga and contributors, zlib
    licence.
  DejaVu Sans font (Linux build) - DejaVu fonts team, Bitstream Vera licence.
  Luckiest Guy font - Astigmatic, Apache License 2.0.
  stb_image (reading your cover pictures) - Sean Barrett, public domain / MIT.
  Super Mario World Separated Player Sprites (optional, not included) -
    Bensalot, DiscoTheBat and Smallhacker; Luigi's All-Stars sprites ripped
    by Andyana Jonseph and Devazure (SMW Central).
  librashader (slang shaders) - Mozilla Public License 2.0
    (librashader-LICENSE.md; source: github.com/SnowflakePowered/librashader).
  Included slang shader presets, unmodified from the libretro slang-shaders
    collection (github.com/libretro/slang-shaders):
      CRT Lottes - Timothy Lottes, public domain.
      CRT Geom - cgwg, Themaister and DOLLS, GPL v2 or later.
      CRT Royale - TroggleMonkey, GPL v2 or later (helpers MIT).
      CRT Easymode, CRT Aperture - EasyMode, GPL.
      zfast CRT - Greg Hogan (SoltanGris42), GPL v2 or later.
      CRT Pi - davej, GPL v2 or later.
    See shaders\README.txt and shaders\LICENSE-GPL-2.0.txt. Each shader file
    keeps its own copyright and licence notice.

Super Mario World and all related characters and names are property of
Nintendo. This project contains no Nintendo code or data.
