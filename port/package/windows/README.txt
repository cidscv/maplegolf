mariogolf64 for Windows
=======================

A PC port of Mario Golf for the N64. It needs your own copy of the game,
as a ROM of the US release: the port brings none of the game's pictures,
sounds or music with it, and reads them all from the ROM.


Playing
-------

Unzip the folder anywhere, and start mariogolf64.exe. The first time, it
asks for your ROM and keeps a copy, so it won't ask again. Or put the ROM
beside mariogolf64.exe, named baserom.us.z64.

Your game needs Vulkan, which the drivers of every graphics card from the
last several years bring. If the game won't start, update your graphics
driver.

F1, or Back and Start together on a controller, opens the settings:
the resolution, the screen's shape, the frame rate, the controls and the
sound. F11, or Alt and Enter, switches to full screen and back. The
keyboard plays too: X is A, C is B, Z is Z, Enter is Start, and the
settings show the rest.

Your settings, save and log are in %APPDATA%\mariogolf64\mariogolf64.
To go there, type that into the address bar of a File Explorer window.


Playing online (early test)
---------------------------

Up to four players, each on their own computer, play one game together.
Everyone needs this same build of the port and the same ROM; the game
turns away anyone whose differ.

The host:

 1. Forwards UDP port 27064 on their router to their computer. How to do
    it depends on the router: search for its model and "port forwarding".
 2. Starts "Host an online game.bat", and says how many play.
 3. Tells the others their public address, which a search for
    "what is my IP" shows.
 4. Lets the game through the Windows firewall, if Windows asks.

Everyone else starts "Join an online game.bat" and types the host's
address. The game starts when everyone has joined.

The game plays from the host's save; nobody else's save changes. Each
player plays with their own controller or keyboard, as players 1 to 4 in
the order they joined. The settings can't be opened during an online
game.

If the games go out of step, every game stops and says where. That's a
bug: please send mariogolf64.log, from the folder above, from every
player.
