"""Run from new3ds with a local PC installation and a C11 compiler."""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))

from pack import decode
from resources import Resources
from story import localized
from swoop import write_swoop


class SwoopTest(unittest.TestCase):
    def test_controller_routes(self):
        game = Path(os.environ.get('KOTOR2_GAME', ROOT.parent))
        mod = os.environ.get('KOTOR2_MOD')
        compiler = shlex.split(os.environ.get('CC', 'cc'))
        with tempfile.TemporaryDirectory(dir=ROOT/'tests') as tmp:
            exe = Path(tmp)/('race.exe' if os.name == 'nt' else 'race')
            subprocess.run([*compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                            ROOT/'tests'/'swoop_test.c', '-lm', '-o', exe], check=True)
            for patch in ([None, Path(mod)] if mod else [None]):
                with self.subTest(patch=patch):
                    asset = Path(tmp)/'tracks.bin'
                    with asset.open('wb') as out:
                        out.write(b'campaign:')  # Embedded offset, not a standalone file.
                        write_swoop(out, Resources(game, patch), decode, localized)
                    subprocess.run([exe, asset], check=True)


if __name__ == '__main__':
    unittest.main()
