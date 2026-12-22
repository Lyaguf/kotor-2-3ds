"""Run ARM quest logic under Azahar on Windows (requires pywin32 and Docker).

Use the vanilla/restored fixtures prepared by paths.py. Each worker uses a
private portable profile, never a player's installed titles or save directory.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

import win32con
import win32event
import win32file

from paths import CHAPTERS, HERE, scenario_sources

OUT = 'build/quest-arm'
CASES = sorted(p.stem[7:] for p in (HERE / 'tests').glob('quests_*.c'))


def build(cases):
    image = re.search(r'devkitpro/devkitarm@sha256:[0-9a-f]+', (HERE / 'build.cmd').read_text())[0]
    rules = ['include Makefile', f'Q := {OUT}', 'CFLAGS += -Isrc -UNDEBUG',
             '$(Q)/%.o: %.c $(HEADERS) $(wildcard tests/*.h) Makefile tests/azahar.py',
             '\t@mkdir -p $(@D)', '\t$(CC) $(CFLAGS) -c $< -o $@',
             '$(Q)/tests/paths.o: CFLAGS += -Dmain=questMain',
             '$(Q)/%.3dsx:',
             '\t$(CC) $(CFLAGS) $^ -specs=3dsx.specs -Wl,--gc-sections,--wrap=tmpfile,--wrap=abort,--wrap=__assert_func -L$(CTR)/lib -lcitro3d -lctru -lm -o $@.elf',
             '\t3dsxtool $@.elf $@']
    for case in cases:
        sources = scenario_sources(case) + ['tests/azahar', 'src/language', 'src/cast', 'src/soundtrack']
        if case in CHAPTERS:
            # Standalone chapters export e.g. tutorialCases, while campaign
            # links those same objects alongside its own cases() entry point.
            sources.remove('tests/paths')
            sources.append(f'paths-{case}')
            rules.extend([f'$(Q)/paths-{case}.o: tests/paths.c $(HEADERS) $(wildcard tests/*.h) tests/azahar.py Makefile',
                          '\t@mkdir -p $(@D)',
                          f'\t$(CC) $(CFLAGS) -Dmain=questMain -Dcases={case}Cases -c $< -o $@'])
        rules.append(f'$(Q)/{case}.3dsx: ' + ' '.join(f'$(Q)/{s}.o' for s in sources))
    subprocess.run(['docker', 'run', '--rm', '-i', '-v', f'{HERE}:/project', '-w', '/project', image,
                    'make', '-s', '-j4', '-f', '-', *(f'{OUT}/{case}.3dsx' for case in cases)],
                   cwd=HERE, input=('\n'.join(rules) + '\n').encode(), check=True)


def launch(exe, image, sd, timeout):
    # Azahar's GUI stays open after svcExitProcess. Wait for the guest to flush
    # the result and publish its completion file, or fail on exit/timeout.
    done = sd / 'done'
    done.unlink(missing_ok=True)
    event = win32file.FindFirstChangeNotification(str(sd), False, win32con.FILE_NOTIFY_CHANGE_FILE_NAME)
    try:
        with subprocess.Popen([exe, image], cwd=exe.parent, stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL) as process:
            try:
                deadline = time.monotonic() + timeout
                while not done.exists():
                    left = max(0, int((deadline - time.monotonic()) * 1000))
                    status = win32event.WaitForMultipleObjects([event, int(process._handle)], False, left)
                    if status == win32event.WAIT_TIMEOUT:
                        return 'timeout'
                    if status == win32event.WAIT_OBJECT_0 + 1:
                        return 0 if done.exists() else 'exited without result'
                    win32file.FindNextChangeNotification(event)
                return 0
            finally:
                process.terminate()
    finally:
        win32file.FindCloseChangeNotification(event)


def worker(args, runs):
    failed = []
    with tempfile.TemporaryDirectory(dir=HERE / OUT) as profile:
        root = Path(profile)
        for path in args.emulator.parent.iterdir():
            if path == args.emulator or path.suffix.lower() == '.dll':
                shutil.copyfile(path, root / path.name)
        shutil.copytree(args.emulator.parent / 'plugins', root / 'plugins')
        config = root / 'user/config'
        config.mkdir(parents=True)
        (config / 'qt-config.ini').write_text('[UI]\nfirstStart\\default=false\nfirstStart=false\n'
                                             'confirmClose\\default=false\nconfirmClose=false\n'
                                             'check_for_update_on_start\\default=false\ncheck_for_update_on_start=false\n'
                                             '[Renderer]\nuse_vsync\\default=false\nuse_vsync=false\n'
                                             'frame_limit\\default=false\nframe_limit=0\n')
        sd = root / 'user/sdmc/quest-tests'
        sd.mkdir(parents=True)
        for edition in {edition for edition, _ in runs}:
            for ext in ('plt', 'sheets', 'skirmish', 'cards', 'swoop', 'turret', '001ebo.nav', '101per.nav'):
                shutil.copyfile(args.folder / f'{edition}.{ext}', sd / f'{edition}.{ext}')
        result = sd / 'result.log'
        for edition, case in runs:
            name = f'{edition}-{case}'
            result.unlink(missing_ok=True)
            (sd / 'edition.txt').write_text(edition, encoding='ascii')
            status = launch(root / args.emulator.name, HERE / OUT / f'{case}.3dsx', sd, args.timeout)
            data = result.read_bytes() if result.exists() else b''
            if status or not re.search(rb'(?m)^\d+ objective assertions passed\s*\Z', data):
                failed.append(name)
                data += f'\nFailed (emulator status: {status})\n'.encode()
            (args.logs / f'{name}.log').write_bytes(data)
            print(name, data.decode(errors='replace').strip().splitlines()[-1], flush=True)
    return failed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--emulator', type=Path, required=True, help='Portable azahar.exe')
    parser.add_argument('--folder', type=Path, required=True, help='paths.py fixture directory')
    parser.add_argument('--logs', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=1)
    parser.add_argument('--timeout', type=int, default=120, help='Seconds per scenario')
    parser.add_argument('--version', choices=['vanilla', 'restored', 'both'], default='both')
    parser.add_argument('cases', choices=['all', *CASES], nargs='+')
    args = parser.parse_args()
    if args.jobs < 1 or args.timeout < 1:
        parser.error('Jobs and timeout must be positive')
    cases = CASES if 'all' in args.cases else list(dict.fromkeys(args.cases))
    build(cases)
    args.logs.mkdir(parents=True, exist_ok=True)
    versions = ('restored', 'vanilla') if args.version == 'both' else [args.version]
    runs = [(version, case) for case in cases for version in versions]
    jobs = min(args.jobs, len(runs))
    with ThreadPoolExecutor(jobs) as pool:
        results = [pool.submit(worker, args, runs[i::jobs]) for i in range(jobs)]
        failures = [name for result in results for name in result.result()]
    if failures:
        raise SystemExit('Failed: ' + ', '.join(failures))


if __name__ == '__main__':
    main()
