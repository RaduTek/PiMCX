@echo off
rem Builds m2pair.exe with Visual Studio 2019 (host PC) into %TEMP%\pimcx-m2pair.
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if errorlevel 1 exit /b 1
set OUT=%TEMP%\pimcx-m2pair
set CORE=%~dp0..\..\..\core
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /O2 /MT /Fo"%OUT%\\" /Fe"%OUT%\m2pair.exe" "%~dp0m2pair.cpp" "%~dp0..\..\shared\pairapp.cpp" "%~dp0..\..\shared\pairserver.cpp" "%CORE%\pairing.cpp" "%CORE%\upnp.cpp" "%CORE%\crypto.cpp" ws2_32.lib advapi32.lib
if errorlevel 1 exit /b 1
echo Built %OUT%\m2pair.exe
