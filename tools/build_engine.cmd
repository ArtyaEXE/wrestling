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
cmake --build "%ROOT%\build\engine" --target wwf_engine || exit /b 1
copy /y "%SDL%\lib\x64\SDL2.dll" "%ROOT%\build\engine\" >nul
if "%1"=="notest" exit /b 0
rem The suite: every natives_/video_/audio_/cmos_/frame_ test plus the acceptance test that is neither (it reads the
rem random_select report the natives_ tests leave behind), 214 in all.
cd /d "%ROOT%\build\engine" && ctest -j %NUMBER_OF_PROCESSORS% --timeout 300 -R "natives|video_|audio_|cmos_|frame_|random_select_reaches" --output-on-failure && ctest -R natives_coverage -FA ".*" -V | findstr /R /C:"[0-9]*: "
