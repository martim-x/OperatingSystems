@echo off
setlocal
if "%~1"=="" exit /b 2
if not exist "%~1" mkdir "%~1" || exit /b 1
for %%T in (Lab-08a Lab-08b Lab-08c) do (
  cl /nologo /TC /std:c17 /W4 /WX /Od /Fo"%~1\%%T.obj" /Fe"%~1\%%T.exe" "%~dp0%%T.c"
  if errorlevel 1 exit /b 1
)
