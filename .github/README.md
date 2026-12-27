<p align="center">
  <img src="../menu/deck-banner.png" alt="Deckwalk" width="256" height="128">
</p>

# KOTOR II for New Nintendo 3DS

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/4280-star-wars-knights-of-the-old-republic-ii-the-sith-lords/)

Deckwalk is an unofficial port of *Star Wars: Knights of the Old Republic II – The Sith Lords* for **New 3DS, New 3DS XL and New 2DS XL**. Play the English PC campaign with or without The Sith Lords Restored Content Mod (TSLRCM).

**[First install](#installation)** · **[Update only](#updating-deckwalk)** · [QR codes](https://github.com/Lyaguf/kotor-2-3ds/releases/latest) · [Report a bug](https://github.com/Lyaguf/kotor-2-3ds/issues/new)

> The CIA installs the engine, not the game. You'll need your own English PC copy of KOTOR II to prepare the SD card. You don't need to compile anything.

## Screenshots

Captured in Azahar with both 3DS screens visible. Select a screenshot to view it at full size.

<p align="center">
  <img src="screenshots/ebon-hawk.png" width="32%" alt="T3-M4 in the Ebon Hawk's main hold, with the minimap and party on the touch screen">
  <img src="screenshots/character-creation.png" width="32%" alt="Choosing the Exile's portrait and Jedi class">
  <img src="screenshots/peragus.png" width="32%" alt="A medical officer's recording on Peragus, with dialogue on the touch screen">
</p>

### Party combat

The top screen shows the fight. On the touch screen, select an enemy, switch party members or queue attacks while paused.

<p align="center">
  <img src="screenshots/telos-crossfire.png" width="32%" alt="Blaster fire between the party and three HK-50s on Citadel Station">
  <img src="screenshots/dantooine-ambush.png" width="32%" alt="The Dantooine ambush paused with Flurry and Attack queued against an HK-50">
  <img src="screenshots/dxun-zakkeg.png" width="32%" alt="Atton, the Exile and Kreia facing a Zakkeg in the Dxun jungle">
</p>

<details>
<summary>Equipment, quest journal and area map</summary>

<p align="center">
  <img src="screenshots/equipment.png" width="32%" alt="T3-M4's equipment with the droid shock arm selected">
  <img src="screenshots/journal.png" width="32%" alt="The journal entry for Save the Ebon Hawk">
  <img src="screenshots/area-map.png" width="32%" alt="The Ebon Hawk's interior map and zoom controls">
</p>

</details>

## Installation

### 1. Prepare the game on Windows

Download **Source code (zip)** from the [latest release](https://github.com/Lyaguf/kotor-2-3ds/releases/latest) and extract it. This archive contains the converter, `prepare.cmd`.

Install [Python 3.12](https://www.python.org/downloads/windows/) and run this in Command Prompt:

```bat
python -m pip install numpy Pillow miniaudio av
```

Drag the KOTOR II installation folder onto `prepare.cmd`. Choose the folder containing `chitin.key`, not the game executable. Wait for the converter to finish creating the `3ds` folder.

<details>
<summary>Using TSLRCM or Python 3.13 and newer</summary>

The converter detects the [English Steam Workshop edition of TSLRCM](https://steamcommunity.com/sharedfiles/filedetails/?id=485537937) automatically. If you keep the mod in a separate folder, open Command Prompt in the extracted folder and pass both paths:

```bat
prepare.cmd "D:\Games\KOTOR II" "D:\Mods\TSLRCM"
```

For Python 3.13 or newer, also run `python -m pip install audioop-lts` before conversion.

</details>

### 2. Copy the files to your SD card

Merge the generated `3ds` folder into the root of your SD card. For sound, dump the DSP firmware from your own console. The layout should look like this:

```text
SD:/3ds/
├── Deckwalk/
│   ├── scene.bin
│   ├── audio/
│   └── movies/
└── dspfirm.cdc
```

### 3. Install Deckwalk

Open **FBI → Remote Install → Scan QR Code** and scan the **First install** QR on the [release page](https://github.com/Lyaguf/kotor-2-3ds/releases/latest). Alternatively, copy [Deckwalk.cia](https://github.com/Lyaguf/kotor-2-3ds/releases/latest/download/Deckwalk.cia) to your SD card and install it with FBI. Launch **Deckwalk** from the HOME Menu. The installer already includes the latest engine.

## Updating Deckwalk

Keep Deckwalk installed. Back up `SD:/3ds/Deckwalk/` first. The update uses your existing game files, TSLRCM, language packs and saves. **Do not rerun `prepare.cmd`** or download the source archive.

- **On the console:** In FBI, scan the **Update** QR on the [latest release](https://github.com/Lyaguf/kotor-2-3ds/releases/latest).
- **On a computer:** Download [Deckwalk-Update.cia](https://github.com/Lyaguf/kotor-2-3ds/releases/latest/download/Deckwalk-Update.cia) or keep [update.py](https://github.com/Lyaguf/kotor-2-3ds/releases/latest/download/update.py) and run `python update.py` each time. It checks GitHub's SHA-256 and saves just the latest update beside the script. To save directly to a mounted SD card, run `python update.py E:\\` with your drive letter. Python 3.10+ is enough; no converter packages are needed.

Install **Deckwalk-Update.cia** with FBI and launch the original HOME icon. Updates are cumulative. Keep using the update CIA for later releases: reinstalling the base CIA alone can leave an older update active. This update is for **Deckwalk** only, not EbonHawk or the `.3dsx` build.

## Controls

| Action | Control |
| --- | --- |
| Move / run | Circle Pad / hold **B** while moving |
| Look around / switch camera | C Stick / **SELECT** |
| Interact / cycle targets | **A** / D-pad right |
| Journal / inventory | **X** / **Y** |
| Map / character | **ZL** / **ZR** |
| Pause combat | **L** |
| Switch party member | Tap a companion on the lower screen |
| Save, load or change settings | **START** |

## Optional setup

<details>
<summary>Русский текст и озвучка</summary>

Сначала подготовьте файлы из английской версии игры. Для перевода кампании нужен русский `dialog.tlk` от той же версии игры и мода. Если вы играете с TSLRCM, подойдёт [русская версия мода от Drazgar](https://tesall.club/files/file/11160-the-sith-lords-restored-content-mod/). Держите её отдельно от английской установки.

Откройте командную строку в папке с `prepare.cmd` и укажите путь к своему `dialog.tlk`:

```bat
python tools\language.py --scene 3ds\Deckwalk\scene.bin --tlk "D:\Russian\dialog.tlk" --language ru
```

Скопируйте папку `3ds\Deckwalk\languages` в `SD:/3ds/Deckwalk/` и выберите **Language → Русский** в главном меню. Без `ru.dwl` переведены только интерфейс и часть пролога. Для реплик, которые хранятся в самом моде, а не в `dialog.tlk`, можно добавить `--inline path.json` со словарём переводов в UTF-8.

По умолчанию озвучка английская. Если у вас есть русская озвучка, подготовьте её отдельно и скопируйте новые файлы из `audio` в одноимённую папку на SD-карте:

```bat
python tools\soundtrack.py --voice-source "D:\Russian\StreamVoice" --language ru --output 3ds\Deckwalk\audio
```

</details>

<details>
<summary>Build the engine from source</summary>

The 3DS engine and shader live in `src/`, PC data converters in `tools/`, and CIA packaging in `packaging/`. Native test drivers and their Python runners are in `tests/`.

Install Python 3.10+, Docker with Linux containers, [bannertool 1.2.3](https://github.com/carstene1ns/3ds-bannertool/releases/tag/1.2.3) and [makerom 0.19](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.19.0). Put both packaging tools on your PATH, then run `python packaging/release.py` from the repository root. The outputs are `build/Deckwalk.cia` and `build/Deckwalk-Update.cia`. Building the engine does not require game files.

Merges to `main` build the engine without publishing. To release it, open [Actions → Publish Deckwalk](https://github.com/Lyaguf/kotor-2-3ds/actions/workflows/release.yml), select **Run workflow**, choose `main`, check **Publish a new release**, and click **Run workflow**. GitHub tags the selected commit with the next available version and publishes both CIAs, their QR codes, `update.py` and checksums. Leave the box unchecked for a test build.

Maintainers can also push a `vMAJOR.0.PATCH` tag. The version must be at least `VERSION` in `packaging/release.py`. After patch 15, the next version is the next major with patch 0.

</details>

## Compatibility and bug reports

This port is still in development. Scripted tests reach the ending, but not every quest branch, cutscene or minigame has been checked on hardware.

When [reporting an issue](https://github.com/Lyaguf/kotor-2-3ds/issues/new), include the Deckwalk version, console or emulator, language, mods, location and steps to reproduce it. Please don't upload game files or saves.

## License

Deckwalk's original code and tools are [MIT licensed](https://github.com/Lyaguf/kotor-2-3ds/blob/main/LICENSE). [Third-party components](https://github.com/Lyaguf/kotor-2-3ds/tree/main/notices) retain their own licenses. The license does not cover the game, TSLRCM, third-party translations or firmware.
