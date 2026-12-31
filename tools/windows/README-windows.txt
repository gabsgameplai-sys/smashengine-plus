smashengine for Windows (x64)
=============================

Personal build of the smashengine frontend. Windows 10 or 11, 64-bit, a GPU with Vulkan, Direct3D 12
or OpenGL 3.3.

Files
-----
  smashengine.exe   the app (SDL3; SDL_GPU on Vulkan or Direct3D 12, else OpenGL 3.3); logs go to
                    its console window
  SDL3.dll          SDL 3 with libusb built in (GameCube controller adapter)
  av*.dll, sw*.dll  FFmpeg 9.0.2 (LGPL 2.1+, ffmpeg.org; dav1d inside, BSD), decoding only: theme videos
  ultx.exe          Ultimate's data.arc reader; the app runs it (or set ULTX to another copy)
  portraitbake.exe  renders the select screen's portraits into the import cache ("Portraits")
                    (libopus 1.5.2 inside smashengine.exe, BSD, opus-codec.org: Ultimate's songs)
  data\             fighters.toml; must stay next to smashengine.exe
  smpeer.exe        (developer builds only) headless netplay peer (the real session, with a scripted player)
  sessionpeer.exe   (developer builds only) headless netplay peer over the mock sim (transport checks)
  smcache.exe       the import cache tool: prewarm, stats, clear

First run: Windows SmartScreen may say "Windows protected your PC" because the exe is unsigned.
Click "More info", then "Run anyway". Nothing is installed; delete the folder to remove it.

Night pack
----------
Night mode (the NIGHT button on HOME, the night-only themes, the night menu songs and victory
screen) is a separate download, smashengine-night-pack-<version>.zip. Unzip it and put its
data_night folder in this folder, beside data\ (next to smashengine.exe); the game finds it
the next time it starts. Use the pack released with your version. On macOS the folder goes
inside the app (smashengine.app/Contents/Resources, beside data); on Linux beside data.
Without it the game runs in day mode only. In a LAN room, if anyone in the room has no night
pack, the room stays in day mode until they leave.

Game data
---------
Nothing is bundled. Each game is imported from your own dumps, named by a flag or an
environment variable (flags win):

  SSB64      --rom PATH          or SSB64_ROM   (US 1.0 .z64)
  Melee      --iso PATH          or MELEE_ISO   (NTSC 1.02 .iso)
  Brawl      --brawl-iso PATH    or BRAWL_ISO   (the extracted NTSC rev 2 game folder: sys/ and files/)
  Smash 4    --sm4sh-wua PATH    or SM4SH_WUA   (Cemu .wua, or a folder of titles)
  Ultimate   --ult-arc PATH      or ULT_ARC     (data.arc from the 13.0.x romfs)

--games ssb64,melee,... limits which games are opened (default: all that open).

Example (a .bat next to the exe):
  set SSB64_ROM=D:\games\smash_64.z64
  set MELEE_ISO=D:\games\melee_usa.iso
  smashengine.exe

Graphics
--------
The app draws with SDL_GPU: Vulkan first, Direct3D 12 when Vulkan can't start (its shaders are
compiled by Windows' own d3dcompiler_47.dll), and OpenGL 3.3 when neither can. The log's "gfx:"
line says which one it chose and why. To choose yourself (in a .bat before smashengine.exe):
  set SM_GPU_DRIVER=vulkan        or direct3d12: only that SDL_GPU driver
  set SM_GFX=gl                   OpenGL (older drivers; a few effects of the select screen are
                                  simpler there)
The first match of each game builds its shaders (a few seconds, once); they are kept in the
import cache.
If the graphics driver stops responding (Windows: "Display driver ... stopped responding"), the
app stops drawing at once, quits, and from then on starts with OpenGL on that graphics card and
driver version. Updating the driver tries SDL_GPU again; so does set SM_GFX=gpu.

Import cache
------------
Imported models, art and tables are kept in %LOCALAPPDATA%\smashengine\cache.
Use --cache-dir DIR or SM_CACHE_DIR=DIR to put it elsewhere (e.g. a fast drive), --no-cache to
bypass it. smcache.exe stats / clear manage it. Settings live in
%APPDATA%\smashengine\frontend\.
In the app, SETTINGS > FOLDERS > STORAGE shows where the cache is (OPEN FOLDER), how much space it
uses per game (portraits, game data, Ultimate's extracted files) and lets you make parts of it
again: RE-RENDER a game's portraits, CLEAR a game's imported data (made again when next needed)
and PRUNE old copies. Its PORTRAIT SIZE is LARGE (1152, the default) or MEDIUM (768: about half
the space, a little softer up close); a change re-renders in the background while the old
portraits stay on the select screen. Nothing there touches your game files, settings,
recordings or themes.

Portraits
---------
The select screen's fighter portraits are rendered from your games' own models once, ahead of
play, by portraitbake.exe (beside the app). Until then the cells show the games' own art or
nothing. With the same game variables set as for the app (above), from a command prompt in
this folder:
  portraitbake.exe --out %TEMP%\portraitbake --all
It bakes every fighter and costume of every game it finds into the import cache (about 1 MB
each, 1.5 GB for all five games; 15-20 minutes) and skips what is baked already. Run it again
after a new build if the select screen shows cells "without a bake" in its log.
Ultimate's fighters are extracted into the cache on the way (another 6-7 GB under
cache\ultimate\arc\fighter). Leave 9 GB free on the cache's drive, or bake one game at a time
(--games ultimate) and delete cache\ultimate\arc\fighter afterwards: the app extracts what a
match needs again.

GameCube controller adapter
---------------------------
The adapter (WUP-028, and third-party copies in Wii U mode) is read through libusb, which on
Windows needs the WinUSB driver on the adapter, exactly as Dolphin needs it:

  1. Download Zadig from https://zadig.akeo.ie and run it.
  2. Options > List All Devices.
  3. Pick "WUP-028" (USB ID 057E 0337). If it isn't listed, replug the adapter (both USB plugs
     for rumble; the black one carries the data) and make sure the switch is on "Wii U".
  4. Driver: WinUSB. Click "Replace Driver" (or "Install Driver").
  5. Restart smashengine.exe; the four ports appear as controllers.

If Dolphin already reads your adapter on this PC, the driver is in place already.
The driver change only affects the adapter. To undo it, uninstall the device in Device Manager
with "Delete the driver software" checked. Other controllers (Xbox, DualSense, Switch Pro, 8BitDo)
need nothing.

Only one program can read the adapter at a time: close Dolphin, Cemu or any other emulator, and
Steam (or turn off its "GameCube Configuration Support"), before starting smashengine.exe.

Controller trouble: the input log
---------------------------------
Some games read a button as more than its name, as they do on the console: Brawl, Smash 4 and
Ultimate read Z as shield + grab (holding Z shields; in the air Z can air-dodge), Melee reads Z
as a light L/R press + A, and SSB64 reads L and R as the N64's Z (its shield) and Z as the
N64's R (its grab). If a button still does something it shouldn't (Z read as L or R, L or R
read as Z, a trigger that shields by itself), make an input log and send it:

  1. Close the app. From a command prompt in this folder:
       smashengine.exe --input-log
     (or put "set SM_INPUT_LOG=1" before smashengine.exe in your .bat)
  2. In the menu (Esc), click the controller's tile at the bottom left: its DEVICE page shows the
     adapter port's RAW, ORIGIN and BYTES lines and a LIVE panel. Press Z, L and R there, one at
     a time, and note which boxes light.
  3. Start a match in the game where it goes wrong. Press, one at a time with a second between
     them: Z, L (half way, then all the way to the click), R (the same), A, B, X, Y, START.
     Then play until the problem happens and note the game and roughly when.
  4. Open the menu (Esc, or L/R + START held) and pick SEND REPORT, SAVE, and send the zip.
     It holds this run's log with every line the input log wrote.

Say with it: Windows version; the adapter (Nintendo's own, Mayflash or another make) and where
its switch is (Wii U or PC); whether its second (grey) USB plug is in; the controller (Nintendo
wired, WaveBird, or another make) and which port it is in; and whether Dolphin or Steam was
running. The log has no personal data: what each controller sends, the adapter's raw bytes and
what each fighter's game read.

Netplay
-------
HOME > PLAY LAN: HOST A ROOM makes this PC the room and shows the addresses to share;
JOIN A ROOM takes the host's address. Friends elsewhere need a VPN (Hamachi, Tailscale,
ZeroTier, Radmin, ...) or a forwarded UDP port on the host's router: ONLINE.md beside this
file ("Playing online") has the steps.
  host:   smashengine.exe --host-room [PORT] [--password PW]
  join:   smashengine.exe --join - --relay HOST[:PORT] [--password PW]
Every player needs their own copy of the games they play: nothing is sent between players, and
a game one of you lacks is not offered in the room. Hosting needs Windows Firewall to allow
smashengine.exe (it asks the first time).

When something goes wrong
-------------------------
Open the menu (Esc, or L/R + START held on a controller) and pick SEND REPORT. It packs this
computer's last logs, the last netplay matches' recordings and any desync dump into one zip.
SAVE keeps it on this PC and OPEN FOLDER shows it, to send by hand: nothing is uploaded.
smashengine.exe --send-report does the same from a command prompt.

Each run writes a log in %LOCALAPPDATA%\smashengine\logs (the last 20 are kept, with the
recordings and desync dumps beside them). Your folders, game files and keys are not in them:
the logs say <home>, <rom:melee> and so on instead. If the upload fails, the zip is kept in
%LOCALAPPDATA%\smashengine\logs\reports and the page says where: send it by hand.

The menu's top right corner shows the build (BUILD 45 ...). If joining a room says your build
is older than the host's, download the latest zip again.

Options: smashengine.exe --help lists them all.

Credits and third-party data
----------------------------
Super Smash Bros. Ultimate's file and constant names come from community projects, shipped in
data\ with their own notes (data\ultimate_labels\README.md, data\ParamLabels.LICENSE):
- Hashes: ultimate-research/archive-hashes (https://github.com/ultimate-research/archive-hashes),
  the names of the game archive's files, collected by the ultimate-research community.
- lua_const.rs: ultimate-research/skyline-smash (MIT).
- ParamLabels.csv: ultimate-research/param-labels (MIT).
The fonts in data\fonts are under the SIL Open Font License (their OFL files are beside them).
