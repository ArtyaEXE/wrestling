@echo off
rem Dev mode: opens a match from an FWM3 snapshot in one command (the standalone game, not the reference).
rem Usage: Play Dev.cmd FRAME STATE   (e.g. Play Dev.cmd 3000 build\autonomy\phases\3000.state)
rem Space pauses and resumes; F6 steps exactly one frame while paused (auto-repeat while holding is filtered out).
rem The window title shows the frame, both players' input, health, fighter mode and animation.
setlocal
set "STATE=%~2"
if not "%STATE%"=="" if not "%STATE:~1,1%"==":" set "STATE=%CD%\%STATE%"
cd /d "%~dp0build\game" || exit /b 1
if "%~1"=="" (wwf_game.exe --dev %*) else (wwf_game.exe --dev --start-state %1 "%STATE%" %3 %4 %5 %6)
