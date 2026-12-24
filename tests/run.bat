@echo off
rem Builds and runs the desktop tests with Visual Studio 2019 (host PC).
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if errorlevel 1 exit /b 1
set OUT=%TEMP%\pimcx-tests
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /Fo"%OUT%\\" /Fe"%OUT%\test_dslr.exe" "%~dp0test_dslr.cpp" "%~dp0..\core\dslr.cpp"
if errorlevel 1 exit /b 1
"%OUT%\test_dslr.exe"
if errorlevel 1 exit /b 1
cl /nologo /W4 /WX /EHsc /O2 /Fo"%OUT%\\" /Fe"%OUT%\test_pairing.exe" "%~dp0test_pairing.cpp" "%~dp0..\core\pairing.cpp" "%~dp0..\core\upnp.cpp" "%~dp0..\core\crypto.cpp" bcrypt.lib
if errorlevel 1 exit /b 1
"%OUT%\test_pairing.exe"
