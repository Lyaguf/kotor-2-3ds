"""Exercise the C streamer; pass --audio and --game [--mod] to audit converted local banks."""
from argparse import ArgumentParser
from io import BytesIO
from pathlib import Path
import re
import shutil
from struct import pack
import subprocess
import sys
import tempfile
import wave
import zlib
import audioop
from struct import unpack_from

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / 'tools'))
import soundtrack as st
from module import fields, table
from resources import Resources


def recording(kind, values, wrapper=b''):
    rate, channels = st.FORMATS[kind]
    if channels == 2:
        values = [sample for v in values for sample in (v, -v)]
    data = BytesIO()
    with wave.open(data, 'wb') as out:
        out.setparams((channels, 2, rate, 0, 'NONE', 'not compressed'))
        out.writeframes(pack(f'<{len(values)}h', *values))
    return st.decode(wrapper + data.getvalue(), kind)


def fixture(folder, runner):
    # Use known PCM ramps to catch skipped, repeated or cross-clip frames. Force
    # an exact part boundary between the first and second recordings.
    sound_header = b'\xff\xf3\x60\xc4' + bytes(466)
    voice_header = b'RIFF2\0\0\0' + bytes(42) + b'data\0\0\0\0'
    groups = [
        {'line': recording(0, range(5000), voice_header), 'robot2': recording(0, [77]),
         'theme': recording(0, [125])},
        {'hit': recording(1, [90, 91], sound_header), 'alarm': recording(1, [60, 61]),
         'burst': recording(1, range(4999)),
         **{f'impact{i}': recording(1, [i+10, i+11]) for i in range(16)}},
        {'theme': recording(2, [10, 20, 30]), 'night': recording(2, [40]),
         'battle': recording(2, [50]), 'finish': recording(2, [80]*32)},
    ]
    areas = [st.AREA.pack(b'deck', 0, 1, 2, 1, 0, 1)]
    cues = [st.CUE.pack(b'machine', 0, 2, 0)]
    sounds = [st.SAMPLE.pack(b'alarm'), st.SAMPLE.pack(b'hit')]
    tracks = [st.TRACK.pack(b'theme', b''), st.TRACK.pack(b'night', b''), st.TRACK.pack(b'battle', b'finish')]
    aliens = [[st.ALIEN.pack(b'')], [st.ALIEN.pack(b'robot')]]
    clips = (item for group in groups for item in sorted(group.items()))
    metadata = st.Score(areas, tracks, aliens, cues, sounds)
    st.write_pack(folder, 'en', groups, clips, metadata, limit=2502)
    assert (folder / 'en.000').stat().st_size == 2502
    for code in ('fr', 'es'):
        voices = {'line': recording(0, [-75, -76])}
        st.write_pack(folder, code, [voices, {}, {}], voices.items())
    (folder / 'es.000').write_bytes(b'\0\0')
    subprocess.run([runner], cwd=folder, check=True)
    index = folder / 'en.idx'
    data = index.read_bytes()
    for corrupt in (b'DWA1'+data[4:], data[:-1], data[:st.HEADER.size + 20] + b'\xff'*12 + data[st.HEADER.size + 32:]):
        index.write_bytes(corrupt)
        subprocess.run([runner, 'invalid'], cwd=folder, check=True)


    index.write_bytes(data)
    clips = (item for group in groups for item in sorted(group.items()))
    st.write_pack(folder, 'en', groups, clips, metadata)
    assert not (folder / 'en.001').exists() and (folder / 'fr.000').exists()
    subprocess.run([runner], cwd=folder, check=True)


def reference(data, frames, channels):
    # Independent decoder, including the final odd nibble and channel order.
    pcm = bytearray(frames*channels*2)
    for ch in range(channels):
        initial, = unpack_from('<h', data, ch*2)
        samples, _ = audioop.adpcm2lin(data[2*channels+ch::channels], 2, (initial, 0))
        pcm[2*ch:2*ch+2] = data[2*ch:2*ch+2]
        for byte in range(2):
            pcm[2*channels+2*ch+byte::2*channels] = samples[byte:2*(frames-1):2]
    return zlib.adler32(pcm)


def script_sounds(data, module, manifest):
    # CONST string immediately followed by ACTION PlaySound (46), one argument.
    for length, ref in re.findall(rb'\x04\x05\x00(.)([\w.-]{1,19})\x05\x00\x00\x2e\x01', data, re.S):
        if length[0] == len(ref):
            manifest.write(b'3 0 0 0 ' + ref + b' ' + module.encode() + b'\n')


def campaign(game, mod, audio, runner):
    res = Resources(game, mod)
    groups = st.sources(res)
    music = table(res, 'ambientmusic')
    manifest = BytesIO()
    with (audio / 'en.idx').open('rb') as index:
        magic, v, s, m, areas, tracks, races, emotions, cues, sounds = st.HEADER.unpack(index.read(st.HEADER.size))
        assert magic == b'DWA2' and [v, s, m] == list(map(len, groups))
        assert areas == len(res.modules) and tracks == len(music)
        parts = {}
        source = None
        for kind, group in enumerate(groups):
            channels = st.FORMATS[kind][1]
            for name in sorted(group):
                ref, part, offset, frames = st.CLIP.unpack(index.read(st.CLIP.size))
                assert ref.rstrip(b'\0').decode() == name and frames > 0, name
                assert parts.get(part, 0) == offset, name
                if part not in parts:
                    if source:
                        source.close()
                    source = (audio / f'en.{part:03d}').open('rb')
                size = (2 + frames//2)*channels
                parts[part] = offset + size
                checksum = reference(source.read(size), frames, channels)
                manifest.write(f'{kind} {part} {checksum} {frames} {name.upper()}\n'.encode())
        source.close()
        for part, size in parts.items():
            assert (audio / f'en.{part:03d}').stat().st_size == size <= st.SHARD_BYTES
        playlists = []
        for key in res.keys.keys() | res.overrides.keys():
            if key[1] == 2010:
                script_sounds(res.get(*key), res.modules[0], manifest)
        for name in res.modules:
            res.select(name)
            for key, data in res.module.items():
                if key[1] == 2010:
                    script_sounds(data, name, manifest)
            git = res.get(res.area, 2023)
            source = fields(git, fields(git)['areaproperties'])
            ref, *settings = st.AREA.unpack(index.read(st.AREA.size))
            assert ref.rstrip(b'\0').decode() == name
            assert settings[:4] == [source[k] for k in ('musicday', 'musicnight', 'musicbattle', 'musicdelay')]
            first = len(playlists)
            for key in sorted(n for n, kind in res.module if kind == 2035):
                data = res.get(key, 2035)
                cue = fields(data)
                if cue['sounds']:
                    refs = [fields(data, i)['sound'].lower() for i in cue['sounds']]
                    playlists.append((key, bool(cue['random']), refs))
            assert settings[4:] == [first, len(playlists)-first]
        for row in music:
            track, stinger = st.TRACK.unpack(index.read(st.TRACK.size))
            for key, raw in (('resource', track), ('stinger1', stinger)):
                name = raw.rstrip(b'\0').decode()
                assert name == row[key] and (not name or name in groups[st.MUSIC]), name
        labels = table(res, 'emotion')
        vo = table(res, 'alienvo')
        assert races == len(vo) and emotions == len(labels)
        for race in vo:
            for e in labels:
                prefix = index.read(st.ALIEN.size).rstrip(b'\0').decode()
                assert prefix == race[e['label']]
        assert cues == len(playlists)
        entries = []
        for key, random, refs in playlists:
            raw, first, length, cursor = st.CUE.unpack(index.read(st.CUE.size))
            assert raw.rstrip(b'\0').decode() == key and random == (cursor == 0xffffffff)
            assert first == len(entries) and length == len(refs)
            entries.extend(refs)
        assert len(entries) == sounds
        for ref in entries:
            assert index.read(st.SAMPLE.size).rstrip(b'\0').decode() == ref
        assert not index.read(1)
    subprocess.run([runner, 'campaign'], input=manifest.getvalue(), cwd=audio, check=True)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default=shutil.which('cc') or shutil.which('gcc') or shutil.which('clang'))
    parser.add_argument('--game', type=Path, default=Path.cwd())
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--audio', type=Path)
    args = parser.parse_args()
    if not args.cc:
        parser.error('Supply --cc with a native C11 compiler or Zig')
    cc = [args.cc]
    if Path(args.cc).stem.lower() == 'zig':
        cc.append('cc')
    with tempfile.TemporaryDirectory(dir=HERE) as tmp:
        scratch = Path(tmp)
        runner = scratch / ('soundtrack.exe' if sys.platform == 'win32' else 'soundtrack')
        subprocess.run([*cc, '-std=c11', '-O2', '-Werror', '-Wall', '-Wextra', '-I', HERE / 'src',
                        '-DSOUNDTRACK_ROOT="."', HERE / 'src' / 'soundtrack.c',
                        Path(__file__).with_name('soundtrack_test.c'), '-o', runner], check=True)
        fixture(scratch, runner)
        if args.audio:
            campaign(args.game, args.mod, args.audio, runner)


if __name__ == '__main__':
    main()
