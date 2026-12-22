"""Exercise native skinning, live equipment and streaming with installed PC resources."""
from argparse import ArgumentParser
from io import BytesIO
from pathlib import Path
import shutil
from struct import pack, unpack
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
from cast import _Cast, write_cast
from fighters import Fighters, START
from pack import decode
from resources import Resources
from story import localized


def check_textures(res):
    out = BytesIO()
    out.write(b'prefix!')
    bank = _Cast(out, res, decode)
    # Different MDL colors can bake to the same RGB565 pixels. A white
    # RGBA5551 image also has all bits set, but needs its own format.
    for value in (1., 0., 254/255):
        bank._material(pack('<60x3f', value, value, value), 0, 'missing_bitmap', '')
    bank._image('mask', Image.new('RGBA', (8, 8), 'white'), True)
    entries = [unpack('<I4H', entry) for entry in bank.tex_index]
    white, black, other, mask = entries
    assert white == other and white[0] != black[0]
    assert mask[0] != white[0] and mask[3] == 1
    raw = out.getbuffer()[7:]
    assert raw[white[0]:white[0]+128] == bytes([255])*128
    assert raw[black[0]:black[0]+128] == bytes(128)
    assert len(raw) == 28+3*128
    del raw
    for ref, glow in [('plc_frcdist02', 1), ('plc_frcdist01', 1), ('plc_marker1', 0)]:
        index = bank._texture(ref)
        assert index and unpack('<I4H', bank.tex_index[index-1])[-1] == glow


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
        check_textures(res)
        archive = folder/'cast.bin'
        with archive.open('w+b') as out:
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
