"""Convert local PC audio for Deckwalk. Output is the SD card's 3ds/Deckwalk/audio directory."""
from argparse import ArgumentParser
from collections import deque
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path
from struct import Struct
from typing import NamedTuple
import sys

import audioop
import miniaudio

from module import fields, table
from resources import Resources


# The three sorted clip tables are independent: e.g. StreamSounds and StreamMusic
# have some of the same names. Offsets and frame counts never span two parts.
HEADER = Struct('<4s9I')
CLIP = Struct('<20s3I')
AREA = Struct('<12s6I')
TRACK = Struct('<20s20s')
ALIEN = Struct('<16s')
CUE = Struct('<20s3I')
SAMPLE = Struct('<20s')
SHARD_BYTES = 512 << 20
VOICE, EFFECT, MUSIC = range(3)
FORMATS = ((22050, 1), (22050, 1), (32000, 2))
EXTENSIONS = {'.mp3', '.wav', '.ogg', '.flac'}


def name(text, size=20):
    value = text.lower().encode('ascii')
    if len(value) >= size or b'\0' in value:
        raise ValueError(f'Invalid audio identifier: {text!r}')
    return value


def files(folder):
    return {p.stem.lower(): p for p in sorted(folder.rglob('*'))
            if p.suffix.lower() in EXTENSIONS and p.is_file()}


def sources(res):
    # None denotes a KEY/BIF WAV, loaded on demand, not kept in memory.
    groups = [{}, {ref: None for ref, kind in res.keys if kind == 4}, {}]
    for root in res.roots:
        folders = {p.name.lower(): p for p in root.iterdir() if p.is_dir()}
        for group, folder in zip(groups, ('streamvoice', 'streamsounds', 'streammusic')):
            if folder in folders:
                group.update(files(folders[folder]))
    for (ref, kind), path in res.overrides.items():
        if kind == 4:
            for group in groups:
                if group is groups[EFFECT] or ref in group:
                    group[ref] = path
    if not groups[VOICE] or not groups[MUSIC]:
        raise FileNotFoundError(f'Missing StreamVoice or StreamMusic in {res.game}')
    return groups


class Score(NamedTuple):
    areas: tuple = ()
    tracks: tuple = ()
    aliens: tuple = ()
    cues: tuple = ()
    sounds: tuple = ()


def score(res):
    rows = table(res, 'ambientmusic')
    tracks = [TRACK.pack(name(row['resource']), name(row['stinger1'])) for row in rows]
    areas, cues, sounds = [], [], []
    for ref in sorted(res.modules):
        res.select(ref)
        git = res.get(res.area, 2023)
        area = fields(git, fields(git)['areaproperties'])
        # Some PlaySound calls name a module-specific UTS playlist instead of
        # a single WAV. Preserve the order, including repeated sound entries.
        first = len(cues)
        for key in sorted(n for n, kind in res.module if kind == 2035):
            data = res.get(key, 2035)
            cue = fields(data)
            items = cue['sounds']
            if items:
                cues.append(CUE.pack(name(key), len(sounds), len(items), 0xffffffff if cue['random'] else 0))
                sounds.extend(SAMPLE.pack(name(fields(data, i)['sound'])) for i in items)
        areas.append(AREA.pack(name(ref, 12), area['musicday'], area['musicnight'],
                               area['musicbattle'], area['musicdelay'], first, len(cues) - first))
    return Score(tuple(areas), tuple(tracks), tuple(alien_voices(res)), tuple(cues), tuple(sounds))


def alien_voices(res):
    emotions = table(res, 'emotion')
    return [[ALIEN.pack(name(race.get(e['label'], ''), ALIEN.size)) for e in emotions]
            for race in table(res, 'alienvo')]


def decode(data, kind, *, sample_rate=None):
    # A dummy 8-bit RIFF with a zero-length data chunk hides an MP3 stream.
    if data.startswith(b'RIFF2\x00\x00\x00') and data[50:58] == b'data\0\0\0\0':
        data = data[58:]
    # StreamSounds and some Sounds.bif entries use the inverse disguise:
    # three silent MPEG frames precede a complete PCM wave file.
    elif data.startswith(b'\xff\xf3`\xc4') and data[470:474] == b'RIFF' and data[478:482] == b'WAVE':
        data = data[470:]
    rate, channels = FORMATS[kind]
    result = miniaudio.decode(data, nchannels=channels, sample_rate=sample_rate or rate,
                              output_format=miniaudio.SampleFormat.SIGNED16)
    if not result.num_frames:
        raise ValueError('No audio frames')
    if sys.byteorder == 'big':
        result.samples.byteswap()
    return result


def encode(audio):
    # DWA2: one signed predictor per channel followed by pairs of IMA
    # nibbles (high first), one byte per channel. Keep the true frame count
    # in the index so padding never changes a voice duration or loop point.
    pcm = memoryview(audio.samples).cast('B')
    channels = audio.nchannels
    stride = 2 * channels
    data = bytearray(stride + channels * (audio.num_frames // 2))
    data[:stride] = pcm[:stride]
    for ch in range(channels):
        mono = pcm if channels == 1 else audioop.tomono(pcm, 2, 1-ch, ch)
        first = audioop.getsample(mono, 2, 0)
        if audio.num_frames % 2:
            codes, _ = audioop.lin2adpcm(mono[2:], 2, (first, 0))
            data[stride+ch::channels] = codes
        else:
            # lin2adpcm discards an unmatched high nibble. Encode the last
            # sample twice using the state after the preceding full pairs.
            codes, state = audioop.lin2adpcm(mono[2:-2], 2, (first, 0))
            data[stride+ch:-channels:channels] = codes
            data[ch-channels] = audioop.lin2adpcm(bytes(mono[-2:]) * 2, 2, state)[0][0]
    return data


def decoded(res, groups, jobs):
    def convert(kind, ref, path):
        data = path.read_bytes() if path else res.get(ref, 4)
        try:
            return decode(data, kind)
        except (ValueError, miniaudio.DecodeError) as error:
            raise ValueError(f'Cannot decode {path or ref}: {error}') from error

    # Bound decoded PCM in flight; Executor.map would retain all 20,000 results
    # behind a single slow track. Keep disk output deterministic despite threads.
    pending = deque()
    with ThreadPoolExecutor(jobs) as pool:
        for kind, group in enumerate(groups):
            for ref, path in sorted(group.items()):
                pending.append((ref, pool.submit(convert, kind, ref, path)))
                if len(pending) >= jobs:
                    key, future = pending.popleft()
                    yield key, future.result()
        for key, future in pending:
            yield key, future.result()


def write_pack(output, language, groups, clips, metadata=Score(), limit=SHARD_BYTES):
    encoded = ((ref, audio.num_frames, encode(audio)) for ref, audio in clips)
    write_bank(output, language, groups, encoded, metadata, b'DWA2', limit)


def write_bank(output, language, groups, encoded, metadata, magic, limit=SHARD_BYTES):
    output.mkdir(parents=True, exist_ok=True)
    index = output / f'{language}.idx'
    temporary = index.with_suffix('.idx.part')
    part = None
    count = total = 0
    try:
        with temporary.open('wb') as out:
            areas, tracks, aliens, cues, sounds = metadata
            out.write(HEADER.pack(magic, *(len(g) for g in groups), len(areas), len(tracks),
                                  len(aliens), len(aliens[0]) if aliens else 0, len(cues), len(sounds)))
            for ref, frames, data in encoded:
                if len(data) > limit:
                    raise ValueError(f'{ref} exceeds one {limit}-byte audio part')
                if part is None or part.tell() + len(data) > limit:
                    if part:
                        part.close()
                    part = (output / f'{language}.{count:03d}.part').open('wb')
                    count += 1
                out.write(CLIP.pack(name(ref), count - 1, part.tell(), frames))
                part.write(data)
                total += len(data)
            out.writelines(areas)
            out.writelines(tracks)
            for race in aliens:
                out.writelines(race)
            out.writelines(cues)
            out.writelines(sounds)
    finally:
        if part:
            part.close()
    for i in range(count):
        target = output / f'{language}.{i:03d}'
        target.with_name(target.name + '.part').replace(target)
    old_parts = set()
    if index.exists():
        with index.open('rb') as previous:
            header = previous.read(HEADER.size)
            if len(header) == HEADER.size and header[:4] in (b'DWA1', b'DWA2', b'DWA3'):
                for _ in range(sum(HEADER.unpack(header)[1:4])):
                    row = previous.read(CLIP.size)
                    if len(row) != CLIP.size:
                        break
                    old_parts.add(CLIP.unpack(row)[1])
    temporary.replace(index)
    for i in old_parts:
        if count <= i <= 999:
            (output / f'{language}.{i:03d}').unlink(missing_ok=True)
    print(f'{language}: {len(groups[VOICE]):,} voices, {len(groups[EFFECT]):,} sounds, '
          f'{len(groups[MUSIC]):,} music tracks, {len(areas)} areas; '
          f'{total:,} audio bytes in {count} parts under {output}')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, help='PC game installation (English)')
    parser.add_argument('--mod', type=Path, help='Optional TSLRCM installation')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--voice-source', type=Path, help='Only convert alternate StreamVoice files')
    parser.add_argument('--language', default='en', type=str.lower, help='Two-letter code for alternate voices')
    parser.add_argument('--jobs', type=int, default=min(4, cpu_count() or 1))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be positive')
    if args.voice_source:
        if not (len(args.language) == 2 and args.language.isascii() and args.language.isalpha()
                and args.language != 'en'):
            parser.error('Specify --language with a non-English two-letter code for --voice-source')
        groups = [files(args.voice_source), {}, {}]
        if not groups[VOICE]:
            parser.error(f'No recordings found in {args.voice_source}')
        res, metadata = None, Score()
    else:
        if not args.game or args.language != 'en':
            parser.error('Use --game for English or --voice-source and --language for alternate recordings')
        res = Resources(args.game, args.mod)
        groups = sources(res)
        metadata = score(res)
    write_pack(args.output, args.language, groups, decoded(res, groups, args.jobs), metadata)


if __name__ == '__main__':
    main()
