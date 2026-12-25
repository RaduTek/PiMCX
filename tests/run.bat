@echo off
rem Builds and runs the desktop tests with Visual Studio 2019 (host PC).
rem   run.bat           all tests
rem   run.bat session   only test_session.cpp; different tests can run at the same time
setlocal
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
if errorlevel 1 exit /b 1
set CORE=%~dp0..\core
set SHARED=%~dp0..\platform\shared
if "%1"=="" goto all
call :%1
exit /b %ERRORLEVEL%

:all
call :dslr || exit /b 1
call :pairing || exit /b 1
call :session || exit /b 1
call :scene || exit /b 1
call :sounds || exit /b 1
call :rtsp || exit /b 1
call :player || exit /b 1
call :feed || exit /b 1
call :qosport || exit /b 1
call :httprelay || exit /b 1
exit /b 0

:dslr
call :test dslr "%CORE%\dslr.cpp"
exit /b %ERRORLEVEL%

:pairing
call :test pairing "%CORE%\pairing.cpp" "%CORE%\upnp.cpp" "%CORE%\crypto.cpp" bcrypt.lib
exit /b %ERRORLEVEL%

:session
call :test session "%CORE%\session.cpp" "%CORE%\splash.cpp" "%CORE%\dslr.cpp"
exit /b %ERRORLEVEL%

:scene
call :test scene "%CORE%\scene.cpp" "%CORE%\raster.cpp" "%CORE%\splash.cpp"
exit /b %ERRORLEVEL%

:sounds
call :test sounds "%CORE%\sounds.cpp" "%CORE%\remote.cpp" "%CORE%\splash.cpp"
exit /b %ERRORLEVEL%

:rtsp
call :test rtsp "%CORE%\rtsp.cpp"
exit /b %ERRORLEVEL%

:player
call :test player "%CORE%\rtsp.cpp" "%CORE%\rtp.cpp" "%CORE%\wmrtp.cpp" "%SHARED%\rtspsession.cpp" "%SHARED%\mediaplayer.cpp" ws2_32.lib
exit /b %ERRORLEVEL%

:feed
call :test feed "%CORE%\rtsp.cpp" "%CORE%\rtp.cpp" "%CORE%\wmrtp.cpp" "%SHARED%\rtspsession.cpp" "%SHARED%\mediafeed.cpp" ws2_32.lib
exit /b %ERRORLEVEL%

:qosport
call :test qosport "%CORE%\..\platform\shared\qosport.cpp" ws2_32.lib
exit /b %ERRORLEVEL%

:httprelay
call :test httprelay "%CORE%\..\platform\shared\httprelay.cpp" ws2_32.lib
exit /b %ERRORLEVEL%

:test
set OUT=%TEMP%\pimcx-tests\%1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /O2 /Fo"%OUT%\\" /Fe"%OUT%\test_%1.exe" "%~dp0test_%1.cpp" %2 %3 %4 %5 %6 %7 %8
if errorlevel 1 exit /b 1
"%OUT%\test_%1.exe"
exit /b %ERRORLEVEL%
