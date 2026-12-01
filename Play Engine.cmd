@echo off
rem Our engine (arcade\engine): the game translated from the original source on the engine's own machine.
rem Build first: tools\build_game.cmd (a build of its own, build\game: the tests never touch it)
rem Starts in the attract mode, free play. P1: Enter start, W A S D move; G H J = super punch, block, super kick;
rem V B N = punch, run, kick. P2: keypad Enter start, arrows; keypad 7 8 9 / 4 5 6 the same way.
rem Sound from build\sounds (extracted once from the sound ROMs); --no-sound for none.
rem Esc quit, F11 full screen, F9 aspect 4:3 / square pixels, F10 scaling (sharp / pixel perfect / smooth),
rem F5 scanlines (CRT look), F7/F8 quick save/load, Tab fast. The display choices are kept in build\game\display.txt.
cd /d "%~dp0build\game" || exit /b 1
wwf_engine.exe %*
