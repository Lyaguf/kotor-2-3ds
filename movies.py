"""Convert local Bink movies to Deckwalk SD streams (requires av and Pillow)."""
from argparse import ArgumentParser
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from io import BytesIO
from os import cpu_count
from pathlib import Path
from struct import Struct

import av
from PIL import Image
from module import table
from resources import Resources


WIDTH, HEIGHT, RATE = 400, 240, 32000
HEADER = Struct('<4s7I')
LENGTH = Struct('<I')
GALLERY = Struct('<32sII')


def sources(game, mod=None):
    movies = {}
    for root in (game, mod):
        if root is None:
            continue
        dirs = {p.name.lower(): p for p in root.iterdir() if p.is_dir()}
        if root == game and 'movies' not in dirs:
            raise FileNotFoundError(f'No Movies folder in {game}')
        for name in ('movies', 'override'):
            if name in dirs:
                for path in dirs[name].iterdir():
                    if path.suffix.lower() == '.bik':
                        movies[path.stem.lower()] = path
    if not movies:
        raise FileNotFoundError(f'No Bink movies in {game}')
    return movies


def write_gallery(resources, movies, folder):
    # Movie filenames live in the 2DA row labels, not its data columns.
    resources.select_global()
    data = resources.get('movies', 2017)
    rows = table(resources, 'movies')
    start = data.index(0, 9) + 5
    names = data[start:].split(b'\t', len(rows))
    records = sorted(zip(names, rows), key=lambda pair: int(pair[1]['order']))
    index = {}
    for raw, row in records:
        name = raw.decode('ascii').lower()
        if name in movies:
            index[name] = int(row['strrefname']), int(row['alwaysshow'])
    for name in sorted(movies.keys() - index.keys()):
        # Additional logo reels and cut/alternate footage have no TLK row.
        index[name] = 0, int(name in ('aspyr', 'leclogo', 'legal', 'obsidianent'))
    if len(index) > 256 or any(not 0 < len(name) < 32 for name in index):
        raise ValueError('Movie index exceeds the 3DS gallery limits')
    with (folder / 'gallery.idx').open('wb') as out:
        out.write(b'DWG1' + LENGTH.pack(len(index)))
        for name, (title, unlocked) in index.items():
            out.write(GALLERY.pack(name.encode('ascii'), title, unlocked))


def picture(frame, compact):
    # JPEG scanlines map directly to uiBlit's bottom-to-top columns.
    scale = min(WIDTH / frame.width, HEIGHT / frame.height)
    width, height = round(frame.width * scale), round(frame.height * scale)
    image = frame.to_image(width=width, height=height, interpolation='AREA')
    canvas = Image.new('RGB', (WIDTH, HEIGHT))
    canvas.paste(image, ((WIDTH - width) // 2, (HEIGHT - height) // 2))
    output = BytesIO()
    canvas.transpose(Image.Transpose.ROTATE_270).save(
        output, 'JPEG', quality=71 if compact else 87, optimize=compact)
    return output.getvalue()


def encode(source, output, compact):
    with av.open(str(source)) as movie:
        video = movie.streams.video[0]
        den, num = video.time_base.numerator, video.time_base.denominator
        rate = RATE if movie.streams.audio else 0
        audio = av.AudioResampler(format='s16', layout='stereo', rate=rate) if rate else None
        streams = (video, movie.streams.audio[0]) if audio else (video,)
        pcm, pictures = bytearray(), deque()
        total = count = largest = 0
        output.write(bytes(HEADER.size))

        def flush(end=False):
            nonlocal total, count
            while pictures:
                # Round cumulative time, never individual chunks (e.g. 29.97 Hz).
                boundary = ((count + 1) * den * rate + num // 2) // num
                length = (boundary - total) * 4
                if length > len(pcm):
                    if not end:
                        break
                    pcm.extend(bytes(length - len(pcm)))
                jpeg = pictures.popleft()
                output.write(LENGTH.pack(len(jpeg)))
                output.write(memoryview(pcm)[:length])
                del pcm[:length]
                output.write(jpeg)
                total, count = boundary, count + 1

        def samples(frame):
            for block in audio.resample(frame):
                pcm.extend(memoryview(block.planes[0])[:block.samples * 4])

        for frame in movie.decode(*streams):
            if isinstance(frame, av.VideoFrame):
                jpeg = picture(frame, compact)
                largest = max(largest, len(jpeg))
                pictures.append(jpeg)
            else:
                samples(frame)
            flush()
        if audio:
            samples(None)
        flush(True)
        if not count or count != video.duration:
            raise ValueError(f'{source}: decoded {count} of {video.duration} frames')
        output.seek(0)
        output.write(HEADER.pack(b'DWM1', WIDTH, HEIGHT, count, num, den, rate, largest))


def convert(source, dest, compact):
    temp = dest.with_suffix('.dwm.part')
    try:
        with temp.open('wb') as output:
            encode(source, output, compact)
        temp.replace(dest)
    finally:
        temp.unlink(missing_ok=True)
    print(f'{source.name} -> {dest.name} ({dest.stat().st_size:,} bytes)', flush=True)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--compact', action='store_true', help='Optimize JPEG tables and lower picture bitrate')
    parser.add_argument('--jobs', type=int, default=min(6, cpu_count() or 1))
    args = parser.parse_args()
    movies = sources(args.game, args.mod)
    args.output.mkdir(parents=True, exist_ok=True)
    # Schedule long credits sequences early so the workers finish together.
    names = sorted(movies, key=lambda n: movies[n].stat().st_size, reverse=True)
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        work = [pool.submit(convert, movies[n], args.output / f'{n}.dwm', args.compact) for n in names]
        for task in work:
            task.result()
    write_gallery(Resources(args.game, args.mod), movies, args.output)
    print(f'Converted {len(names)} movies to {args.output}')


if __name__ == '__main__':
    main()
