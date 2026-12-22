import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from language import _decode
from typography import clean


class DialogueText(unittest.TestCase):
    def test_terminal_command_and_cost(self):
        def translate(text):
            return _decode(text.encode('cp1251'), 'cp1251', 'ru', '[Computer] Trace [1 spike]')
        self.assertEqual(translate('Отследить. [1 шип]'), '[Компьютеры] Отследить. [1 шип]')
        self.assertEqual(translate('[Компьютер] Отследить. [1 шип]'), '[Компьютеры] Отследить. [1 шип]')
        self.assertEqual(translate('[1 шип] Отследить.'), '[Компьютеры] [1 шип] Отследить.')

    def test_name_and_dynamic_cost(self):
        text = '<FullName>Это Эттон. Цена: <CUSTOM30>.'
        self.assertEqual(_decode(text.encode(), 'utf-8', 'ru', '<FullName>! Cost: <CUSTOM30>.'),
                         '<FullName> Это Эттон. Цена: <CUSTOM30>.')

    def test_mixed_punctuation_and_markup(self):
        self.assertEqual(clean('{pause}&quot;Перагус&qut; — <xbutton>…\r\n&lt;A&gt;'),
                         '"Перагус" - X...\n<A>')
        self.assertEqual(clean('“Don’t”\u00a0→\t<FullName>'), '"Don\'t" -> <FullName>')

    def test_russian_inflections(self):
        text = 'Аттон на «Чёрном ястребе». С «Чёрного ястреба» доставили колто.'
        self.assertEqual(_decode(text.encode('cp1251'), 'cp1251', 'ru', 'Atton'),
                         'Эттон на «Эбеновом ястребе». С «Эбенового ястреба» доставили кольто.')


if __name__ == '__main__':
    unittest.main()
