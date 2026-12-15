@echo off
rem Builds dist\Quicksilver-Setup.exe (PLAN.md F7):
rem   1. Release build of the Qt client + windeployqt  -> dist\stage\app
rem   2. Self-contained Elixir release (B6)             -> dist\stage\backend
rem   3. Microsoft VC++ x64 redistributable             -> dist\stage
rem   4. Inno Setup compiles installer\quicksilver.iss  -> dist\Quicksilver-Setup.exe
rem Needs: VS 2022 Build Tools, Qt 6.8.3 (QT_DIR), Elixir/Erlang, Inno Setup 6.
rem The version comes from the repo-root VERSION file (QS_VERSION overrides it).
setlocal
cd /d "%~dp0.."
set "ROOT=%CD%"
set "STAGE=%ROOT%\dist\stage"
if "%QS_VERSION%"=="" set /p QS_VERSION=<"%ROOT%\VERSION"

if exist "%STAGE%" rmdir /s /q "%STAGE%"
mkdir "%STAGE%" || exit /b 1

echo === 1/4 Qt client (Release) ===
call "%ROOT%\frontend\build_release.bat" "%STAGE%\app" || exit /b 1
if not exist "%STAGE%\app\Quicksilver.exe" (echo Quicksilver.exe was not staged & exit /b 1)

echo === 2/4 Elixir backend release ===
pushd "%ROOT%\backend"
set "MIX_ENV=prod"
call mix deps.get || (popd & exit /b 1)
rem Mix doesn't notice a VERSION-only change, so without a clean the app keeps
rem the old version and the backend reports it (0.5.1 shipped as "0.5.0" and
rem the updater kept offering 0.5.1). Clean only this app; deps stay built.
call mix clean || (popd & exit /b 1)
call mix release --overwrite --path "%STAGE%\backend" || (popd & exit /b 1)
set "MIX_ENV="
popd
if not exist "%STAGE%\backend\releases\start_erl.data" (echo backend release was not staged & exit /b 1)
if not exist "%STAGE%\backend\lib\quicksilver-%QS_VERSION%\ebin\quicksilver.app" (echo backend app is not version %QS_VERSION% & exit /b 1)

echo === 3/4 VC++ runtime ===
set "REDIST="
for /d %%D in ("C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC\14.*") do (
  if exist "%%D\vc_redist.x64.exe" set "REDIST=%%D\vc_redist.x64.exe"
)
if "%REDIST%"=="" (echo vc_redist.x64.exe not found in the VS Build Tools & exit /b 1)
copy /y "%REDIST%" "%STAGE%\vc_redist.x64.exe" >nul || exit /b 1
rem SECURITY_REVIEW #9: only bundle a redistributable that Microsoft signed.
powershell -NoProfile -Command "$s = Get-AuthenticodeSignature '%STAGE%\vc_redist.x64.exe'; if ($s.Status -ne 'Valid' -or $s.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { Write-Error ('vc_redist signature: ' + $s.Status); exit 1 }" || exit /b 1

echo === 4/4 Inno Setup ===
set "ISCC=%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" set "ISCC=C:\Program Files (x86)\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" (echo Inno Setup 6 not found & exit /b 1)
"%ISCC%" /Q "/DAppVersion=%QS_VERSION%" "/DStageDir=%STAGE%" "/DOutputDir=%ROOT%\dist" "%ROOT%\installer\quicksilver.iss" || exit /b 1

rem SECURITY_REVIEW #9: publish this checksum with the release.
powershell -NoProfile -Command "(Get-FileHash '%ROOT%\dist\Quicksilver-Setup.exe' -Algorithm SHA256).Hash.ToLower() + '  Quicksilver-Setup.exe' | Set-Content -Encoding ascii '%ROOT%\dist\Quicksilver-Setup.exe.sha256'" || exit /b 1
echo Built %ROOT%\dist\Quicksilver-Setup.exe
exit /b 0
