"""Compare local Binks with converted streams and the host decoder's .565 output."""
from argparse import ArgumentParser
from concurrent.futures import ProcessPoolExecutor
from hashlib import sha256
from pathlib import Path
from struct import unpack
import sys

import av
from PIL import Image, ImageChops, ImageStat

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from movies import sources


def compare_picture(frame, raw):
    # The upper LCD consumes vertical RGB565 columns starting at the bottom.
    lcd = Image.frombytes('RGB', (240, 400), raw, 'raw', 'BGR;16').transpose(Image.Transpose.ROTATE_90)
    scale = min(400 / frame.width, 240 / frame.height)
    w, h = round(frame.width * scale), round(frame.height * scale)
    expected = Image.new('RGB', (400, 240))
    expected.paste(frame.to_image(width=w, height=h, interpolation='AREA'), ((400-w)//2, (240-h)//2))
    error = ImageStat.Stat(ImageChops.difference(lcd, expected)).mean
    assert max(error) < 12, (frame.pts, error)


def verify(source, movie, snapshots):
    with av.open(str(source)) as original, movie.open('rb') as packed, snapshots.open('rb') as native:
        magic, w, h, count, num, den, rate, largest = unpack('<4s7I', packed.read(32))
        video = original.streams.video[0]
        assert (magic, w, h, count) == (b'DWM1', 400, 240, video.duration), source
        assert video.time_base.numerator * num == video.time_base.denominator * den, source
        assert rate == (32000 if original.streams.audio else 0), source
        actual = sha256()
        samples = maximum = 0
        for i in range(count):
            size, = unpack('<I', packed.read(4))
            maximum = max(size, maximum)
            n = round((i+1) * float(video.time_base) * rate)
            assert abs((i+1) * den * rate - n * num) * 2 <= num, (source, i)
            actual.update(packed.read((n - samples) * 4))
            packed.seek(size, 1)
            samples = n
        assert maximum == largest and packed.tell() == movie.stat().st_size, source

        expected = sha256()
        left = samples * 4
        resampler = av.AudioResampler(format='s16', layout='stereo', rate=32000)

        def add_audio(frame):
            nonlocal left
            for pcm in resampler.resample(frame):
                chunk = min(left, pcm.samples * 4)
                expected.update(memoryview(pcm.planes[0])[:chunk])
                left -= chunk

        frames = 0
        for frame in original.decode():
            if isinstance(frame, av.AudioFrame):
                add_audio(frame)
            else:
                assert frame.pts == frames, (source, frames, frame.pts)
                if frames in (0, count//2, count-1):
                    compare_picture(frame, native.read(400*240*2))
                frames += 1
        if rate:
            add_audio(None)
        expected.update(bytes(left))
        assert expected.digest() == actual.digest(), (source, 'PCM mismatch')
        assert frames == count and not native.read(1), source
        return frames, samples, left//4


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--mod', type=Path)
    parser.add_argument('--movies', type=Path, required=True)
    parser.add_argument('--decoded', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=6)
    args = parser.parse_args()
    originals = sources(args.game, args.mod)
    with ProcessPoolExecutor(max_workers=args.jobs) as pool:
        tasks = [pool.submit(verify, source, args.movies / f'{key}.dwm', args.decoded / f'{key}.dwm.565')
                 for key, source in originals.items()]
        frames, samples, padding = map(sum, zip(*(task.result() for task in tasks)))
    print(f'{len(tasks)} movies: {frames} frames, {samples} stereo samples ({padding} padded), '
          f'{len(tasks) * 3} native RGB565 pictures compared to source')


if __name__ == '__main__':
    main()
