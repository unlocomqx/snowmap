@echo off
setlocal EnableExtensions

set "STEAM_BIN=C:\Program Files (x86)\Steam\steamapps\common\SnowRunner\Sources\Bin"
set "EPIC_BIN=C:\Program Files\Epic Games\SnowRunner\Sources\Bin"

echo Select platform:
echo 1) Steam
echo 2) Epic Games
echo 3) Other folder
choice /C 123 /N /M "Choice: "
if errorlevel 3 (
  set /p "TARGET=Path to SnowRunner\Sources\Bin: "
) else if errorlevel 2 (
  set "TARGET=%EPIC_BIN%"
) else (
  set "TARGET=%STEAM_BIN%"
)

if not exist "%TARGET%\SnowRunner.exe" (
  echo SnowRunner.exe not found in "%TARGET%"
  pause
  exit /b 1
)

copy /Y "%~dp0SnowMap.asi" "%TARGET%\" >nul || goto :fail
copy /Y "%~dp0dinput8.dll" "%TARGET%\" >nul || goto :fail
if not exist "%TARGET%\SnowMap" mkdir "%TARGET%\SnowMap"
echo Installed to "%TARGET%"
pause
exit /b 0

:fail
echo Copy failed. Close the game and run this as administrator if needed.
pause
exit /b 1
