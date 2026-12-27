@if "%_ECHOON%" == "" echo off
rem Called by wince.bat when the build environment is set.
if exist "%_PUBLICROOT%\CEBASE\postWINCE.bat" call "%_PUBLICROOT%\CEBASE\postWINCE.bat"
rem No touch screen. Without a driver for one, tchproxy.dll holds up GWES, and nothing
rem that needs windows starts.
set BSP_NOTOUCH=1
rem Boot picture without the loading bar
set BSP_NOSPLASHBAR=1
goto :EOF
