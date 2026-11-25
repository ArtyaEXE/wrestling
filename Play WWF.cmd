@echo off
rem Runs the recomp reference build at full arcade speed (54.7 fps).
rem Render scale 2: CPU upscaling at the default scale 5 misses 60 Hz vsync on this PC (measured ~78% speed).
rem Alternatives: --classic (original 400x254 look), --scale 3 (sharper, ~95% speed).
cd /d "%~dp0third_party\recomp\dist-windows" || exit /b 1
start "" wwf.exe --gen gen --img orig\IMG --res 1920x1080 --scale 2 %*
