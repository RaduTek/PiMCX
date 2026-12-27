@echo off
rem Fetches what the BSP and Platform Builder do not copy to the release folder
rem (os\README.md). The OS design's PreMakeImage build action.
setlocal
set RESULT=0
rem The subproject builds it. Release and Test share it, and the build copies it only when it links
call :get "%_OSDESIGNROOT%\..\..\app\obj\%_TGTCPU%\%WINCEDEBUG%\pimcx.exe" pimcx.exe "Build the OS design, its subproject mcxapp makes it"
call :get "%_OSDESIGNROOT%\..\..\pcsetup\bin\Release\PiMCXSetup.exe" PiMCXSetup.exe "Build pcsetup\PiMCXSetup.csproj, Release"
rem In place of the BSP's picture
call :get "%_OSDESIGNROOT%\files\splash.bmp" splash_logo.24.bmp "It belongs to the repository"
exit /b %RESULT%

rem :get source name hint (without brackets) - copies a file that differs, with a new date, so that
rem makeimg makes the image again even if the file is an older version.
:get
if not exist %1 (
    echo PiMCX: ERROR: %~1 is missing. %~3
    set RESULT=1
    exit /b
)
fc /b %1 "%_FLATRELEASEDIR%\%2" > nul 2>&1
if not errorlevel 1 exit /b
copy /b /y %1 +,, "%_FLATRELEASEDIR%\%2" > nul
if errorlevel 1 (
    echo PiMCX: ERROR: cannot copy %~1
    set RESULT=1
    exit /b
)
echo PiMCX: %2 copied
exit /b
