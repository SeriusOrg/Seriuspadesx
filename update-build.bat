@echo off
rem Ztalkah: one word does it all - pull, configure, build.
rem The configure matters every time: the version stamp the game's
rem log speaks on its first line is only refreshed by it.
cd /d "%~dp0"

echo === PULL ===
git pull
if errorlevel 1 goto fail

echo === CONFIGURE ===
cmake -S . -B build
if errorlevel 1 goto fail

echo === BUILD (Release) ===
cmake --build build --config Release
if errorlevel 1 goto fail

echo.
echo === BUILD OK ===
echo Hash attendu a la ligne 1 du log du jeu (SystemMessages.log) :
git rev-parse --short=8 HEAD
echo.
pause
exit /b 0

:fail
echo.
echo === ERREUR : copie les lignes ci-dessus pour Vibe ===
pause
exit /b 1
