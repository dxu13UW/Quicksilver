@echo off
rem Release build of the Qt client, staged for the installer (F7).
rem   build_release.bat [staging dir]     default: frontend\dist
rem Configures a Release build in build-release\ (Ninja), builds Quicksilver.exe
rem only (no tests), copies it into the staging folder and runs windeployqt
rem there, so the folder holds the exe plus the Qt DLLs and plugins it needs.
rem The installer copies that folder to {app} and the backend release to
rem {app}\backend. The Visual C++ runtime is NOT staged (--no-compiler-runtime);
rem the installer installs vc_redist.x64.exe.
rem Override the Qt location with QT_DIR (default C:\Qt\6.8.3\msvc2022_64) and
rem the build folder with QS_RELEASE_BUILD_DIR (default build-release).
setlocal
if "%QT_DIR%"=="" set "QT_DIR=C:\Qt\6.8.3\msvc2022_64"
if "%QS_RELEASE_BUILD_DIR%"=="" set "QS_RELEASE_BUILD_DIR=build-release"
set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"

set "STAGE=%~1"
if "%STAGE%"=="" set "STAGE=%~dp0dist"
for %%I in ("%STAGE%") do set "STAGE=%%~fI"

rem Only ever empty a folder that is a previous staging folder (has
rem Quicksilver.exe) or is empty; refuse anything else.
if exist "%STAGE%\" (
  if exist "%STAGE%\Quicksilver.exe" (
    rmdir /s /q "%STAGE%" || exit /b 1
  ) else (
    dir /b /a "%STAGE%" | findstr . >nul && (
      echo build_release: "%STAGE%" is not empty and has no Quicksilver.exe; refusing to clear it.
      exit /b 1
    )
  )
)

cmake -S . -B "%QS_RELEASE_BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%QT_DIR%" -DQS_DEPLOY_QT=OFF || exit /b 1
cmake --build "%QS_RELEASE_BUILD_DIR%" --target Quicksilver || exit /b 1

if not exist "%STAGE%\" mkdir "%STAGE%" || exit /b 1
copy /y "%QS_RELEASE_BUILD_DIR%\Quicksilver.exe" "%STAGE%\" >nul || exit /b 1
"%QT_DIR%\bin\windeployqt.exe" --release --no-translations --no-compiler-runtime --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw --verbose 0 "%STAGE%\Quicksilver.exe" || exit /b 1

rem Nothing debug may ship: no PDBs, no debug Qt DLLs (Qt6Cored.dll etc.; no
rem release Qt6 module name ends in d). Plugins can't be told apart by name
rem (qschannelbackend.dll), but windeployqt --release takes them from the
rem same build as the modules.
set "BAD="
for /r "%STAGE%" %%F in (*.pdb *.ilk) do set "BAD=%%F"
for /r "%STAGE%" %%F in (Qt6*d.dll) do set "BAD=%%F"
if defined BAD (
  echo build_release: debug file staged: %BAD%
  exit /b 1
)
echo Staged in %STAGE%
exit /b 0
