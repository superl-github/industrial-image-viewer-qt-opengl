@echo off
setlocal EnableExtensions EnableDelayedExpansion

:: ============================================================================
:: CyMedia 3.0 static release package generator
:: Usage:
::   GenRelease.bat        Incremental package
::   GenRelease.bat clean  Remove old package first
::
:: Package layout:
::   include\   public headers (common / Calculate / Parse / View)
::   Lib\       7 static libs + PDB + FFmpeg import libs
::   Bin\       FFmpeg runtime DLLs + colorMap
::   Demo\      CyMediaDisTest source + CMake
:: ============================================================================

set "batDir=%~dp0"
if "%batDir:~-1%"=="\" set "batDir=%batDir:~0,-1%"

set "srcRoot=%batDir%\CyMedia"
set "demoRoot=%batDir%\CyMediaDisTest"
set "buildRoot=%batDir%\OutFile"

set "genDir=%buildRoot%\CyMedia_Release"
set "incDir=%genDir%\include"
set "binDir=%genDir%\Bin"
set "libDir=%genDir%\Lib"
set "demoOut=%genDir%\Demo"

set "doClean=0"
if /I "%~1"=="clean" set "doClean=1"

echo ============================================================================
echo  CyMedia static release package
echo  Source : %srcRoot%
echo  Output : %genDir%
echo ============================================================================

if not exist "%srcRoot%" (
    echo [ERROR] Source directory not found: %srcRoot%
    pause
    exit /b 1
)

if not exist "%buildRoot%" (
    echo [ERROR] Build output directory not found: %buildRoot%
    echo         Build CyMedia.sln or the CMake project first.
    pause
    exit /b 1
)

if "%doClean%"=="1" (
    echo [INFO] Cleaning old package...
    if exist "%genDir%" rmdir /s /q "%genDir%"
)

call :MakeDir "%incDir%\View"
call :MakeDir "%incDir%\View\Render"
call :MakeDir "%incDir%\View\Annotation"
call :MakeDir "%incDir%\View\Dialogs"
call :MakeDir "%incDir%\View\Widgets"
call :MakeDir "%incDir%\Parse"
call :MakeDir "%incDir%\Calculate"
call :MakeDir "%incDir%\common"

call :MakeDir "%binDir%\x64\Debug"
call :MakeDir "%binDir%\x64\Release"
call :MakeDir "%binDir%\Win32\Debug"
call :MakeDir "%binDir%\Win32\Release"
call :MakeDir "%binDir%\colorMap"

call :MakeDir "%libDir%\x64\Debug"
call :MakeDir "%libDir%\x64\Release"
call :MakeDir "%libDir%\Win32\Debug"
call :MakeDir "%libDir%\Win32\Release"

call :MakeDir "%demoOut%"

:: ----------------------------------------------------------------------------
:: Documentation
:: ----------------------------------------------------------------------------
echo [INFO] Copying documentation...
if exist "%batDir%\README.md" (
    call :CopyFile "%batDir%\README.md" "%genDir%\"
)
if exist "%srcRoot%\README.md" (
    call :CopyFile "%srcRoot%\README.md" "%genDir%\"
)
if exist "%srcRoot%\View\README.md" (
    call :CopyFile "%srcRoot%\View\README.md" "%incDir%\View\"
)

if exist "%batDir%\Third-Party_Licenses" (
    xcopy /y /d /i /e "%batDir%\Third-Party_Licenses\*" "%genDir%\Third-Party_Licenses\" >nul
)

:: ----------------------------------------------------------------------------
:: Public headers
:: ----------------------------------------------------------------------------
echo [INFO] Copying headers...
call :CopyHeaders "%srcRoot%\common" "%incDir%\common"
call :CopyFile "%srcRoot%\common\CyMediaBaseDef.h" "%incDir%\"

call :CopyFile "%srcRoot%\Calc\Calculate.h" "%incDir%\Calculate\"
call :CopyHeaders "%srcRoot%\Calc" "%incDir%\Calculate"

call :CopyFile "%srcRoot%\Image\Parse\ImageParse.h" "%incDir%\Parse\"
call :CopyFile "%srcRoot%\Image\Parse\FileFunc.h" "%incDir%\Parse\"
call :CopyFile "%srcRoot%\Video\Parse\VideoParse.h" "%incDir%\Parse\"
call :CopyFile "%srcRoot%\Video\Parse\VideoParseBase.h" "%incDir%\Parse\"

call :CopyFile "%srcRoot%\View\DisplayTypes.h" "%incDir%\View\"
call :CopyFile "%srcRoot%\View\Render\CyMediaDisView.h" "%incDir%\View\Render\"
call :CopyFile "%srcRoot%\View\Annotation\Annotation.h" "%incDir%\View\Annotation\"
call :CopyFile "%srcRoot%\View\Annotation\AnnotationFactory.h" "%incDir%\View\Annotation\"
call :CopyFile "%srcRoot%\View\Annotation\AnnotationManager.h" "%incDir%\View\Annotation\"
call :CopyFile "%srcRoot%\View\Annotation\AnnotationTool.h" "%incDir%\View\Annotation\"
call :CopyFile "%srcRoot%\View\Annotation\BaseItem.h" "%incDir%\View\Annotation\"
call :CopyFile "%srcRoot%\View\Widgets\CyMediaHistogramAnalysis.h" "%incDir%\View\Widgets\"
call :CopyFile "%srcRoot%\View\Widgets\GrayStretch.h" "%incDir%\View\Widgets\"
call :CopyFile "%srcRoot%\View\Widgets\GrayMeasurement.h" "%incDir%\View\Widgets\"
call :CopyHeaders "%srcRoot%\View\Dialogs" "%incDir%\View\Dialogs"
:: Ship every View header (internal ones included) so in-tree consumers keep building.
robocopy "%srcRoot%\View" "%incDir%\View" *.h /E /XO /NFL /NDL /NJH /NJS >nul

:: ----------------------------------------------------------------------------
:: Static libs + PDB + FFmpeg import libs
:: ----------------------------------------------------------------------------
echo [INFO] Copying static libraries...
call :CopyArch "x64" "Debug"
call :CopyArch "x64" "Release"
call :CopyArch "Win32" "Debug"
call :CopyArch "Win32" "Release"

:: ----------------------------------------------------------------------------
:: Bin: FFmpeg runtime DLLs + colorMap (no CyMedia DLL since 3.0)
:: ----------------------------------------------------------------------------
if exist "%srcRoot%\3rdparty\ffmpeg\Bin\x64" (
    xcopy /y /d /i /e "%srcRoot%\3rdparty\ffmpeg\Bin\x64\*" "%binDir%\x64\Debug\" >nul
    xcopy /y /d /i /e "%srcRoot%\3rdparty\ffmpeg\Bin\x64\*" "%binDir%\x64\Release\" >nul
)
if exist "%srcRoot%\3rdparty\ffmpeg\Bin\Win32" (
    xcopy /y /d /i /e "%srcRoot%\3rdparty\ffmpeg\Bin\Win32\*" "%binDir%\Win32\Debug\" >nul
    xcopy /y /d /i /e "%srcRoot%\3rdparty\ffmpeg\Bin\Win32\*" "%binDir%\Win32\Release\" >nul
)
if exist "%srcRoot%\resources\colorMap_ALL" (
    echo [INFO] Copying ColorMap...
    xcopy /y /d /i /e "%srcRoot%\resources\colorMap_ALL\*" "%binDir%\colorMap\" >nul
)

:: ----------------------------------------------------------------------------
:: Demo: ship the CyMediaDisTest project source, not a prebuilt application
:: ----------------------------------------------------------------------------
echo [INFO] Copying CyMediaDisTest source + CMake (no prebuilt executable)...
call :MakeDir "%demoOut%\CyMediaDisTest"
if exist "%demoRoot%" (
    robocopy "%demoRoot%" "%demoOut%\CyMediaDisTest" /E /XO /XD ".vs" "build" "Debug" "Release" "x64" "Win32" /XF "*.user" "*.aps" "*.sdf" "*.VC.db" >nul
    if errorlevel 8 (
        echo   [WARN] Failed to copy CyMediaDisTest source project.
    ) else (
        echo   [OK] Demo source: Demo\CyMediaDisTest
    )
) else (
    echo   [SKIP] CyMediaDisTest source directory not found.
)

echo.
echo ============================================================================
echo  Package generated: %genDir%
echo    include\   public headers (common / Calculate / Parse / View)
echo    Lib\       CyMediaCalc.lib, CyMediaImage.lib, CyMediaVideo.lib,
echo               CyMediaSupport.lib, CyMediaAnnotation.lib, CyMediaWidgets.lib, CyMediaView.lib
echo               + PDB + ffmpeg\*.lib import libraries
echo    Bin\       FFmpeg DLLs + colorMap
echo    Demo\      CyMediaDisTest source + CMake
echo ============================================================================

endlocal & exit /b 0

:: ============================================================================
:: Helpers
:: ============================================================================

:MakeDir
if not exist "%~1" mkdir "%~1" >nul 2>nul
exit /b 0

:CopyFile
if not exist "%~1" (
    echo   [WARN] Missing file: %~1
    exit /b 0
)
if not exist "%~2" mkdir "%~2" >nul 2>nul
xcopy /y /d /i "%~1" "%~2" >nul
if errorlevel 2 echo   [WARN] Copy failed: %~1
exit /b 0

:CopyHeaders
if not exist "%~1\" (
    echo   [WARN] Missing header directory: %~1
    exit /b 0
)
if not exist "%~2" mkdir "%~2" >nul 2>nul
xcopy /y /d /i "%~1\*.h" "%~2\" >nul 2>nul
if errorlevel 2 echo   [WARN] Header copy failed: %~1
exit /b 0

:CopyArch
set "arch=%~1"
set "cfg=%~2"
set "outLib=%libDir%\%arch%\%cfg%"
set "outBin=%binDir%\%arch%\%cfg%"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaCalc.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaImage.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaVideo.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaSupport.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaAnnotation.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaWidgets.lib" "%outLib%\"
call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaView.lib" "%outLib%\"
if /I "%cfg%"=="Debug" (
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaCalc.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaImage.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaVideo.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaSupport.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaAnnotation.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaWidgets.pdb" "%outLib%\"
    call :CopyFile "%buildRoot%\%arch%\%cfg%\CyMediaView.pdb" "%outLib%\"
)
if exist "%srcRoot%\3rdparty\ffmpeg\Lib\%arch%" (
    call :MakeDir "%outLib%\ffmpeg"
    xcopy /y /d /i "%srcRoot%\3rdparty\ffmpeg\Lib\%arch%\*.lib" "%outLib%\ffmpeg\" >nul
)
exit /b 0
