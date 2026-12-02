# Mario Golf 64 PC port

A native port of *Mario Golf* for the Nintendo 64 to Linux and Windows, with
widescreen, high resolutions and frame rates, and online play.

**You need your own copy of the game.** This repository and its releases hold
none of the game's pictures, sounds or music: the port reads them from your
ROM of the North American release, and doesn't start without it.

| File             | SHA-1                                      |
|------------------|--------------------------------------------|
| `baserom.us.z64` | `e2c4e7a905b29529b49a1619a401fe699224829b` |

## Features

- **Video:** up to 8K, widescreen to 21:9 and beyond, and smooth motion at up
  to 360 frames a second. The game itself still runs at its own 30.
- **Online play** for up to 4 players, through a relay server by a room's
  code, with no port to forward, or straight to the host.
- **Controls:** keyboard and controllers, all of them rebindable, and a
  settings menu that applies changes as you play.
- **Enhancements**, all off until you turn them on: always night, clear
  skies, easy shots, tap-ins, skipping the ball's flight, and a finer grain
  on the ground.
- **The Game Boy Color golfers**, Kid, Sherry, Azalea and Joe, on the
  character select, with a character creator to change them.

## Play

### Windows

1. Download `mariogolf64-windows-VERSION.zip` from the
   [latest release](https://github.com/cidscv/maplegolf/releases/latest).
1. Unzip it anywhere and start `mariogolf64.exe`.
1. Choose your ROM when it asks. It keeps a copy, so it asks only once.

It needs a graphics driver with Vulkan. The zip's `README.txt` has the rest.

#### If Windows warns you

The program isn't signed, as a certificate costs money, so Windows may say
"Windows protected your PC" or "Unknown publisher". That means that Windows
doesn't know the file, not that it found something in it. Only go on with a
file from this repository's releases page:

1. Check that it's the file that the release holds. In PowerShell, where you
   downloaded it, run this, and compare the result with the zip's line in
   the release's `SHA256SUMS.txt`:

   ```powershell
   Get-FileHash .\mariogolf64-windows-VERSION.zip
   ```

   Capital letters or not makes no difference. If they differ, delete the
   file. A match shows that the download is whole and is the release's; it
   doesn't show that the release itself is safe, for which you can read the
   source, or build it yourself.
1. In Windows' warning, choose **More info**, then **Run anyway**.

If your antivirus names a particular threat, don't run it, and please open
an issue.

### Linux

Build it from source, below.

## Build

On Linux, once the packages that your system's
[build guide](docs/decompilation.md#get-started) lists are installed:

```sh
git clone https://github.com/cidscv/maplegolf.git mariogolf64
cd mariogolf64
cmake --workflow --preset linux
build/pc/linux/port/src/mariogolf64 /path/to/baserom.us.z64
```

[`port/README.md`](port/README.md) has the rest: the Windows, macOS and
Android builds, the settings, online play, and how the port works. This fork
develops and tests Linux and Windows; the others come from upstream and
aren't tested here.

## More

- [PC port guide](port/README.md)
- [Run a relay server](port/relay/README.md)
- [The decompilation](docs/decompilation.md), which the port is built from
- [Mods](docs/mods.md)
- [Contributing](CONTRIBUTING.md)

## Credits

This is a fork of
[monde-lointain/mariogolf64](https://github.com/monde-lointain/mariogolf64),
the matching decompilation of *Mario Golf*, and the PC port that it already
held. Without that work there would be nothing here. This fork adds to the
port, among other things, widescreen, smooth motion, the menus, online play
and the enhancements above.

AI was heavily used, upstream for matching the decompilation, and here for
the port's code.

## License

The code of the decompilation and the port is under the [MIT License](LICENSE). That code
includes the decompilation of the game and of KMC's C library in
`lib/libkmc`. The other libraries in `lib/` come from elsewhere and keep
their authors' notices: libultra from the
[ultralib](https://github.com/decompals/ultralib) decompilation, and
n_audio, NuSystem, and libmus from the N64 developer kits. *Mario Golf* and its
data belong to Nintendo and Camelot.
