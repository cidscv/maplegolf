@echo off
rem Hosts an online game for you and up to three friends, who join with
rem "Join an online game.bat". With the relay server, which this build
rem has if the next line says 1, they join with the room's code; without
rem it, with your address.
set uses_relay=@MG64_PACKAGE_USES_RELAY@
title Host an online game

:ask
set players=
set /p players=How many players, counting you (2 to 4)? 
if "%players%"=="2" goto host
if "%players%"=="3" goto host
if "%players%"=="4" goto host
echo Type 2, 3 or 4.
goto ask

:host
echo.
if "%uses_relay%"=="1" goto room
echo Tell your friends your public address, which a search for "what is my IP"
echo shows. The game waits in a black window until everyone has joined.
echo If Windows asks whether to let the game through its firewall, say yes.
start "" "%~dp0mariogolf64.exe" --host 27064 --players %players%
goto end

:room
echo The game's window shows the room's code in its title, and copies it,
echo so that you can paste it to your friends. The game waits in a black
echo window until everyone has joined.
start "" "%~dp0mariogolf64.exe" --host-room --players %players%

:end
