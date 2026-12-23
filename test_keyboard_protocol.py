"""Offline regression tests: wire fixtures are from the user's capture."""
import csv
import unittest
from pathlib import Path

class ProtocolTests(unittest.TestCase):
    def setUp(self):
        try:
            import keyboard_protocol
        except ImportError:
            self.fail('Missing keyboard_protocol: packet validation/building is not implemented')
        self.p = keyboard_protocol
        with Path('fixtures/capture-hid.tsv').open(encoding='utf-8-sig') as f:
            self.frames = {int(r[0]): bytes.fromhex(r[3]) for r in csv.reader(f, delimiter='\t')}

    def test_build_read_matches_captured_query(self):
        self.assertEqual(self.p.read_config_packet(), self.frames[3011])

    def test_reply_decodes_brightness_and_preserves_payload(self):
        config = self.p.parse_config_reply(self.frames[3013])
        self.assertEqual(config[9], 100)
        self.assertEqual(config, self.frames[3013][8:])

    def test_change_only_brightness_and_checksum_matches_capture(self):
        config = self.p.parse_config_reply(self.frames[3013])
        packet = self.p.brightness_packet(config, 4)
        self.assertEqual(packet, self.frames[3019])
        self.assertEqual(config[9], 100)  # caller's original backup stays intact

    def test_all_captured_main_config_writes_are_reproducible(self):
        config = self.p.parse_config_reply(self.frames[3013])
        for frame, value in [(3019,4),(3597,100),(4235,52),(4395,74),(4561,96),(4759,100),(5137,39),(5940,100)]:
            with self.subTest(frame=frame):
                self.assertEqual(self.p.brightness_packet(config,value), self.frames[frame])

    def test_corrupt_reply_is_rejected(self):
        bad = bytearray(self.frames[3013]); bad[17] ^= 1
        with self.assertRaises(ValueError): self.p.parse_config_reply(bytes(bad))

    def test_wrong_opcode_address_and_size_are_rejected(self):
        for index, value in [(0,0x55),(1,6),(2,1),(4,8),(5,0x38)]:
            bad = bytearray(self.frames[3013]); bad[index] = value
            bad[3] = sum(bad[4:]) & 255
            with self.subTest(index=index), self.assertRaises(ValueError):
                self.p.parse_config_reply(bytes(bad))
        with self.assertRaises(ValueError): self.p.parse_config_reply(self.frames[3013][:-1])

    def test_unknown_config_layout_is_rejected(self):
        bad = bytearray(self.frames[3013]); bad[10] = 0
        bad[3] = sum(bad[4:]) & 255
        with self.assertRaises(ValueError): self.p.parse_config_reply(bytes(bad))

    def test_live_config_header_variant_is_accepted_and_byte_one_is_preserved(self):
        live = bytearray(self.frames[3013][8:]); live[1] = 1
        config = bytes(live)
        reply = bytearray(self.frames[3013]); reply[8:] = config; reply[3] = sum(reply[4:]) & 255
        self.assertEqual(self.p.parse_config_reply(bytes(reply)), config)
        for packet in (self.p.brightness_packet(config,0), self.p.indicator_mode_packet(config,'common'),
                       self.p.restore_packet(config)):
            self.assertEqual(packet[8:12], bytes.fromhex('5001aabb'))
            self.assertEqual(packet[9], 1)

    def test_config_header_is_fixed_prefix_plus_mac_mode_byte(self):
        # Web codec `xe` reads mac_mode from payload index 1; bytes 0/2/3 are fixed 50 aa bb.
        for second in (0, 1, 2, 15, 0xff):
            good = bytearray(self.frames[3013]); good[9] = second
            good[3] = sum(good[4:]) & 255
            with self.subTest(second=second):
                self.assertEqual(self.p.parse_config_reply(bytes(good))[1], second)
        for offset, value in ((8, 0x51), (10, 0xab), (11, 0xbc)):
            bad = bytearray(self.frames[3013]); bad[offset] = value
            bad[3] = sum(bad[4:]) & 255
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.p.parse_config_reply(bytes(bad))

    def test_out_of_range_brightness_is_rejected(self):
        config = self.frames[3013][8:]
        for value in [-1,101,1.5,True]:
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.p.brightness_packet(config,value)

    def test_restore_packet_matches_original_payload(self):
        config = self.frames[3013][8:]
        self.assertEqual(self.p.restore_packet(config), self.frames[3597])

    def test_zero_and_full_brightness_are_valid(self):
        config = self.frames[3013][8:]
        for value in [0,100]:
            packet = self.p.brightness_packet(config,value)
            self.assertEqual(len(packet),64)
            self.assertEqual(packet[17],value)
            self.assertEqual(packet[3],sum(packet[4:]) & 255)

    def test_performance_codec_matches_web_bit_layout(self):
        config = self.frames[3013][8:]
        perf = self.p.parse_performance(config)
        self.assertEqual(perf['mac_mode'], config[1] & 15)
        self.assertEqual(perf['report_rate'], config[4] & 15)
        self.assertEqual(perf['tick_rate'], config[4] >> 4 & 15)
        self.assertEqual(perf['dead_zone'], config[5])
        self.assertEqual(perf['lock_win'], bool(config[6] & 1))
        self.assertEqual(perf['lock_alt_tap'], bool(config[6] >> 1 & 1))
        self.assertEqual(perf['lock_alt_f4'], bool(config[6] >> 2 & 1))
        self.assertEqual(perf['debounce_level'], config[7] >> 5 & 7)
        self.assertEqual(perf['sleep_time'], config[35])
        self.assertEqual(perf['sleep_mode'], config[36])
        self.assertEqual(perf['report_rate_2_4g'], config[38])
        self.assertIn('rf_battery', perf)

    def test_apply_settings_changes_only_requested_bits(self):
        config = self.frames[3013][8:]
        changed = self.p.apply_settings(config, {
            'report_rate': 8, 'tick_rate': 3, 'lock_win': True,
            'lock_alt_tap': True, 'debounce_level': 5, 'sleep_time': 10,
            'sleep_mode': 1, 'mac_mode': 1,
        })
        self.assertEqual(len(changed), len(config))
        self.assertEqual(changed[1] & 15, 1)
        self.assertEqual(changed[4] & 15, 8)
        self.assertEqual(changed[4] >> 4 & 15, 3)
        self.assertTrue(changed[6] & 1)
        self.assertTrue(changed[6] >> 1 & 1)
        self.assertEqual(changed[7] >> 5 & 7, 5)
        self.assertEqual(changed[35], 10)
        self.assertEqual(changed[36], 1)
        for offset in set(range(56)) - {1, 4, 6, 7, 35, 36}:
            self.assertEqual(changed[offset], config[offset], offset)

    def test_settings_reject_unknown_read_only_and_bad_types(self):
        config = self.frames[3013][8:]
        for patch in ({'nope': 1}, {'rf_battery': 1}, {'lock_win': 2},
                      {'sleep_time': -1}, {'mac_mode': 16}, {'lock_win': '1'}):
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                self.p.apply_settings(config, patch)
        self.p.apply_settings(config, {'lock_win': False})

    def test_parse_state_and_capabilities_are_consistent(self):
        config = self.frames[3013][8:]
        state = self.p.parse_state(config)
        self.assertEqual(set(state), {'lighting', 'performance'})
        caps = self.p.capabilities()
        names = {item['name'] for item in caps['settings']}
        self.assertEqual(names, set(self.p.PERFORMANCE_LAYOUT))
        self.assertEqual(len(caps['lighting']['main_effects']), 23)

if __name__ == '__main__': unittest.main()
