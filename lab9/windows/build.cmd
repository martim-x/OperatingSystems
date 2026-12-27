@echo off
setlocal
if "%~1"=="" (echo Usage: build.cmd OUTPUT_DIRECTORY & exit /b 2)
if not exist "%~1" mkdir "%~1" || exit /b 1
for %%T in (Lab-09a Lab-09b Lab-09c Lab-09-async test_lab09b_api) do (
  call cl /nologo /EHsc /std:c++17 /W4 /WX /utf-8 /Od /Fo"%~1\%%T.obj" /Fe"%~1\%%T.exe" "%~dp0%%T.cpp"
  if errorlevel 1 exit /b 1
)