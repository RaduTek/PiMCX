@echo off
rem Builds uipreview.exe with Visual Studio 2019 (host PC) into %TEMP%\pimcx-uipreview.
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if errorlevel 1 exit /b 1
set OUT=%TEMP%\pimcx-uipreview
set ROOT=%~dp0..\..\..
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /O2 /MT /Fo"%OUT%\\" /Fe"%OUT%\uipreview.exe" "%~dp0uipreview.cpp" "%ROOT%\core\ui.cpp" "%ROOT%\core\uiart.cpp" "%ROOT%\core\netpages.cpp" "%ROOT%\core\setupflow.cpp" "%ROOT%\core\raster.cpp" "%ROOT%\platform\shared\gditext.cpp" "%~dp0example.cpp" user32.lib gdi32.lib
if errorlevel 1 exit /b 1
echo Built %OUT%\uipreview.exe
