# PC port

The PC port builds the decompiled game as a native 64-bit program for
Linux, Windows, macOS, and Android. The game's code in `src/` compiles as
it is, with the few changes that a 64-bit, little-endian host needs. This
folder holds everything else that the program needs:

- The port's own versions of the libraries that the N64 build links:
  libultra, NuSystem, libmus, and KMC's C library.
- A renderer that interprets the game's display lists and draws them with
  SDL_GPU.
- The platform layer: the window, input, audio, saves, and settings.

The program reads every model, texture, sound, and song from your ROM when
it starts.

## Build the port

Your system's [build guide](../docs/decompilation.md#get-started) lists the packages
that the port needs and builds the default preset. In short, on Linux:

```sh
cmake --workflow --preset linux
build/pc/linux/port/src/mariogolf64 baserom.us.z64
```

The build needs nothing from the ROM: even the few textures that the game
keeps in arrays in its code are read from the ROM when the program starts.
The build needs CMake 3.30 or later and Python 3.10 or later. It
downloads SDL and builds it with the game, so that SDL supports a Wii U
GameCube controller adapter through libusb. To build against an installed
SDL 3.4 or later instead, configure with `-DMG64_USE_SYSTEM_SDL=ON`.

The game's code defines some 60 routines inside other routines, a GNU C
extension that Clang lacks. For Clang, the build compiles a copy of each
source with those routines moved out to file scope.

### Presets

Each preset builds into `build/pc/PRESET`. To list the presets for your
system, run `cmake --list-presets`.

| Preset                 | What it builds                                                     |
|------------------------|--------------------------------------------------------------------|
| `linux`                | Linux, with the default C compiler                                 |
| `linux-clang`          | Linux, with Clang                                                  |
| `linux-sanitize`       | A Linux debug build, with AddressSanitizer and UBSan               |
| `linux-clang-sanitize` | The same, with Clang, without KMC GCC's meanings, and with fuzzing |
| `linux-clang-tysan`    | An optimized Clang 23 build, with TypeSanitizer                    |
| `linux-clang-tsan`     | An optimized Clang build, with ThreadSanitizer                     |
| `windows-mingw`        | 64-bit Windows, cross-compiled with MinGW-w64                      |
| `macos`                | macOS, with Apple's Clang                                          |
| `macos-sanitize`       | A macOS debug build, with AddressSanitizer and UBSan               |
| `android-arm64`        | 64-bit Arm Android, cross-compiled with the Android NDK            |

`cmake --workflow --preset PRESET` configures, builds, and runs the tests
in one step, for every preset but `android-arm64`, which has no tests. To configure and build without the tests, run
`cmake --preset PRESET` and then `cmake --build --preset PRESET`.

### Build for Windows

The `windows-mingw` preset cross-compiles the Windows build on Linux. Its
`.exe` needs only Windows' own DLLs: MinGW's runtimes are linked into it.
It opens no console window; started from a console, it writes its log
there. To pack the zip that players unzip and play from, with the readme
from `package/windows/`:

```sh
cmake --build --preset windows-mingw --target mg64_windows_zip
```

The zip is `build/pc/windows-mingw/mariogolf64-windows.zip`.

To publish it, push a tag that starts with `v`. The Release workflow then
builds the zip and attaches it to a GitHub release of that name. A tag
with a hyphen, such as `v0.2.0-test1`, makes a prerelease:

```sh
git tag v0.1.0
git push origin v0.1.0
```

### Build for Android

The `android-arm64` preset builds the app for 64-bit Arm devices with
Android 10 or later, the first version that requires Vulkan.

1.  Install the [Android SDK](https://developer.android.com/studio) with
    an NDK, and a Java Development Kit, version 17 to 23.
1.  Set `ANDROID_NDK_HOME` to the NDK's folder, such as:

    ```sh
    export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/30.0.16248370"
    ```

1.  Configure the preset, with `MG64_JAVA_HOME` set to the Java that Gradle
    runs on. It defaults to `JAVA_HOME`.

    ```sh
    cmake --preset android-arm64 -DMG64_JAVA_HOME=/usr/lib/jvm/java-21-openjdk-amd64
    ```

1.  Build the app, and install it on a device:

    ```sh
    cmake --build --preset android-arm64 --target mg64_apk
    adb install build/pc/android-arm64/port/android/gradle/app/outputs/apk/debug/app-debug.apk
    ```

`mg64_apk` packs the program into a debug APK with Gradle, using SDL's own
Android project and Java sources. Gradle downloads its Android plugin on
its first run.

When the app first starts, it asks for the ROM with the system's file
picker, and keeps a copy among its own files. To copy the ROM to a debug
build without the picker:

```sh
adb push baserom.us.z64 /data/local/tmp/
adb shell run-as org.mariogolf64 sh -c "'mkdir -p files && cp /data/local/tmp/baserom.us.z64 files/'"
adb shell rm /data/local/tmp/baserom.us.z64
```

## Run the game

```sh
mariogolf64 [OPTIONS] [ROM]
```

The program opens on its main menu, before the game starts: Single player
starts the game, Multiplayer hosts or joins an online game (see below),
Settings opens the settings menu, and Quit quits. Once the game runs, the
settings menu (F1, or Back and Start together) can quit the game, or quit
to the main menu, which starts the program again. The main menu doesn't
show when the command line says what to play: online, from an input
script, headless, or for a set count of frames or a screenshot.

If you don't name a ROM, the program plays the one that the `rom` setting
names. Without one, it looks for `baserom.us.z64` beside itself, then in
the current folder, and then in your data folder. If it
finds none, it asks for the ROM with the system's file dialog, and keeps a
copy in your data folder for the next start. The ROM can be in any byte
order: `.z64`, `.v64`, or `.n64`.

Your data folder holds your save, your settings, and the log of the last
two runs in a window, `mariogolf64.log` and `mariogolf64.previous.log`,
which are what to send with a report:

| System  | Data folder                                              |
|---------|----------------------------------------------------------|
| Linux   | `~/.local/share/mariogolf64/mariogolf64/`                |
| Windows | `%APPDATA%\mariogolf64\mariogolf64\`                     |
| macOS   | `~/Library/Application Support/mariogolf64/mariogolf64/` |

### Settings

The game keeps its settings in `config.ini` in your data folder, and
writes the file, with a comment on each setting, when there is none. The
settings include the ROM to play, the resolution or scale to draw at (by
default, the display's height, so 1080p, 1440p and 4K displays each draw
natively), the screen's shape (4:3 by default, or wider to show more
of the 3D view to each side), full screen, the present mode
(`mailbox`, `vsync`, or `immediate`), anti-aliasing (`off`, `2x`, `4x`,
or `8x` samples a pixel; `4x` by default, and `off` on Android), how the
screen fits the window (`aspect`, the default, keeps the N64's 4:3 shape;
`integer` shows it at a whole multiple of 320 by 240, so that its pixels
are even; `stretch` fills the window), the window's size and place, the grain over the ground (`original`, as
the N64 drew it, which a high resolution shows coarse; `fine`, at a
quarter of its size; or `off`), whether
to pause when another window has the focus, the volume, and the keys and
gamepad controls for each N64 control.

If a line has a problem, the game logs the line's number and ignores it.
When the game ends, it saves the window's size and place in the file,
unless the file has a problem. This rewrites the file, so comments of your
own are lost.

Options on the command line take precedence over the file:

| Option                | Effect                                                                                                 |
|-----------------------|--------------------------------------------------------------------------------------------------------|
| `--scale N`           | Draws at N times the N64's 320 by 240 pixels, from 1 to 8.                                             |
| `--resolution HEIGHT` | Draws HEIGHT pixels high, from 240 to 4320, such as 1080, 1440 or 2160, at the N64's 4:3.              |
| `--frame-rate N`      | Draws N frames a second, up to 360, or 0 for the display's refresh rate; 30 draws only the game's own frames. The game plays at its own pace either way. |
| `--aspect SHAPE`      | Draws the screen 4:3, 16:10, 16:9 or 21:9 wide, or `auto` for the display's shape. A wider screen shows more of the 3D view to each side, with the round's HUD at its edges; menus stay 4:3. |
| `--fullscreen`        | Starts in full screen.                                                                                 |
| `--config PATH`       | Reads and writes the settings in another file.                                                         |
| `--save PATH`         | Uses another save file.                                                                                |
| `--headless`          | Runs without a window. It reads no settings without `--config`.                                        |
| `--record PATH`       | Records the first controller's input. See [Record and replay a session](#record-and-replay-a-session). |
| `--input-script PATH` | Plays a recording into the first controller.                                                           |
| `--frames N`          | Ends the run after N video retraces.                                                                   |
| `--game-frames N`     | Ends the run at game frame N.                                                                          |
| `--screenshot PATH`   | Saves the last frame as a PNG image.                                                                   |
| `--render-screenshot PATH` | Saves the last frame as a PNG image at the resolution that the renderer drew it.                  |
| `--screenshot-tween N` | With `--render-screenshot`, saves the Nth frame drawn between the last frame and the one before, with `--frame-rate` above 30. |
| `--menu-screenshot PATH` | With `--headless`, draws the settings menu's Controls page offscreen, saves it as a 1920 by 1080 PNG image, and quits. |
| `--menu-state STATE`  | With `--menu-screenshot`, shows the page `testing`, `binding` (waiting for A's binding), or with the `keyboard` picked. |
| `--gpu-debug`         | Turns on SDL_GPU's debug mode, with the driver's validation.                                           |
| `--version`           | Prints the version and the git revision that the program was built from, and exits.                    |

An option that the program doesn't know makes it print the list of
options and exit.

### Enhancements and cheats

The settings menu's **Enhancements** tab changes how the game plays, and
keeps each choice in the `[enhancements]` settings:

- **Always night**: every hole in the night's colors, as a sudden
  death's, from the next hole.
- **Clear skies**: no wind and no rain, from the next hole.
- **Easy shot**: the swing's last press, its impact, makes itself on the
  mark, whatever you press; the power press is still yours.
- **Tap-in**: with the putter, within 5 feet of the cup, the press that
  starts the swing takes the stroke, and the ball drops in. It counts as a
  stroke and a putt, as any putt. A best shot's replay repeats it: the record marks
  it with a power frame that the game never writes, -1.
- **Skip the ball's flight**: A, as the ball flies or rolls, steps it on
  at once to where it stops, through the same physics, then shows where it
  came to rest. Near the cup, within 10 feet, it plays on as usual, so a
  ball holing, or just missing, shows. Online, any player's A skips for
  everyone.

They change the hole's conditions after the game has drawn its random
wind and rain, so the game takes the same random numbers either way; with
them all off, it plays exactly as before. Online, every player plays by
the host's, which the host sends as the game starts, and the tab is locked.
A recording plays back the same only with the same enhancements on.

The Game Boy Color version's golfers, Kid, Sherry, Azalea and Joe, are on
the character select, in the row that the N64 kept for characters brought
over from it, with stats of the port's: Kid an all-rounder, Sherry for
control, Azalea for finesse, and Joe, left-handed, for power. Their clubs
follow similar N64 golfers', scaled to each one's drive, and the game
builds them, as for a character brought over, with its test shots. No
Game Boy is needed; online, every player has the host's, which the host
sends before the game starts. `gbc_golfers = false`, in `[enhancements]`,
leaves them out, as the tests' recordings need.

The main menu's **Character creator** edits them, a tab for each slot,
with an explanation over each setting:

- **Name**, up to 10 letters; **Body**, Kid, Sherry, Azalea or Joe, which
  changes only their looks; and **Left-handed**, which mirrors every curve.
- **Clubs like**: which N64 golfer's 13 clubs theirs copy, stretched or
  shrunk to the **Drive**, from 150 to 400 yards, the game's limit; the
  wedges scale by half as much, and the putter not at all.
- **Launch**, -5 to 5 degrees on every club: each still goes as far, but
  higher shots land steeper and roll less, and catch more wind.
- **Spin**: how every shot bends, a draw above 0 and a fade below; the club
  aims so that the ball still lands on the line. It also sets the Draw /
  Fade meter on the character select, which nothing else reads.
- **Rough and sand**: how little a bad lie costs in power and accuracy.
- **Mishit resistance**: how little a late or early impact press sends the
  ball off line, which also scales the curve from setting the impact point
  left or right.
- **Reset to default** puts the slot's golfer back as the port made them. Leaving the page keeps them, in `[golfer1]` to `[golfer4]`, and
they play from the next game's start.

The **Cheats** tab's **Unlock everything** unlocks every character and
course in the save, Mario's Star too, with the Ring Shot stars and birdie
badges that go with them, as the game's own unlock code does, and the
course points that Mario's Star needs, which that code doesn't grant. It
asks first, can't be undone, works once the game is running, and not
online; once the save has everything it grants, it's greyed out. The Game Boy Color characters will come with the character
creator.

### Change the controls

Settings, Controls shows one controller at a time, the keyboard or a pad,
which you pick at the top. Its picture lights up as you press. Click a
button on the picture, then press the key, or the pad's button or push of a
stick or trigger, that you want for it: that takes the place of its binding
from that keyboard or pad, and comes off any other button that had it.
Bind all asks for each control in turn, and Defaults puts every binding
back. Test hands the controller to the picture alone, so you can try it
without moving the menu; hold Start, or press Escape, to stop. The pads
share their bindings; the keyboard has its own. All bindings, at the
bottom, lists every control, where Add gives one more binding, from any
keyboard or pad, up to four, and Clear takes them all off.

Profiles keep the bindings and the stick settings under a name, to load
again: type a name and Save, or pick one to Load or Delete. Each is a file
of `config.ini`'s `[controls]` section in a `controls` folder beside it.

### Play with the keyboard and mouse

The keyboard plays player 1: by default X is A, C is B, Z is Z, Return is
Start, Q and W are L and R, I, J, K and L the C buttons, T, F, G and H the
D-pad, and the arrow keys the stick, which tilts all the way. Hold Left
Shift, the slow stick, and the stick tilts only part of the way, 40% by
default, for slower aiming and camera moves; the D-pad aims finely too.
The mouse plays player 1 as well: left click is A and right click B, and
its other buttons and its wheel can be bound like keys. While you aim a
shot, the mouse aims too: moving it left and right turns the aim, a tenth
of a degree a pixel by default, and the pointer hides until the aim is
done, or a menu opens. Its wheel moves the camera: up, as C Up and C Right
together, forward and up to look down on where the shot lands; down, as C
Down and C Left, back the same way. While you aim, each notch holds them
for 4 of the game's frames, so the camera glides as far as you scroll. With Keyboard picked on the Controls page, the
Keyboard and mouse section changes the slow stick's key and tilt, the
mouse's aiming and its speed, and how far each notch of the wheel moves
the camera.

### Tune the stick

With a pad picked, the page has its stick's settings, its own: the dead
zone; the sensitivity, how far you push for a full tilt (less for a worn
stick or an adapter that doesn't reach its edge); and the range, the
game's stick at full tilt, 80 like a real N64 controller's. 1:1 instead
passes an N64 adapter's own stick values straight through: each axis whole
to 80, as adapters such as raphnet's scale it, without a dead zone or other
shaping. The circle beside them shows the game's stick, with the dead zone
as a red ring; test the stick there with Test, and change the settings with
the mouse meanwhile. Each pad's settings go in a `[stick1]` to `[stick8]`
section of `config.ini`, by its GUID.

### Set up a controller

Controllers that SDL knows, such as Xbox, PlayStation and Switch pads,
play at once, and so do raphnet's N64 and GC/N64 USB adapters, which the
game lays out like an N64 controller. Any other, such as an N64 adapter
that shows up as a plain DirectInput or HID joystick, is listed under
Settings, Controls as not set up. Its Set up button asks you to press each
N64 control on it in turn, or Skip one it hasn't got, and from then on it
plays like any other controller, by the bindings.

Layouts are saved in `gamecontrollerdb.txt`, beside `config.ini`, in SDL's
own format, so lines from SDL's community database work there too. A
layout renames a controller's buttons, so a controller with one of its own
shows Forget its layout, which takes it out again from the next start.
Each controller that the game finds, and each layout that a setup makes,
is in the log: when a controller won't play, send `mariogolf64.log`.

### Read an N64 controller directly through a raphnet adapter

With a raphnet N64 or GC/N64 USB adapter, the game can read the N64
controller through the adapter itself, as raphnetraw does for emulators:
the buttons and the stick come exactly as a real N64 gets them, with the
stick's whole throw, rather than as the adapter's joystick. Under
Settings, Controls, pick the adapter at the top, then turn on "Read
directly" in its stick settings. The page says whether its
controller answers; if the adapter can't be read that way, its joystick
plays as before, and `mariogolf64.log` says why.

Read that way, an N64 Transfer Pak in the controller works too, as on the
N64: with a Mario Golf Game Boy Color cartridge in it, the game offers to
bring your Game Boy golfers over when it starts, and its Transmit screen
(hold A, L and R as you choose the menus on the title screen) brings them
over and sends experience back. The game writes to the cartridge's save as
the N64 did, so before it first does, it copies the cartridge's save to
`gameboy-save-backup-` and the date and time `.sav`, beside the game's
save; if it can't make the copy, it writes nothing. A golfer brought over
lasts until the game closes, as on the N64. Online, and while an input
script plays, no Transfer Pak is ever found, so that every player's game
stays the same.

On Linux, give your user access to the adapter with a udev rule, such as
`/etc/udev/rules.d/51-raphnet.rules`, with these lines, then reconnect it:

```text
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="289b", TAG+="uaccess"
SUBSYSTEM=="usb", ATTRS{idVendor}=="289b", TAG+="uaccess"
```

### Use a GameCube controller adapter on Linux

To use a Wii U GameCube controller adapter on Linux, give your user access
to its USB device. Create a udev rule, such as
`/etc/udev/rules.d/51-gamecube-adapter.rules`, with this line:

```text
SUBSYSTEM=="usb", ATTRS{idVendor}=="057e", ATTRS{idProduct}=="0337", TAG+="uaccess"
```

Then reconnect the adapter.

### Play online (early test)

Online play is being built. Everyone starts the game from boot together.
The game doesn't pause when its window loses the focus. The settings menu
opens over the game, which goes on, and the player's controller sends
nothing while it's open; settings that would change the game's play are
locked. Its Leave game and Quit end the game for everyone, so they ask
first. Once an online game ends, by a player leaving, the relay going, or
the games going out of step, each window says why and goes back to the
main menu.

Players meet in one of two ways. Through a relay server, which
[`relay/README.md`](relay/README.md) sets up, the host makes a room and
the others join it by its code, and nobody forwards a port. Or straight
between games, where the host's UDP port can be reached, as on one
machine, a local network, or a forwarded port.

#### From the main menu

Multiplayer opens a page to host or join, which keeps what you type in
the `[online]` settings for next time:

- **Relay server**: the relay's `name` or `name:port`, at port 27064
  unless it says another, as a relay that you run yourself listens on by
  default; empty for the one
  that the build was configured with, `-DMG64_DEFAULT_RELAY=RELAY[:PORT]`,
  `relay.norlandit.ca` unless configured otherwise, which the field
  suggests.
- **Host a game** makes a room on the relay and opens the lobby, which
  shows the room's code, with **Copy**, and who has joined. The host
  chooses **Start the game** once at least one other player is there; up
  to 4 play.
- **Your name** is what the others see in the lobby and in the game's
  messages: up to 16 letters, digits and punctuation. Empty, you're your
  player number. `--name NAME` gives it on the command line. A name that
  another player in the lobby has already, whatever its letters' case,
  gets a number: a second Mario is "Mario 2".
- **Room code** and **Join a game** join a room; **Paste** takes a code
  from the clipboard. The lobby shows who's there until the host starts.
- The lobby shows each player's ping, their round trip to the relay or
  the host, and the input delay that the game would start with.
- **Advanced** sets the input delay, for a host: chosen from the pings as
  the game starts, by default, or a set number of frames. It also plays
  without the relay: **Host on this port**, 27064 by default, or the
  host's address, as `address` or `address:port`, and **Join at this
  address**.

Once the host starts, every game goes past the opening, the title and the
player count to the character select, with every player in the session,
where each picks their character on their own controller. B there goes
back to the player count, to continue a saved game, for one.

If the game can't host or join, the page says why. **Cancel** or
**Leave**, or Escape or B, leaves the lobby.

When an online game through the relay ends, as when a player leaves or
drops, or the games go out of step, everyone else's game comes back to
the same room's lobby by itself, saying why, and the host starts the next
game when ready, with the same code. A player who drops can join again by
it. The relay keeps the room for a minute: the host's place is kept for
the host for 20 seconds, and if the host doesn't come back, or left, the
first game back takes its place. Leave game goes to the main menu instead,
and its player can come back by the code. A game straight between players
goes back to the main menu.

#### From the command line

Online options skip the main menu, for scripts and tests; the host starts
the game once the number of players it waits for have joined. Host a room
for 2 players:

```sh
build/pc/linux/port/src/mariogolf64 --host-room --players 2 --relay RELAY[:PORT] baserom.us.z64
```

The room's code, 5 letters, shows in the log and the window's title, and
goes to the clipboard. Join the room, with the code in capitals or not:

```sh
build/pc/linux/port/src/mariogolf64 --join-room CODE --relay RELAY[:PORT] baserom.us.z64
```

A build with a default relay needs no `--relay`. Or, straight between
games, host on port 27064 unless you give another:

```sh
build/pc/linux/port/src/mariogolf64 --host 27064 --players 2 baserom.us.z64
```

And join it:

```sh
build/pc/linux/port/src/mariogolf64 --join HOST[:PORT] baserom.us.z64
```

#### Playing

Each player plays with their first controller, or the keyboard, which
plays the port of their player number. Each controller reaches the game
the input delay after it's read, so that it has time to reach the other
players; the host sets it for everyone. From the Multiplayer page, it's
chosen from the players' pings by default: enough frames for the slowest
trip between two players, and one more, from 2 to 10. `--input-delay N`
sets it, 3 frames (a tenth of a second) by default, and `--input-delay
auto` chooses it as the menu does.

In golf mode, which the host chooses under Advanced, on by default, or
turns off with `--golf-mode off`, the player taking their turn on a hole
has no input delay, for the power meter's timing, and the others, who
only watch, twice the session's, at least 4 frames: enough that the
player taking the turn never waits for them. Each game tells whose turn
it is from its own state, the same as everyone's, and chooses only its
own delay, so nothing more is sent. The watchers' games play the turn a
trip behind, and pause for about a round trip as the turn passes to
another player. In the menus, between holes and on a computer's turn,
everyone has the session's delay. The log tells, for each stretch of
turns, how long the game waited for the others.

Each game waits for every player's
controller before it plays a frame. After a second's wait, it shows whom
it waits for, and the settings menu opens to leave. It stops if a player
it waits for leaves, and a player whose game or network goes silent counts
as gone after 5 to 10 seconds; the host tells the others who left.

Each game sends its controller for each frame reliably, and with it its
last 8 frames' again, unreliably, so that a lost packet costs no wait for
it to be sent again. Through a relay, the relay passes each guest's
controller straight to every other player, rather than through the host;
straight between games, the host passes it on. Between frames, each game
listens for the others' rather than sleeps. A host gives
the relay 10 seconds to make its room, and a guest gives the relay or the
host 10 seconds to answer.

Every player needs a build of the same code and the same ROM: the host
turns away a player whose differ. The code is the game's, the port's and
the build's, as a hash of their files that the build writes beside the
version; the log's first line gives the first 8 digits, as
`mariogolf64 0.9.0 (0214d5fc, code 1a2b3c4d)`. Builds of the same code
from different commits, as when only the README changed, or on different
machines, play together; a release's download and a build of its tag
do. Everyone plays on the host's save, which
the host sends as the game starts. What the game saves goes to the host's
save alone; each other player's own save stays as it was.

Once a second, each game sends a hash of its state to the host, which
compares them. If a game has gone its own way, every game stops and says
at what frame, and which parts of the state differed. Such a desync is a
bug: please report it, with each player's log. `--test-desync FRAME`
makes a game go its own way at that frame, to test this.

## Record and replay a session

A recording is an input script: a text file with a line for each game frame
at which the first controller's state changes. The game reads the
controller once a frame, however long the frame takes, so a session that
you play in a window replays the same way headless.

The recording's header names the save that the session started from, by
its CRC-32, and a replay must start from the same save:

1.  Keep a copy of the save that you start from, and record a session:

    ```sh
    cp my.sra session-start.sra
    mariogolf64 --save my.sra --record session.txt baserom.us.z64
    ```

1.  Replay the session headless from a copy of that save, to the frame on
    the recording's last line:

    ```sh
    cp session-start.sra replay.sra
    mariogolf64 --headless --game-frames N --save replay.sra \
        --input-script session.txt baserom.us.z64
    ```

1.  Compare the saves:

    ```sh
    cmp replay.sra my.sra
    ```

`--record` never overwrites a file. It writes each line as soon as it
makes it, so a session that crashes keeps everything up to the crash.

A replay that stops before frame N, because the window closed or the
system ended the program, logs how far it got and exits with a failure.
With `--screenshot`, it saves the frame where it stopped.

A replay runs in lockstep with the game, so it can't show a stall. When you
play in a window, the game logs a stall instead: a retrace that came 100 ms
or more after the last, or a frame that the game took that long to reach.
The log line gives the game frame, so you can find the spot in your
recording.

The recorded sessions in [`playthroughs/`](playthroughs/README.md) replay
the game's main modes.

## Test the port

The port's tests are in `tests/`, and CTest runs them. Every preset's
workflow runs them, and none of them needs the ROM: the tests that read
data from a ROM build small ROMs of their own.

```sh
cmake --workflow --preset linux
```

Without a GPU, the GPU's tests skip themselves. To run the
`windows-mingw` tests on Linux, install Wine.

### Sanitizers

`-DMG64_SANITIZERS=LIST` builds the game, SDL, and the tests with the
sanitizers that `LIST` names, as `-fsanitize` names them. For example,
`linux-sanitize` sets `address;undefined`. The configure step rejects
combinations that can't work, such as `address;thread`. The sanitizers
read their options from the environment when the program runs, such as
`ASAN_OPTIONS`.

The game was written for KMC GCC, which gave some undefined behavior a
meaning that modern compilers don't have to, such as wrapping on signed
overflow. By default, the port keeps those meanings with flags such as
`-fwrapv`, which also hide those cases from UBSan.
`-DMG64_KMC_SEMANTICS=OFF`, which the `linux-clang-sanitize` preset sets,
leaves the flags out, so that UBSan finds what the port must fix before it
can drop them.

The other sanitizer presets each look for one kind of problem:

- `linux-clang-tysan` uses TypeSanitizer to find code that reads or stores
  an object as a type that strict aliasing doesn't allow. It checks only
  the project's code, not SDL's, and needs Clang 23. It builds optimized,
  because the checks make a debug build too slow to replay a session.
- `linux-clang-tsan` uses ThreadSanitizer to find data races between the
  game's threads, the threads that raise the N64's interrupts, and the
  renderer. It draws with Mesa's lavapipe
  (`VK_LOADER_DRIVERS_SELECT=*lvp*`), because NVIDIA's driver crashes under
  ThreadSanitizer. `src/sanitizers/tsan_suppressions.txt` ignores what it
  reports in SDL, libdbus, and Mesa. lavapipe starts a thread for each CPU,
  so set `LP_NUM_THREADS` low when you run several replays at once.

### Fuzzing

The fuzz targets in `tests/` feed generated input to the port's parsers of
outside data: `input_script_fuzz` to the input script parser,
`config_fuzz` to the settings file's reader, `rom_image_fuzz` to the
ROM's byte-order detection, `net_message_fuzz` to the reader of online
play's messages, and `relay_message_fuzz` to the reader of the relay
server's. Each target checks
properties that must hold for any input, such as that a script reads back
the same after it's written. Every preset's tests run each target over its
saved inputs in `tests/fuzz_corpus/TARGET`.

`linux-clang-sanitize` builds the targets with libFuzzer. To fuzz a target,
give it a folder of its own, seeded with the saved inputs:

```sh
mkdir -p /tmp/fuzz
cp port/tests/fuzz_corpus/input_script_fuzz/* /tmp/fuzz
build/pc/linux-clang-sanitize/port/tests/input_script_fuzz -max_total_time=300 /tmp/fuzz
```

libFuzzer writes an input that fails to `crash-HASH` in the current folder.
After you fix the bug, add the input to the corpus, with a name that says
what it holds.

## Layout

| Folder          | Contents                                                           |
|-----------------|--------------------------------------------------------------------|
| `cmake/`        | Toolchain files, and the scripts that write the generated headers  |
| `include/`      | Headers that replace libultra's where a 64-bit host differs        |
| `src/os/`       | libultra: threads, message queues, timers, ROM reads, controllers  |
| `src/nusys/`    | NuSystem: the frame loop, graphics tasks, controllers, EEPROM      |
| `src/mus/`      | libmus: the sequencer and the synthesizer behind the sound calls   |
| `src/gu/`       | libultra's gu library: matrices, vectors, sine, and cosine         |
| `src/kmc/`      | KMC's C library: its random numbers and CORDIC trigonometry        |
| `src/gfx/`      | The display list interpreter, its SDL_GPU backend, and its shaders |
| `src/platform/` | `main`, the window, input, audio output, saves, and the ROM file   |
| `src/menu/`     | The settings menu, drawn with Dear ImGui                           |
| `src/net/`      | Online play: the session and its messages, over ENet               |
| `src/game/`     | The game's data in the host's layout, and the state's hashes       |
| `relay/`        | The relay server, which carries online games between players       |
| `package/`      | What the Windows zip holds beside the program                      |
| `android/`      | The Android app's Gradle project and manifest                      |
| `tests/`        | Unit tests and fuzz targets, run by CTest                          |
| `playthroughs/` | Recorded sessions, and the notes made while recording them         |

## Design

This section explains the decisions that shape the port. The source files'
own comments cover the details.

### Pointers and data from the ROM

The game's code runs natively, with 64-bit pointers. Each display list
command grows to two pointer-sized words, so that a command can hold any
host address, as `gbi.h`'s commands do on the N64. The build writes the
port's copy of `gbi.h` from libultra's when it configures, with the words
and casts widened.

The renderer tells a host's address from an N64 address by its size: N64
addresses fit in 32 bits, and the host's don't. The build makes the
program position-independent, so that the system loads it above 4 GiB.

Data that only the renderer reads stays in the ROM's big-endian byte order:
textures, and the display lists, vertices, and matrices inside character
models. The renderer reads memory that the port registered as big-endian
in that order. Data that the game's code reads itself is converted to the
host's byte order when it loads.

### Threads

Each libultra thread runs on a host thread, but only one runs at a time:
the thread of highest priority that isn't waiting, as on the N64's single
CPU. A thread gives up the CPU only when it waits, so the game sees the
same order of events as on the console, without locks.

### Graphics

The interpreter walks each graphics task's display lists on the game's
thread. It transforms and lights vertices as the F3DEX2 microcode did, and
records the triangles and rectangles with the RDP state that they need.
The backend then draws a frame's primitives with as few draw calls as the
blend and depth modes allow. Every texture that a frame uses goes into one
atlas, and each triangle carries an index into a table of combiner
settings, so a change of texture or combiner doesn't end a batch.

The game draws into textures and reads its own frame buffer. So every
color image that a task sets becomes a render target, and a texture loaded
from a render target's memory samples that target. The finished frame and
its depth are copied back into the memory where the game reads them.

The render targets hold 8 bits for each color channel, where the N64's
frame buffer held 5. The port leaves out the RDP's color dither, which
only hid that loss: NuSystem turns on the video interface's dither filter,
which rebuilds each pixel's lost bits from its neighbors, so the console
shows close to what the port draws. The port keeps the alpha dither,
which with the alpha compare makes a primitive partly transparent.

The shaders are GLSL, compiled to SPIR-V for Vulkan. On Apple's systems,
the build also translates them to Metal's shading language with
SPIRV-Cross.

### Audio

The port's libmus reads the game's song, effect, and wave banks from the
ROM, decodes their VADPCM samples, and mixes them into the host's audio
stream.

### Overlays

Every overlay is linked into the program. Loading an overlay resets its
variables to their values at start-up, as reading it from the ROM did.

### Arithmetic

The port gives the game the same numbers on every host, so a recorded
session plays the same way on each. The build forbids fusing a multiply and
an add, which some compilers do by default. The game's random numbers and
its `sin`, `cos`, `tan`, `atan`, and `atan2` are KMC's, as on the N64
(`src/kmc/`). Its `sinf` and `cosf`, and the gu library's transforms, give
the float nearest to the true value (`src/gu/sine.c`), because the hosts'
C libraries differ in the last bit. The rest of its math is its own code,
or square roots, which IEEE arithmetic rounds the same everywhere.
