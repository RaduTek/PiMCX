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
call :ui || exit /b 1
call :volume || exit /b 1
call :netpages || exit /b 1
call :flow || exit /b 1
call :sounds || exit /b 1
call :rtsp || exit /b 1
call :player || exit /b 1
call :feed || exit /b 1
call :qosport || exit /b 1
call :httprelay || exit /b 1
call :pcsetup || exit /b 1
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

:flow
call :test flow "%CORE%\setupflow.cpp" "%CORE%\netpages.cpp" "%CORE%\ui.cpp" "%CORE%\uiart.cpp" "%CORE%\raster.cpp"
exit /b

:netpages
call :test netpages "%CORE%\netpages.cpp" "%CORE%\ui.cpp" "%CORE%\uiart.cpp" "%CORE%\raster.cpp"
exit /b

:ui
call :test ui "%CORE%\ui.cpp" "%CORE%\uiart.cpp" "%CORE%\raster.cpp"
exit /b %ERRORLEVEL%

:volume
call :test volume "%CORE%\volumebar.cpp" "%CORE%\scene.cpp" "%CORE%\splash.cpp" "%CORE%\uiart.cpp" "%CORE%\raster.cpp" "%SHARED%\gditext.cpp" "user32.lib" "gdi32.lib"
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

rem The PC setup's identity: made by its code (.NET 3.5), taken by the device's
rem code, and checked by openssl (with the revocation list) if there is one
:pcsetup
set OUT=%TEMP%\pimcx-tests\pcsetup
set PC=%~dp0..\pcsetup
if exist "%OUT%\identity" rmdir /s /q "%OUT%\identity"
if not exist "%OUT%" mkdir "%OUT%"
"%windir%\Microsoft.NET\Framework\v3.5\csc.exe" /nologo /warnaserror /out:"%OUT%\test_pcsetup.exe" "%~dp0test_pcsetup.cs" "%PC%\Identity.cs" "%PC%\HostSetup.cs" "%PC%\Provisioner.cs" "%PC%\MainForm.cs"
if errorlevel 1 exit /b 1
"%OUT%\test_pcsetup.exe" "%OUT%\identity"
if errorlevel 1 exit /b 1
cl /nologo /W4 /WX /EHsc /O2 /Fo"%OUT%\\" /Fe"%OUT%\test_identity.exe" "%~dp0test_identity.cpp" "%SHARED%\pairapp.cpp" "%SHARED%\pairserver.cpp" "%CORE%\pairing.cpp" "%CORE%\upnp.cpp" "%CORE%\crypto.cpp" ws2_32.lib advapi32.lib
if errorlevel 1 exit /b 1
"%OUT%\test_identity.exe" "%OUT%\identity"
if errorlevel 1 exit /b 1
set OPENSSL=%ProgramFiles%\Git\mingw64\bin\openssl.exe
if not exist "%OPENSSL%" echo openssl not found, chain not checked& exit /b 0
pushd "%OUT%\identity"
"%OPENSSL%" x509 -inform DER -in ca.cer -out ..\ca.pem && "%OPENSSL%" crl -inform DER -in ca.crl -out ..\crl.pem && "%OPENSSL%" x509 -inform DER -in device.cer -out ..\device.pem && "%OPENSSL%" verify -x509_strict -crl_check -CAfile ..\ca.pem -CRLfile ..\crl.pem ..\device.pem
set RESULT=%ERRORLEVEL%
popd
exit /b %RESULT%

:test
set OUT=%TEMP%\pimcx-tests\%1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /W4 /WX /EHsc /O2 /Fo"%OUT%\\" /Fe"%OUT%\test_%1.exe" "%~dp0test_%1.cpp" %2 %3 %4 %5 %6 %7 %8 %9
if errorlevel 1 exit /b 1
"%OUT%\test_%1.exe" > "%OUT%\output.txt" 2>&1
set RESULT=%ERRORLEVEL%
type "%OUT%\output.txt"
if not %RESULT%==0 exit /b %RESULT%
rem Windows wants to elevate programs with "setup" in the name: then nothing runs, without an error
findstr /c:"passed" "%OUT%\output.txt" >nul || (echo FAILED: test_%1 has not finished & exit /b 1)
exit /b 0
