import os
import struct
import sys
import tempfile
import zlib
from io import StringIO
from unittest import TestCase
from unittest.mock import patch

from PIL import Image

import lednamebadge
from lednamebadge import BadgeMovie


def status_report(status, capacity=392960):
    return b'BDGMSTAT' + bytes([status, 1, 0, 0]) + struct.pack('<II', capacity, 0) + bytes(44)


class FakeBadge(lednamebadge.WriteMethod):
    """A badge with the movie firmware, as far as the host can see it."""

    def __init__(self, product='Badge Movie', answers=None):
        lednamebadge.WriteMethod.__init__(self)
        self.product = product
        # What the badge answers to the start report, and after the last report of the movie
        self.answers = list(answers if answers is not None else [BadgeMovie.ST_ACCEPTED, BadgeMovie.ST_DONE])
        self.pending = []
        self.written = b''
        self.expected = None
        self.reads = 0
        self.closed = False

    def get_name(self):
        return 'fake'

    def close(self):
        self.closed = True

    def get_product(self):
        return self.product

    def write_reports(self, buf):
        assert len(buf) % 64 == 0
        first = not self.written
        self.written += bytes(buf)
        if first:
            self.expected = 64 + -(-struct.unpack('<I', self.written[20:24])[0] // 64) * 64
            answer = True
        else:
            answer = len(self.written) == self.expected
        if answer and self.answers:
            status = self.answers.pop(0)
            if status is not None:
                self.pending.append(status_report(status))

    def read_report(self, timeout_ms):
        self.reads += 1
        return self.pending.pop(0) if self.pending else None


class Test(TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def gif(self, frames, duration=40, size=(44, 11), name='movie.gif'):
        """Writes a GIF. frames is a list of sets of lit (x, y) pixels."""
        images = []
        for lit in frames:
            im = Image.new('RGB', size)
            for xy in lit:
                im.putpixel(xy, (255, 255, 255))
            images.append(im)
        path = os.path.join(self.dir.name, name)
        images[0].save(path, save_all=True, append_images=images[1:], duration=duration, loop=0)
        return path

    def upload(self, movie, badge):
        with patch.object(lednamebadge.LedNameBadge, '_find_write_method', return_value=badge), \
                patch('sys.stdout', new_callable=StringIO) as out, \
                patch.object(lednamebadge.time, 'time', side_effect=iter(range(0, 100000, 1))):
            try:
                movie.upload()
            except SystemExit as e:
                return str(e.code), out.getvalue()
        return None, out.getvalue()

    # --- frames ---

    def test_pack_frame(self):
        # The same picture and bytes as in tests/movie/test_movie.c of the firmware
        im = Image.new('RGB', (44, 11))
        for x in range(44):
            for y in range(11):
                if (x * 7 + y * 3) % 5 == 0:
                    im.putpixel((x, y), (255, 255, 255))
        self.assertEqual(
            '211402211002a1100a811008815008854008844028844220044220144221'
            '100221100aa110088110088550088440088442280442200442211402211002',
            BadgeMovie.pack_frame(im).hex())

    def test_pack_frame_corners_and_threshold(self):
        im = Image.new('RGB', (44, 11))
        im.putpixel((0, 0), (128, 128, 128))
        im.putpixel((1, 0), (127, 127, 127))
        im.putpixel((43, 10), (255, 255, 255))
        frame = BadgeMovie.pack_frame(im)
        self.assertEqual(61, len(frame))
        self.assertEqual(1, frame[0])
        self.assertEqual(1 << 3, frame[60])  # bit 483
        self.assertEqual(2, sum(bin(b).count('1') for b in frame))

    def test_start_report(self):
        payload = bytes(range(61)) * 3
        report = BadgeMovie(payload, 40000).start_report()
        self.assertEqual(64, len(report))
        self.assertEqual(b'BDGMOVIE' + bytes([1, 0, 44, 11]), report[:12])
        self.assertEqual((40000, 3, 183, zlib.crc32(payload)), struct.unpack('<IIII', report[12:28]))
        self.assertEqual(bytes(36), report[28:])

    def test_invalid_movies(self):
        for payload, period in ((b'', 40000), (bytes(60), 40000), (bytes(61), 9999), (bytes(61), 10000001)):
            with self.subTest(length=len(payload), period=period):
                with self.assertRaises(ValueError):
                    BadgeMovie(payload, period)

    # --- files ---

    def test_from_file(self):
        movie = BadgeMovie.from_file(self.gif([{(0, 0)}, {(1, 0)}, {(2, 0)}], duration=40))
        self.assertEqual(3, movie.frame_count)
        self.assertEqual(40000, movie.period_us)
        self.assertEqual([1, 0], list(movie.payload[0:2]))
        self.assertEqual([0, 8], list(movie.payload[61:63]))  # bit 11
        self.assertEqual("3 frames at 25 fps, 0:00.1, 183 bytes", movie.describe())

    def test_fps_overrides_the_file(self):
        movie = BadgeMovie.from_file(self.gif([{(0, 0)}, {(1, 0)}], duration=40), fps=30)
        self.assertEqual(33333, movie.period_us)
        self.assertEqual(2, movie.frame_count)

    def test_longer_frames_are_repeated(self):
        movie = BadgeMovie.from_file(self.gif([{(0, 0)}, {(1, 0)}, {(2, 0)}], duration=[40, 120, 80]))
        self.assertEqual(40000, movie.period_us)
        self.assertEqual(6, movie.frame_count)
        self.assertEqual([1, 0, 0, 0, 0, 0], [movie.payload[i * 61] for i in range(6)])
        self.assertEqual([0, 8, 8, 8, 0, 0], [movie.payload[i * 61 + 1] for i in range(6)])  # bit 11
        self.assertEqual(1 << 6, movie.payload[5 * 61 + 2])  # bit 22

    def test_odd_durations_need_a_rate(self):
        path = self.gif([{(0, 0)}, {(1, 0)}], duration=[40, 70])
        with self.assertRaises(SystemExit) as e:
            BadgeMovie.from_file(path)
        self.assertIn('--movie-fps', str(e.exception))
        self.assertEqual(2, BadgeMovie.from_file(path, fps=10).frame_count)

    def test_invert(self):
        movie = BadgeMovie.from_file(self.gif([{(0, 0)}, set()]), invert=True)
        self.assertEqual(483, sum(bin(b).count('1') for b in movie.payload[:61]))
        self.assertEqual(0xfe, movie.payload[0])

    def test_wrong_size_and_missing_file(self):
        for size in ((48, 11), (44, 12), (88, 22)):
            with self.subTest(size=size):
                with self.assertRaises(SystemExit) as e:
                    BadgeMovie.from_file(self.gif([set(), {(0, 0)}], size=size))
                self.assertIn('44 x 11', str(e.exception))
                self.assertIn('%d x %d' % size, str(e.exception))
        with self.assertRaises(SystemExit) as e:
            BadgeMovie.from_file(os.path.join(self.dir.name, 'nothing.gif'))
        self.assertIn('file not found', str(e.exception))
        with self.assertRaises(SystemExit) as e:
            BadgeMovie.from_file(self.gif([set(), {(0, 0)}]), fps=200)
        self.assertIn('--movie-fps', str(e.exception))

    # --- upload ---

    def test_upload(self):
        for frames in (1, 2, 64, 200):
            with self.subTest(frames=frames):
                movie = BadgeMovie(bytes(range(61)) * frames, 40000)
                badge = FakeBadge()
                error, output = self.upload(movie, badge)
                self.assertIsNone(error)
                self.assertIn('Movie stored', output)
                self.assertEqual(movie.start_report(), badge.written[:64])
                padded = movie.payload + bytes(-len(movie.payload) % 64)
                self.assertEqual(padded, badge.written[64:])
                self.assertTrue(badge.closed)

    def test_stale_answer_is_dropped(self):
        badge = FakeBadge()
        badge.pending = [status_report(BadgeMovie.ST_TIMEOUT)] * 3
        error, _ = self.upload(BadgeMovie(bytes(61), 40000), badge)
        self.assertIsNone(error)

    def test_other_firmware_gets_nothing(self):
        for product in ('LED Badge Magic', 'LS32 Custm HID', None, ''):
            with self.subTest(product=product):
                badge = FakeBadge(product=product)
                error, _ = self.upload(BadgeMovie(bytes(61), 40000), badge)
                self.assertIn('does not run the movie firmware', error)
                self.assertIn('Nothing was sent', error)
                self.assertEqual(b'', badge.written)
                self.assertEqual(0, badge.reads)
                self.assertTrue(badge.closed)

    def test_no_answer_stops_after_the_start(self):
        badge = FakeBadge(answers=[None])
        error, _ = self.upload(BadgeMovie(bytes(61) * 100, 40000), badge)
        self.assertIn('did not answer', error)
        self.assertEqual(64, len(badge.written))

    def test_refused(self):
        for status, text in ((BadgeMovie.ST_TOO_LARGE, '6441 fit'), (BadgeMovie.ST_UNSUPPORTED, 'refused'),
                             (BadgeMovie.ST_FLASH_FAILED, 'wchisp config reset')):
            with self.subTest(status=status):
                badge = FakeBadge(answers=[status])
                error, _ = self.upload(BadgeMovie(bytes(61) * 100, 40000), badge)
                self.assertIn(text, error)
                self.assertEqual(64, len(badge.written))

    def test_failure_at_the_end(self):
        for status, text in ((BadgeMovie.ST_CRC_MISMATCH, 'damaged'), (BadgeMovie.ST_FLASH_FAILED, 'wchisp'),
                             (BadgeMovie.ST_TIMEOUT, 'gave up'), (None, 'did not confirm')):
            with self.subTest(status=status):
                badge = FakeBadge(answers=[BadgeMovie.ST_ACCEPTED, status])
                error, output = self.upload(BadgeMovie(bytes(61) * 100, 40000), badge)
                self.assertIn(text, error)
                self.assertNotIn('Movie stored', output)

    def test_method_without_reports(self):
        class Serial(FakeBadge):
            def write_reports(self, buf):
                raise NotImplementedError()

            def read_report(self, timeout_ms):
                raise NotImplementedError()

        error, _ = self.upload(BadgeMovie(bytes(61), 40000), Serial())
        self.assertIn('cannot upload movies', error)

    # --- command line ---

    def run_main(self, *args):
        with patch.object(sys, 'argv', ['lednamebadge.py'] + list(args)), \
                patch('sys.stdout', new_callable=StringIO) as out, patch('sys.stderr', new_callable=StringIO) as err:
            try:
                lednamebadge.main()
                code = 0
            except SystemExit as e:
                code = e.code
        return code, out.getvalue(), err.getvalue()

    def test_main_preview(self):
        path = self.gif([{(0, 0)}, {(1, 0)}])
        with patch.object(BadgeMovie, 'upload') as upload:
            code, out, _ = self.run_main('--movie', path, '-P')
        self.assertEqual(0, code)
        self.assertIn('2 frames at 25 fps', out)
        self.assertIn('nothing was written', out)
        upload.assert_not_called()

    def test_main_upload(self):
        path = self.gif([{(0, 0)}, {(1, 0)}])
        with patch.object(BadgeMovie, 'upload') as upload:
            code, _, _ = self.run_main('--movie', path, '--movie-fps', '12.5', '-M', 'libusb')
        self.assertEqual(0, code)
        upload.assert_called_once_with('libusb', 'auto')

    def test_main_argument_errors(self):
        path = self.gif([{(0, 0)}, {(1, 0)}])
        for args, text in ((('--movie', path, 'hello'), 'replaces the messages'),
                           (('--movie-fps', '10', 'hello'), 'needs --movie'),
                           ((), 'required: MESSAGE')):
            with self.subTest(args=args):
                with patch.object(BadgeMovie, 'upload') as upload, \
                        patch.object(lednamebadge.LedNameBadge, 'write') as write:
                    code, _, err = self.run_main(*args)
                self.assertEqual(2, code)
                self.assertIn(text, err)
                upload.assert_not_called()
                write.assert_not_called()
