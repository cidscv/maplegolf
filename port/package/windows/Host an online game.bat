@echo off
rem Hosts an online game for you and up to three friends. Your friends
rem join with "Join an online game.bat" and your address.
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
echo Tell your friends your public address, which a search for "what is my IP"
echo shows. The game waits in a black window until everyone has joined.
echo If Windows asks whether to let the game through its firewall, say yes.
start "" "%~dp0mariogolf64.exe" --host 27064 --players %players%
