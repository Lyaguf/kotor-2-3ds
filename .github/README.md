# Deckwalk — KOTOR II on New Nintendo 3DS

An unofficial homebrew engine and PC data converter for *Knights of the Old Republic II: The Sith Lords*. Targets New 3DS and New 2DS XL. Supports the English PC game and TSLRCM. This is a work in progress, not an official release or a guarantee that every quest, cutscene or mod works.

**[Download Deckwalk.cia](https://github.com/Lyaguf/kotor-2-3ds/releases/latest/download/Deckwalk.cia)** or open [the latest release](https://github.com/Lyaguf/kotor-2-3ds/releases/latest) and scan its QR code with **FBI → Remote Install → Scan QR Code**. The CIA contains the engine only. First install? Prepare your SD card below.

## Install

1. Install your own English PC copy. For restored content use a matching English TSLRCM installation. Keep different language editions separate.
2. Download **Source code (zip)** from the same GitHub release and extract it on your PC. It includes the conversion tools; no compilation is needed. Install Python 3.12 and run `python -m pip install numpy Pillow miniaudio av` (also install `audioop-lts` for Python 3.13+).
3. Drag the PC game folder containing `chitin.key` onto `prepare.cmd`. It detects English Steam Workshop TSLRCM. For a separate mod folder run `prepare.cmd "path to game" "path to TSLRCM"`. Allow room for the converted campaign, movies and audio.
4. Copy the resulting `3ds` folder to the SD root. Keep `/3ds/Deckwalk/scene.bin`, `movies/` and `audio/` there even when installing the CIA. For sound, dump your own system's DSP firmware to `/3ds/dspfirm.cdc`.
5. Install `Deckwalk.cia` or scan the release QR with FBI, then launch Deckwalk from the HOME Menu. Back up `/3ds/Deckwalk/` before upgrading. Keep the same PC and mod versions for existing saves.

The Circle Pad moves, the C Stick aims the camera, A interacts and START opens options. Read a terminal result, then press A or tap Continue for the command list. Tap a command to highlight it and tap again to confirm.

## Русский текст

Для перевода кампании нужен собственный `dialog.tlk` от той же версии игры и модификации, например [русской TSLRCM от Drazgar](https://tesall.club/files/file/11160-the-sith-lords-restored-content-mod/). Не устанавливайте русскую версию поверх английской. Сначала подготовьте данные из английской версии. Из папки распакованного архива выполните:

```bat
python language.py --scene 3ds\Deckwalk\scene.bin --tlk "D:\Russian\dialog.tlk" --language ru
```

Скопируйте `3ds/Deckwalk/languages/ru.dwl` на SD-карту и выберите русский язык в настройках. Без этого файла переведены только интерфейс и часть пролога. Для реплик, записанных непосредственно в файлах мода, можно добавить `--inline path.json` (словарь английских строк и их переводов в UTF-8). Имена сверены с [русской Вукипедией](https://starwars.fandom.com/ru/wiki/Митра_Сурик). По умолчанию озвучка английская. Свою дорожку можно подготовить отдельно:

```bat
python soundtrack.py --voice-source "D:\Russian\StreamVoice" --language ru --output 3ds\Deckwalk\audio
```

## Build and release

Use Python 3.10+, Docker (Linux containers), [bannertool 1.2.3](https://github.com/carstene1ns/3ds-bannertool/releases/tag/1.2.3) and [makerom 0.19](https://github.com/3DSGuy/Project_CTR/releases/tag/makerom-v0.19.0) on PATH. Run `python release.py` from the source directory. No PC game files are needed for this build. The workflow builds on `main` and on manual dispatch. Push a matching `vMAJOR.0.PATCH` tag after updating `VERSION` in `release.py` to publish a GitHub Release.

## License

Deckwalk's original code and tools are available under the [MIT License](../LICENSE). Keep the copyright and license notice when redistributing them. [Third-party components](../notices/) retain their own licenses. The public CIA carries these notices in RomFS.

The MIT license does not cover Star Wars, KOTOR II, TSLRCM, third-party translations or other game material. No game data, mod files, voices, system firmware or keys are included. Do not upload converted data or saves with bug reports. Report the game/mod version, language, area, steps and hardware or emulator instead.
