"""Offline tests for the web-derived lighting layout. Fixtures are the user's captures."""
import csv
import unittest
from pathlib import Path


class LightingProtocolTests(unittest.TestCase):
    def setUp(self):
        try:
            import keyboard_protocol
        except ImportError:
            self.fail('Missing keyboard_protocol')
        self.p = keyboard_protocol
        with Path('fixtures/capture-hid.tsv').open(encoding='utf-8-sig') as handle:
            self.frames = {int(row[0]): bytes.fromhex(row[3]) for row in csv.reader(handle, delimiter='\t')}
        self.config = self.p.parse_config_reply(self.frames[3013])

    def test_parse_captured_main_light(self):
        state = self.p.parse_lighting(self.config)
        self.assertEqual(state['main']['effect'], 2)
        self.assertEqual(state['main']['effect_id'], 'light-2')
        self.assertEqual(state['main']['brightness'], 100)
        self.assertEqual(state['main']['speed'], 0)
        self.assertEqual(state['main']['direction'], 0)
        self.assertEqual(state['main']['color'], '#ffe6ff')
        self.assertFalse(state['main']['color_disabled'])
        self.assertEqual(state['main']['color_index'], 0)

    def test_parse_captured_side_light(self):
        state = self.p.parse_lighting(self.config)
        self.assertEqual(state['side']['effect'], 0)
        self.assertEqual(state['side']['effect_id'], 'side-light-flowing-light-mode-0')
        self.assertEqual(state['side']['effect_name'], 'flowing')
        self.assertEqual(state['side']['brightness'], 100)
        self.assertEqual(state['side']['speed'], 3)
        self.assertEqual(state['side']['color'], '#ff0000')
        self.assertTrue(state['side']['color_disabled'])
        self.assertEqual(state['side']['color_index'], 1)

    def test_only_requested_bytes_change(self):
        target = self.p.apply_lighting(self.config, {'main': {'color': '#00ff00'}})
        changed = [index for index in range(len(self.config)) if target[index] != self.config[index]]
        self.assertEqual(changed, [14, 15, 16])
        self.assertEqual(target[12], 0)
        self.assertEqual(target[14:17], bytes.fromhex('00ff00'))
        self.assertEqual(target[:4], self.config[:4])

    def test_side_color_clears_custom_disabled_and_preserves_index(self):
        target = self.p.apply_lighting(self.config, {'side': {'color': '#00ff00'}})
        self.assertEqual(target[27], 0)
        self.assertEqual(target[29:32], bytes.fromhex('00ff00'))
        self.assertEqual(target[28], self.config[28])

    def test_effect_speed_and_direction(self):
        target = self.p.apply_lighting(self.config, {
            'main': {'effect': 'light-22', 'speed': 0, 'direction': 1},
        })
        self.assertEqual(target[8], 22)
        self.assertEqual(target[10], 4)
        self.assertEqual(target[11], 1)

    def test_side_effect_name_brightness_rgb_and_speed(self):
        target = self.p.apply_lighting(self.config, {
            'side': {'effect': 'constant', 'brightness': 50, 'speed': 2, 'color': '#00ff00'},
        })
        self.assertEqual(target[24], 2)
        self.assertEqual(target[25], 50)
        self.assertEqual(target[26], 2)
        self.assertEqual(target[27], 0)
        self.assertEqual(target[29:32], bytes.fromhex('00ff00'))
        self.assertEqual(target[28], self.config[28])

    def test_side2_and_calibration_are_not_exposed(self):
        # layout-k87s.js has one side band only; bytes 32..55 are not lighting fields.
        state = self.p.parse_lighting(self.config)
        self.assertNotIn('side2', state)
        self.assertNotIn('calibration', state)
        with self.assertRaises(ValueError):
            self.p.apply_lighting(self.config, {'side2': {'effect': 1}})
        with self.assertRaises(ValueError):
            self.p.apply_lighting(self.config, {'calibration': '112233'})

    def test_unsupported_tail_bytes_are_preserved(self):
        target = self.p.apply_lighting(self.config, {'main': {'brightness': 25}})
        self.assertEqual(target[32:], self.config[32:])
        self.assertEqual(target[40:], self.config[40:])

    def test_packet_is_main_config_write(self):
        patch = {'main': {'brightness': 25}}
        target = self.p.apply_lighting(self.config, patch)
        packet = self.p.lighting_patch_packet(self.config, patch)
        self.assertEqual(len(packet), 64)
        self.assertEqual(packet[:3], bytes([0x55, 6, 0]))
        self.assertEqual(packet[4:8], bytes([0x38, 0, 0, 0]))
        self.assertEqual(packet[8:], target)
        self.assertEqual(packet[3], sum(packet[4:]) & 0xff)

    def test_same_value_patch_is_a_noop(self):
        target = self.p.apply_lighting(self.config, {'main': {'brightness': 100}})
        self.assertEqual(target, self.config)

    def test_live_header_variant_is_preserved(self):
        variant = bytearray(self.config)
        variant[1] = 1
        variant = bytes(variant)
        target = self.p.apply_lighting(variant, {'main': {'brightness': 25}})
        self.assertEqual(target[1], 1)
        self.assertEqual(target[9], 25)

    def test_color_disabled_preserves_rgb_and_index(self):
        target = self.p.apply_lighting(self.config, {'side': {'color_disabled': True}})
        self.assertEqual(target[27], 1)
        self.assertEqual(target[28:32], self.config[28:32])
        target = self.p.apply_lighting(self.config, {'side': {'color_disabled': False}})
        self.assertEqual(target[27], 0)
        self.assertEqual(target[28:32], self.config[28:32])

    def test_color_disabled_conflicts(self):
        with self.assertRaises(ValueError):
            self.p.apply_lighting(self.config, {'side': {'color': '#00ff00', 'color_disabled': True}})
        with self.assertRaises(ValueError):
            self.p.apply_lighting(self.config, {'side': {'color_index': 2, 'color_disabled': False}})
        with self.assertRaises(ValueError):
            self.p.apply_lighting(self.config, {'side': {'color_disabled': 1}})

    def test_invalid_lighting_patches_are_rejected(self):
        bad_patches = [
            {},
            {'main': {}},
            {'main': {'effect': 23}},
            {'main': {'effect': 'light-23'}},
            {'side': {'effect': 5}},
            {'side': {'direction': 1}},
            {'main': {'brightness': 101}},
            {'main': {'brightness': True}},
            {'main': {'speed': 5}},
            {'main': {'color': 'red'}},
            {'main': {'color': '#ff00'}},
            {'main': {'color': '#ff0000', 'color_index': 1}},
            {'main': {'color_index': 256}},
            {'main': {'unknown': 1}},
            {'unknown': {}},
            {'calibration': '#12345'},
        ]
        for patch in bad_patches:
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                self.p.apply_lighting(self.config, patch)

    def test_out_of_range_speed_decodes_as_unknown(self):
        changed = bytearray(self.config)
        changed[26] = 9
        state = self.p.parse_lighting(bytes(changed))
        self.assertIsNone(state['side']['speed'])

    def test_parse_rejects_bad_config(self):
        bad = bytearray(self.config)
        bad[0] = 0
        with self.assertRaises(ValueError):
            self.p.parse_lighting(bytes(bad))


if __name__ == '__main__':
    unittest.main()
