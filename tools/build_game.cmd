@echo off
rem Builds the standalone game to play (Play Engine.cmd / Play Dev.cmd) into arcade\build\game: a build of its own, apart from build\engine,
rem which the tests and the corruption checks rebuild (with deliberately broken code, for a while). One build
rem directory per purpose: build\engine - development and tests (tools\build_engine.cmd), build\game - playing.
rem The first time it takes the settings and high scores (wwf.cmos) and the quick save from build\engine.
rem The reference wwf_engine.exe for comparative tests is a separate target of the same build tree:
rem   cmake --build build\game --target wwf_engine
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "ROOT=%~dp0.."
set "SDL=%ROOT%\third_party\SDL2-2.30.9"
set "OUT=%ROOT%\build\game"
cmake -S "%ROOT%\engine" -B "%OUT%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL2_DIR="%SDL%\cmake" || exit /b 1
cmake --build "%OUT%" --target wwf_game || exit /b 1
copy /y "%SDL%\lib\x64\SDL2.dll" "%OUT%\" >nul
if exist "%ROOT%\relay\endpoint.txt" copy /y "%ROOT%\relay\endpoint.txt" "%OUT%\coop-relay.txt" >nul
for %%F in (wwf.cmos quick.state) do (
    if exist "%ROOT%\build\engine\%%F" if not exist "%OUT%\%%F" copy /b "%ROOT%\build\engine\%%F" "%OUT%\%%F" >nul
)
exit /b 0
