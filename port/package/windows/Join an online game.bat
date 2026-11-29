@echo off
rem Joins a game that a friend hosts with "Host an online game.bat"
title Join an online game

:ask
set address=
set /p address=The host's address (such as 203.0.113.7)? 
if "%address%"=="" goto ask
start "" "%~dp0mariogolf64.exe" --join %address%
