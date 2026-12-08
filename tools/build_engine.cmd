@echo off
rem Builds arcade\engine (the engine's own machine, the game code from our translator tools\xlat) into arcade\build\engine
rem and runs its tests ("notest": build only). The Ninja dependency records (the /showIncludes prefix) are pinned in
rem engine\CMakeLists.txt; check them after a configure with "ninja -t deps <object>": gsp.h must be listed for the
rem objects that include it.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "ROOT=%~dp0.."
set "SDL=%ROOT%\third_party\SDL2-2.30.9"
cmake -S "%ROOT%\engine" -B "%ROOT%\build\engine" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DSDL2_DIR="%SDL%\cmake" || exit /b 1
rem wwf_game is part of the regression too: the standalone player builds from the same sources and the
rem state tests run it (a truncated FWM3 must not reach the machine).
cmake --build "%ROOT%\build\engine" --target wwf_engine wwf_game || exit /b 1
copy /y "%SDL%\lib\x64\SDL2.dll" "%ROOT%\build\engine\" >nul
if "%1"=="notest" exit /b 0
rem The suite: every natives_/video_/audio_/cmos_/frame_/state_ test plus the acceptance tests that are neither
rem (random_select_reaches reads the report the natives_ tests leave behind; state_truncated_snapshot loads a
rem truncated FWM3 through wwf_game), 215 in all.
cd /d "%ROOT%\build\engine" && ctest -j %NUMBER_OF_PROCESSORS% --timeout 300 -R "natives|video_|audio_|cmos_|frame_|state_|random_select_reaches|pause_menu|training_mode|front_menu" --output-on-failure && ctest -R natives_coverage -FA ".*" -V | findstr /R /C:"[0-9]*: "
