@echo off
rem Builds splashdump.exe with Visual Studio 2019 (host PC) into %TEMP%\pimcx-splashdump.
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if errorlevel 1 exit /b 1
set OUT=%TEMP%\pimcx-splashdump
set CORE=%~dp0..\..\..\core
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /O2 /MT /Fo"%OUT%\\" /Fe"%OUT%\splashdump.exe" "%~dp0splashdump.cpp" "%CORE%\splash.cpp" "%CORE%\scene.cpp" "%CORE%\raster.cpp" "%CORE%\sounds.cpp"
if errorlevel 1 exit /b 1
echo Built %OUT%\splashdump.exe
