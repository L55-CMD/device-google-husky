@echo off
setlocal enabledelayedexpansion
REM Ubuntu Touch for Pixel 8 Pro (husky) — one-shot installer (Windows)
REM Downloads the v1.0 release assets, verifies checksums, flashes everything,
REM then pushes the Android container image from recovery.
REM
REM Prerequisites:
REM   - Pixel 8 Pro with unlocked bootloader, booted into the Android 16 base
REM     (LineageOS 23 or stock), USB cable connected
REM   - fastboot.exe + adb.exe in PATH (Android platform-tools)
REM   - ~7 GB free disk space
REM
REM Double-click this file, or run from a terminal:
REM   flash-all.bat             (interactive)
REM   flash-all.bat --no-download   (assets already in this folder)

cd /d "%~dp0"
set "RELEASE_BASE=https://github.com/L55-CMD/ubuntu-touch-pixel-8-pro/releases/download/v1.0"

where fastboot.exe >nul 2>nul || (echo ERROR: fastboot.exe not found in PATH. Install Android platform-tools. & exit /b 1)
where adb.exe >nul 2>nul || (echo ERROR: adb.exe not found in PATH. Install Android platform-tools. & exit /b 1)

echo === Ubuntu Touch v1.0 for Pixel 8 Pro - installer ===
echo.

if /i not "%~1"=="--no-download" (
  echo [1/6] Downloading release assets...
  for %%F in (boot-images.zip super.img.part-aa super.img.part-ab super.img.part-ac android-rootfs.img SHA256SUMS MANIFEST.txt) do (
    if exist "%%F" (echo   have %%F) else (
      echo   fetching %%F ...
      curl.exe -fSL -C - --retry 3 -o "%%F" "%RELEASE_BASE%/%%F" || (echo Download failed for %%F & exit /b 1)
    )
  )
) else (
  echo [1/6] Skipping download ^(--no-download^)
)

echo [2/6] Verifying checksums...
powershell -NoProfile -Command "$ok=$true; Get-Content SHA256SUMS | ForEach-Object { $h,$f = ($_ -split '\s+',2); $a=(Get-FileHash $f -Algorithm SHA256).Hash.ToLower(); if ($a -ne $h.ToLower()) { Write-Output ('MISMATCH: ' + $f); $ok=$false } }; if (-not $ok) { exit 1 } else { Write-Output 'all checksums OK' }" || (echo CHECKSUM FAILED & exit /b 1)

echo [3/6] Assembling super.img...
copy /y /b super.img.part-aa + super.img.part-ab + super.img.part-ac super.img >nul || (echo assembly failed & exit /b 1)
dir super.img

echo [4/6] Rebooting the phone into fastboot...
adb reboot bootloader
if errorlevel 1 (
  echo Could not reach device over adb.
  echo Power+Volume Down to enter fastboot manually, then re-run with --no-download
  exit /b 1
)
fastboot devices >nul 2>nul
timeout /t 8 >nul

set /p "ERASE=Erase userdata? Fresh installs: Y. Updating existing UT: N. [y/N] "
if /i "%ERASE%"=="y" (set "DO_ERASE=1") else (set "DO_ERASE=0")

echo [5/6] Flashing boot images + super ^(this takes a few minutes^)...
powershell -NoProfile -Command "Expand-Archive -Force boot-images.zip boot-images" || (echo unzip failed & exit /b 1)
fastboot flash boot boot-images\boot.img || exit /b 1
fastboot flash dtbo boot-images\dtbo.img || exit /b 1
fastboot flash init_boot boot-images\init_boot.img || exit /b 1
fastboot flash vendor_boot boot-images\vendor_boot.img || exit /b 1
fastboot flash vendor_kernel_boot boot-images\vendor_kernel_boot.img || exit /b 1
fastboot flash super super.img || exit /b 1
if "%DO_ERASE%"=="1" fastboot erase userdata

echo [6/6] Pushing the Android container image ^(recovery^)...
fastboot reboot recovery
echo   Waiting for recovery + adb ^(up to 120 s^)...
adb wait-for-recovery
timeout /t 8 >nul
adb push android-rootfs.img /userdata/ || (echo rootfs push failed - boot recovery manually and push android-rootfs.img to /userdata/ & exit /b 1)
adb reboot

echo.
echo === Done. The phone will boot into Ubuntu Touch. ===
echo First boot takes 2-5 minutes. If the screen stays black for longer,
echo see 'Known issues' in the README ^(defect #17 workaround^).
pause
