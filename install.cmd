@echo off
setlocal DisableDelayedExpansion
cd /d "%~dp0"
set "device="
set /p "device=Enter reMarkable IP address: "
if not defined device exit /b 1
where ssh.exe >nul 2>nul || goto missing
where tar.exe >nul 2>nul || goto missing
if not exist "app\koma" goto missing
if not exist "app\external.manifest.json" goto missing
echo Installing Koma on %device%. Close Koma before updating.
tar.exe -cf - -C app . | ssh.exe -o ConnectTimeout=10 -T "root@%device%" "set -eu; cd /home/root/xovi/exthome/appload || exit 1; test ! -L koma; if test -e koma; then test -f koma/koma || exit 1; fi; if test ! -e /home/root/manga && test -d /home/root/Manga && test ! -L /home/root/Manga; then mv /home/root/Manga /home/root/manga; fi; mkdir -p koma /home/root/manga; tar -xf - -C koma; chmod 755 koma/koma; test -s koma/external.manifest.json; echo 'Koma installed. Open AppLoad.'"
if errorlevel 1 goto failed
pause
exit /b 0
:missing
echo Extract the entire ZIP. Windows OpenSSH and tar.exe are required.
goto failed
:failed
echo Install failed. Check Wi-Fi, SSH and AppLoad.
pause
exit /b 1
