@echo off
rem The standalone game (build\game\wwf_game.exe): the game translated from the original source, without the reference CPU.
rem Build first: tools\build_game.cmd (a build of its own, build\game: the tests never touch it)
rem Free play. P1: Enter start, W A S D move; G/H/J punch/run/super punch, V/B/N kick/block/super kick.
rem P2: keypad Enter start, arrows; keypad 7/8/9 super punch/block/super kick, 4/5/6 punch/run/kick.
rem Sound from build\sounds (extracted once from the sound ROMs); --no-sound for none.
rem Esc quit, F11 full screen, F9 aspect 4:3 / square pixels, F10 scaling (sharp / pixel perfect / smooth),
rem F5 scanlines (CRT look), F7/F8 quick save/load, Tab fast. The display choices are kept in build\game\display.txt.
cd /d "%~dp0build\game" || exit /b 1
wwf_game.exe %*
