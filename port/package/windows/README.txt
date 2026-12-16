mariogolf64 for Windows
=======================

A PC port of Mario Golf for the N64. It needs your own copy of the game,
as a ROM of the US release: the port brings none of the game's pictures,
sounds or music with it, and reads them all from the ROM.


Playing
-------

Unzip the folder anywhere, and start mariogolf64.exe. The first time, it
asks for your ROM and keeps a copy, so it won't ask again. Or put the ROM
beside mariogolf64.exe, named baserom.us.z64. Then choose Single player
on the main menu.

Windows may say "Windows protected your PC", as the program isn't signed:
it doesn't know the file, which isn't the same as finding something in it.
If you got it from the project's releases page, choose More info, then Run
anyway. The project's README there tells how to check the file first.

Your game needs Vulkan, which the drivers of every graphics card from the
last several years bring. If the game won't start, update your graphics
driver.

F1, or Back and Start together on a controller, opens the settings: the
resolution, the screen's shape, the frame rate, the controls and the
sound, and quits the game or goes back to the main menu. F11, or Alt and
Enter, switches to full screen and back. The keyboard plays too: X is A,
C is B, Z is Z, Enter is Start, and the settings show the rest; hold Left
Shift to tilt the stick only part of the way. The mouse plays too: left
click is A, right click B, and while you aim a shot, moving the mouse
turns the aim and its wheel raises the camera toward the landing and back.

Settings, Controls shows one controller at a time, picked at the top:
click a button on its picture, then press what you want for it. Test
lets you try your controller there without moving the menu.

raphnet's N64 USB adapters play at once; to read the N64 controller
through the adapter itself, as raphnetraw does, pick the adapter at the
top of Settings, Controls, then turn on "Read directly". Read that way, a
Transfer Pak with a Mario Golf Game Boy Color cartridge works too, as on
the N64: the game first copies the cartridge's save to a
gameboy-save-backup file in the folder below. A controller that the game
doesn't know is listed there as not set up: its Set up button asks you to
press each N64 control on it, and it plays from then on. When a
controller won't play, send mariogolf64.log from the folder below.

Your settings, save and log are in %APPDATA%\mariogolf64\mariogolf64.
To go there, type that into the address bar of a File Explorer window.


Playing online (early test)
---------------------------

Up to four players, each on their own computer, play one game together.
Everyone needs this same version of the port and the same ROM; the game
turns away anyone whose differ. Once the host starts, every game goes
straight to the character select, where each player picks on their own
controller. Two players with the same name are told apart by a number.

@MG64_PACKAGE_ONLINE_STEPS@
Type your name on the Multiplayer page, for the others to see who's who.
The lobby shows each player's ping. The host's game chooses the input
delay from the pings as the game starts: a little lag on each press, for
smooth play. Under Advanced, the host can set it instead. In golf mode,
on unless the host turns it off under Advanced, the player taking their
shot has no lag at all, for the swing's timing, and the others, who only
watch, have more: they see each shot a moment later, and the game pauses
for a moment as the turn passes. The Multiplayer page remembers the relay
server and the host's address for next time.

The game plays from the host's save; nobody else's save changes. Each
player plays with their own controller or keyboard, as players 1 to 4 in
the order they joined. The settings open over the game, which goes on
without you meanwhile; Leave game and Quit there end the game for
everyone, so they ask first.

When someone leaves or drops, everyone else comes back to the same room's
lobby by themselves, and the host starts the next game; whoever dropped
can join again with the same code. Leave game goes to the main menu.

If the games go out of step, every game stops and says where. That's a
bug: please send mariogolf64.log, from the folder above, from every
player.
