"""Exercise native skinning, live equipment and streaming with installed PC resources."""
from argparse import ArgumentParser
from pathlib import Path
import shutil
from struct import pack
import subprocess
import sys
import tempfile

import numpy as np

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from cast import write_cast
from fighters import Fighters, START
from pack import decode
from resources import Resources
from story import localized


def reference(res, out):
    # Independent reference: the existing PC combat baker evaluates the whole
    # hierarchy as numpy matrices and uses the original float skin weights.
    fighter = Fighters(res, decode)
    row = fighter.appearances[136]
    body = fighter._model(row['modela'])
    head = fighter._model(fighter.heads[int(row['normalhead'])]['head'])
    clips = fighter._clips(body, 8, False)
    pose = body.pose(clips)
    face = head.pose(clips, pose['headhook'])
    for model, transforms in ((body, pose), (head, face)):
        vertices = np.concatenate([frames[START[4]+5] for _, _, _, frames in
                                   model.meshes(res, transforms, '')], axis=0)
        out.write(pack('<I', len(vertices)))
        out.write(vertices.astype('<f', copy=False))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, default=HERE.parent)
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply a native C11 compiler or Zig with --cc')
    compiler = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        compiler.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE/'tests') as temp:
        folder = Path(temp)
        exe = folder/('cast.exe' if sys.platform == 'win32' else 'cast')
        subprocess.run([*compiler, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                        HERE/'tests'/'cast_test.c', '-lm', '-o', exe], check=True)
        res = Resources(args.game, args.mod)
        archive = folder/'cast.bin'
        with archive.open('wb') as out:
            out.write(b'prefix!')
            size = write_cast(out, res, decode, localized)
            assert out.tell() == 7+size and size <= 400*1024*1024
            assert res.area == '001ebo'
            out.write(b'end')
        expected = folder/'walk.bin'
        with expected.open('wb') as out:
            reference(res, out)
        subprocess.run([exe, archive, expected], check=True)


if __name__ == '__main__':
    main()
