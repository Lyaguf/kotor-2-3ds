"""Normalize PC dialogue to the printable repertoire of the two 3DS font atlases."""
from html import unescape
import re
import unicodedata


_PUNCTUATION = str.maketrans({
    '’': "'", '‘': "'", '‚': "'", '“': '"', '”': '"', '„': '"', '″': '"',
    '…': '...', '№': 'No.', '™': '(TM)', '€': 'EUR', '•': '-', '●': '-', '·': '-',
    '‐': '-', '‑': '-', '–': '-', '—': '-', '−': '-', '―': '-', '→': '->', '←': '<-',
    '≥': '>=', '≤': '<=', '≠': '!=', '×': 'x', '\t': ' ', '\xa0': ' ', '\u202f': ' ',
    '\xad': '', '\u200b': '', '\ufeff': '', '\u2060': '',
})
_BUTTONS = {'abutton': 'A', 'bbutton': 'B', 'xbutton': 'X', 'ybutton': 'Y', 'backbutton': 'SELECT',
            'whbutton': 'L', 'blbutton': 'R', 'pause': 'L', 'actionup': 'D-pad Up',
            'actiondown': 'D-pad Down', 'actionleft': 'D-pad Left', 'actionright': 'D-pad Right'}
_BUTTON = re.compile(r'<(' + '|'.join(_BUTTONS) + r')>', re.I)


def clean(text):
    if '&' in text:
        text = unescape(text.replace('&qut;', '&quot;').replace('&lt,', '&lt;').replace('&gt,', '&gt;'))
    text = re.sub(r'\{[^}]*\}', '', text).strip().replace('\r\n', '\n').replace('\r', '\n')
    text = _BUTTON.sub(lambda m: _BUTTONS[m[1].lower()], text)
    return unicodedata.normalize('NFC', text.translate(_PUNCTUATION))
