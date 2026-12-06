@echo off
setlocal
pushd "%~dp0" || exit /b 1
if not exist build mkdir build || exit /b 1
set "result=0"
for %%T in (Lab-07a Lab-07b Lab-07c Lab-07x Lab-07d Lab-07tt Lab-07clocks) do (
    cl /nologo /std:c17 /W4 /WX /O2 /Fo:build\%%T.obj /Fe:build\%%T.exe %%T.c /link user32.lib winmm.lib
    if errorlevel 1 goto failed
)
goto finish
:failed
set "result=1"
:finish
popd
exit /b %result%
