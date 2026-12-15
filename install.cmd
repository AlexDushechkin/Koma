@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
echo Koma 0.9.1 - reMarkable Paper Pure
echo Close Koma on the tablet before proceeding.
where ssh.exe >nul 2>nul || goto fail
where tar.exe >nul 2>nul || goto fail
for %%F in (DejaVuSans-Bold.ttf DejaVuSans.ttf DejaVuSerif-Bold.ttf DroidSansFallbackFull.ttf external.manifest.json icon.png koma) do if not exist "app\%%F" goto fail
set "device="
set /p "device=Enter reMarkable IP address: "
if not defined device exit /b 1
powershell.exe -NoProfile -NonInteractive -Command "if ($env:device -notmatch '^[0-9]{1,3}(\.[0-9]{1,3}){3}$' -or -not ($env:device -as [ipaddress])) { exit 1 }"
if errorlevel 1 goto fail
for %%F in ("app\koma") do set "bytes=%%~zF"
set "digest="
for /f %%H in ('powershell.exe -NoProfile -NonInteractive -Command "(Get-FileHash -LiteralPath .\app\koma -Algorithm SHA256).Hash.ToLowerInvariant()"') do set "digest=%%H"
if not defined digest goto fail
tar.exe -cf - -C app DejaVuSans-Bold.ttf DejaVuSans.ttf DejaVuSerif-Bold.ttf DroidSansFallbackFull.ttf external.manifest.json icon.png koma | ssh.exe -T -o ConnectTimeout=10 -o StrictHostKeyChecking=accept-new "root@%device%" "set -eu; cd /home/root/xovi/exthome/appload; test ! -L koma; if test -e koma; then test -f koma/koma || exit 1; fi; if pidof koma >/dev/null 2>&1; then echo Close-Koma-first; exit 1; fi; tmp=$(mktemp -d ./koma-install.XXXXXX); trap 'rm -rf $tmp' EXIT; tar -xf - -C $tmp; test $(wc -c < $tmp/koma) -eq %bytes%; if command -v sha256sum >/dev/null 2>&1; then set -- $(sha256sum $tmp/koma); test $1 = %digest% || exit 1; fi; chmod 755 $tmp/koma; if test ! -e /home/root/manga && test -d /home/root/Manga && test ! -L /home/root/Manga; then mv /home/root/Manga /home/root/manga; fi; mkdir -p koma /home/root/manga; for f in DejaVuSans-Bold.ttf DejaVuSans.ttf DejaVuSerif-Bold.ttf DroidSansFallbackFull.ttf external.manifest.json icon.png; do test -s $tmp/$f; mv -f $tmp/$f koma/$f; done; mv -f $tmp/koma koma/koma; echo Installed. Open Koma in AppLoad."
if errorlevel 1 goto fail
pause
exit /b 0
:fail
echo Install failed. Check the extracted ZIP, IP, Windows OpenSSH, tar and AppLoad.
pause
exit /b 1
