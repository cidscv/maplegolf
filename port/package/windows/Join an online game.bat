@echo off
rem Joins a game that a friend hosts with "Host an online game.bat": by the
rem room's code, with the relay server, which this build has if the next
rem line says 1, or else by the host's address.
set uses_relay=@MG64_PACKAGE_USES_RELAY@
title Join an online game
if "%uses_relay%"=="1" goto room

:address
set address=
set /p address=The host's address (such as 203.0.113.7)? 
if "%address%"=="" goto address
start "" "%~dp0mariogolf64.exe" --join %address%
goto end

:room
set code=
set /p code=The room's code, from the host? 
if "%code%"=="" goto room
start "" "%~dp0mariogolf64.exe" --join-room "%code%"

:end
