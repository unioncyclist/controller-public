"""Small pure-helper tests for the standalone GUI (no Tk window is created)."""
import unittest

from k87s_demo import _hex_or_raise, _safe_int


class GuiHelperTests(unittest.TestCase):
    def test_hex_colour_validation(self):
        self.assertEqual(_hex_or_raise(' #AABBCC '), '#aabbcc')
        for bad in ('', 'aabbcc', '#12345', '#gggggg', 'red'):
            with self.assertRaises(ValueError):
                _hex_or_raise(bad)

    def test_safe_int_range(self):
        self.assertEqual(_safe_int('7', 'x', 0, 255), 7)
        for bad in ('-1', '256', '1.2', 'abc', ''):
            with self.assertRaises(ValueError):
                _safe_int(bad, 'x', 0, 255)


if __name__ == '__main__':
    unittest.main()
