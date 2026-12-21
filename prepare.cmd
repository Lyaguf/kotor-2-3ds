@echo off
setlocal
cd /d "%~dp0"
echo Deckwalk - local game data preparation
echo Requires your own PC installation of Knights of the Old Republic II.
echo No game files are downloaded. Do not redistribute the converted data.
set "GAME=%~1"
if not defined GAME set /p "GAME=Enter the game folder containing chitin.key: "
set "GAME=%GAME:"=%"
if not exist "%GAME%\chitin.key" (
  echo Game folder not found. Drag the installation folder onto prepare.cmd.
  goto fail
)
echo Steam Workshop TSLRCM detected automatically for Steam installs.
echo To specify a mod folder: prepare.cmd "game folder" "TSLRCM folder"
set "MOD="
if not "%~2"=="" set MOD=--mod "%~2"
if not defined MOD if exist "%GAME%\..\..\workshop\content\208580\485537937\modules\001ebo.mod" set MOD=--mod "%GAME%\..\..\workshop\content\208580\485537937"
python -c "import numpy, PIL, miniaudio, av, audioop" >nul 2>&1 || (
  echo Install Python 3 and run: python -m pip install numpy Pillow miniaudio av
  echo For Python 3.13 and newer also run: python -m pip install audioop-lts
  goto fail
)
python tools\pack.py --game "%GAME%" %MOD% --output "3ds\Deckwalk\scene.bin" || goto fail
python tools\movies.py --game "%GAME%" %MOD% --output "3ds\Deckwalk\movies" || goto fail
python tools\soundtrack.py --game "%GAME%" %MOD% --output "3ds\Deckwalk\audio" || goto fail
echo Optional text pack: python tools\language.py --scene "3ds\Deckwalk\scene.bin" --tlk "translated\dialog.tlk" --language ru
echo Optional voices: python tools\soundtrack.py --voice-source "alternate\StreamVoice" --language ru --output "3ds\Deckwalk\audio"
echo English PC audio is the default.
echo Audio requires the DSP firmware from your system at 3ds\dspfirm.cdc.
echo Copy the 3ds folder to the root of your SD card. Keep scene.bin there even if using the CIA.
echo Launch Deckwalk with Homebrew Launcher or install cias\Deckwalk.cia on your homebrew system.
if "%~1"=="" pause
exit /b 0
:fail
if "%~1"=="" pause
exit /b 1
