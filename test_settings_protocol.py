"""Offline tests for the web-driver-derived keyboard behaviour/performance codec."""
import unittest

import keyboard_protocol as protocol


def config(**fields):
    value = bytearray(56)
    value[:4] = bytes.fromhex('5000aabb')
    value[9] = 100
    value[25] = 100
    for name, number in fields.items():
        spec = protocol.PERFORMANCE_LAYOUT[name]
        value[spec['offset']] = (value[spec['offset']] & ~spec['mask']) | (
            (number << spec.get('shift', 0)) & spec['mask'])
    return bytes(value)


class SettingsProtocolTests(unittest.TestCase):
    def test_decode_web_codec_bit_layout(self):
        value = config(mac_mode=2, report_rate=3, tick_rate=1, dead_zone=9,
                       lock_win=1, lock_alt_tap=1, lock_alt_f4=1,
                       tachyon_mode=1, bottom_rapid_trigger=1, travel_check=1,
                       debug_mode=1, debounce_level=7, rtsmart=4, roller_type=2,
                       sleep_time=10, sleep_mode=1, rf_bt_ch=3, report_rate_2_4g=5)
        decoded = protocol.parse_performance(value)
        self.assertEqual(decoded['mac_mode'], 2)
        self.assertEqual(decoded['report_rate'], 3)
        self.assertEqual(decoded['tick_rate'], 1)
        self.assertEqual(decoded['dead_zone'], 9)
        self.assertTrue(decoded['lock_win'])
        self.assertTrue(decoded['lock_alt_tap'])
        self.assertTrue(decoded['lock_alt_f4'])
        self.assertTrue(decoded['tachyon_mode'])
        self.assertTrue(decoded['bottom_rapid_trigger'])
        self.assertTrue(decoded['travel_check'])
        self.assertTrue(decoded['debug_mode'])
        self.assertEqual(decoded['debounce_level'], 7)
        self.assertEqual(decoded['rtsmart'], 4)
        self.assertEqual(decoded['roller_type'], 2)
        self.assertEqual(decoded['sleep_time'], 10)
        self.assertEqual(decoded['sleep_mode'], 1)
        self.assertEqual(decoded['rf_bt_ch'], 3)
        self.assertEqual(decoded['report_rate_2_4g'], 5)

    def test_each_setting_round_trips_and_preserves_other_bytes(self):
        base = config(mac_mode=1, report_rate=4, dead_zone=1, sleep_time=6, rf_bt_ch=1,
                      report_rate_2_4g=1)
        for name, spec in protocol.PERFORMANCE_LAYOUT.items():
            with self.subTest(field=name):
                current = protocol.parse_performance(base)[name]
                target = (1 - int(current)) if spec.get('bool') else spec['max']
                changed = protocol.apply_settings(base, {name: target})
                self.assertEqual(protocol.parse_performance(changed)[name], bool(target) if spec.get('bool') else target)
                diffs = [index for index in range(56) if changed[index] != base[index]]
                self.assertTrue(diffs)
                for index in diffs:
                    # Only the field's byte may change; shared-byte fields are checked by mask below.
                    self.assertEqual(index, spec['offset'])
                mask = spec['mask']
                self.assertEqual(changed[spec['offset']] & ~mask, base[spec['offset']] & ~mask)

    def test_lighting_bytes_are_untouched_by_settings(self):
        base = config()
        changed = protocol.apply_settings(base, {'sleep_time': 10, 'lock_win': 1})
        self.assertEqual(changed[8:32], base[8:32])

    def test_mac_mode_2_clears_lock_win_like_web_setter(self):
        base = config(lock_win=1)
        changed = protocol.apply_settings(base, {'mac_mode': 2})
        self.assertFalse(protocol.parse_performance(changed)['lock_win'])
        explicit = protocol.apply_settings(base, {'mac_mode': 2, 'lock_win': 1})
        self.assertTrue(protocol.parse_performance(explicit)['lock_win'])

    def test_read_only_and_unknown_fields_are_rejected(self):
        with self.assertRaisesRegex(ValueError, 'Read-only'):
            protocol.apply_settings(config(), {'rf_battery': 50})
        with self.assertRaisesRegex(ValueError, 'Unknown settings'):
            protocol.apply_settings(config(), {'nope': 1})
        with self.assertRaisesRegex(ValueError, 'Settings patch'):
            protocol.apply_settings(config(), {})

    def test_bad_values_are_rejected(self):
        for bad in (-1, 16, True, '1', 1.5):
            with self.subTest(value=bad):
                with self.assertRaises(ValueError):
                    protocol.apply_settings(config(), {'mac_mode': bad})

    def test_packet_is_verified_config_write(self):
        packet = protocol.settings_patch_packet(config(), {'sleep_time': 10})
        self.assertEqual(packet[:3], bytes.fromhex('550600'))
        self.assertEqual(packet[4:8], bytes.fromhex('38000000'))
        self.assertEqual(packet[3], sum(packet[4:]) & 0xff)
        self.assertEqual(packet[8:], protocol.apply_settings(config(), {'sleep_time': 10}))

    def test_capabilities_include_settings_and_lighting(self):
        caps = protocol.capabilities()
        names = {item['name'] for item in caps['settings']}
        self.assertIn('mac_mode', names)
        self.assertIn('sleep_time', names)
        self.assertEqual(len(caps['lighting']['main_effects']), 23)
        self.assertEqual({item['name'] for item in caps['lighting']['side_effects']},
                         {'flowing', 'neon', 'constant', 'breathing', 'off'})

    def test_capabilities_mark_usb_applicability(self):
        caps = protocol.capabilities()
        by_name = {item['name']: item for item in caps['settings']}
        self.assertTrue(by_name['sleep_time']['applicable'])
        self.assertTrue(by_name['report_rate']['applicable'])
        for name in ('report_rate_2_4g', 'rf_bt_ch', 'tachyon_mode', 'dead_zone'):
            self.assertFalse(by_name[name]['applicable'])
            self.assertTrue(by_name[name]['reason'])
        self.assertFalse(caps['transport']['wireless_2_4g'])


if __name__ == '__main__':
    unittest.main()
