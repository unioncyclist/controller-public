"""Controller tests use a fake HID transport; no real device is touched."""
import csv
import json
import tempfile
import threading
import unittest
from pathlib import Path

import keyboard_protocol as protocol
from k87s_controller import ControllerError, K87SController


def captured_config():
    with Path('fixtures/capture-hid.tsv').open(encoding='utf-8-sig') as handle:
        frames = {int(row[0]): bytes.fromhex(row[3]) for row in csv.reader(handle, delimiter='\t')}
    return protocol.parse_config_reply(frames[3013])


def ack(command, payload, address=0):
    packet = bytearray(64)
    packet[:4] = bytes([0xaa, command, 0, 0])
    packet[4:8] = bytes([protocol.CONFIG_SIZE, address, 0, 0])
    packet[8:8 + len(payload)] = payload
    packet[3] = sum(packet[4:]) & 0xff
    return bytes(packet)


class World:
    def __init__(self, config):
        self.config = bytearray(config)
        self.writes = []
        self.reads = 0
        self.drop_main_ack = False
        self.fail_main_writes = 0
        self.fail_companion = False
        self.interfere_once = False
        self.readback_override = None
        self.ack_mismatch = False
        self.active = 0
        self.max_active = 0
        self.exchanges = 0
        self._concurrency_lock = threading.Lock()

    def device(self):
        return FakeDevice(self)


class FakeDevice:
    def __init__(self, world):
        self.world = world
        self.info = {'path': 'fake', 'product': 'K87S', 'manufacturer': 'glw',
                     'vid': 0x3837, 'pid': 0x200e, 'usage_page': 1, 'usage': 0,
                     'input_length': 65, 'output_length': 65}
        world.active += 1
        world.max_active = max(world.max_active, world.active)

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.world.active -= 1

    def exchange(self, packet):
        with self.world._concurrency_lock:
            self.world.exchanges += 1
        if packet[1] == 5:
            self.world.reads += 1
            if self.world.interfere_once and self.world.reads == 2:
                self.world.interfere_once = False
                self.world.config[9] = (self.world.config[9] + 1) % 101
            config = bytes(self.world.config)
            if self.world.readback_override is not None and self.world.writes:
                config = self.world.readback_override
            return ack(5, config)
        if packet[1] == 6:
            self.world.writes.append(packet)
            if self.world.ack_mismatch:
                raise ValueError('Write acknowledgement does not match payload')
            if packet[5] == 0:
                if self.world.fail_main_writes:
                    self.world.fail_main_writes -= 1
                    raise TimeoutError('simulated main write failure')
                self.world.config = bytearray(packet[8:])
                if self.world.drop_main_ack:
                    self.world.drop_main_ack = False
                    raise TimeoutError('simulated lost main ACK')
                return ack(6, packet[8:], 0)
            if self.world.fail_companion:
                raise TimeoutError('simulated companion failure')
            expected = bytes(self.world.config[8:]) + bytes(self.world.config[48:])
            if packet[8:] != expected:
                raise ValueError('Unexpected companion payload')
            return ack(6, packet[8:], 8)
        raise ValueError('unknown command')


class Clock:
    def __init__(self):
        self.now = 0.0

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


class ControllerTests(unittest.TestCase):
    def setUp(self):
        self.config = captured_config()
        self.world = World(self.config)
        self.clock = Clock()
        self.tmp = tempfile.TemporaryDirectory()
        self.snapshot_path = Path(self.tmp.name) / 'session-backup.json'
        self.journal = []
        self.controller = K87SController(
            self.world.device, journal=self.journal.append,
            snapshot_path=self.snapshot_path, sleep=self.clock.sleep,
            monotonic=self.clock.monotonic, preflight_delay=0.25, settle_delay=0.3,
            min_interval=0, max_writes_per_minute=20)

    def tearDown(self):
        self.tmp.cleanup()

    def test_apply_writes_main_then_companion(self):
        result = self.controller.apply_lighting({'main': {'brightness': 25, 'color': '#ff0000'}})
        self.assertTrue(result['changed'])
        self.assertEqual(len(self.world.writes), 2)
        main, companion = self.world.writes
        self.assertEqual(main[1], 6)
        self.assertEqual(main[5], 0)
        self.assertEqual(main[8:], result['target_config_hex'] and bytes.fromhex(result['target_config_hex']))
        self.assertEqual(companion[5], 8)
        self.assertEqual(companion[8:], main[8:][8:] + main[8:][48:])
        self.assertEqual(self.world.config[9], 25)
        self.assertEqual(self.world.config[14:17], bytes.fromhex('ff0000'))
        self.assertEqual(result['after']['main']['brightness'], 25)
        self.assertEqual(result['after']['main']['color'], '#ff0000')
        self.assertEqual(self.controller.writes_total, 1)
        self.assertTrue(self.snapshot_path.exists())
        self.assertEqual(json.loads(self.snapshot_path.read_text())['config_hex'], self.config.hex())
        self.assertTrue(any(event.get('event') == 'lighting_write' for event in self.journal))

    def test_noop_does_not_write_or_snapshot(self):
        result = self.controller.apply_lighting({'main': {'brightness': 100}})
        self.assertFalse(result['changed'])
        self.assertEqual(self.world.writes, [])
        self.assertFalse(self.snapshot_path.exists())

    def test_dry_run_builds_packets_without_writing(self):
        result = self.controller.apply_lighting({'main': {'color': '#00ff00'}}, dry_run=True)
        self.assertTrue(result['dry_run'])
        self.assertTrue(result['changed'])
        self.assertEqual(self.world.writes, [])
        self.assertFalse(self.snapshot_path.exists())
        self.assertIsNotNone(result['write']['main_packet_hex'])
        self.assertEqual(bytes.fromhex(result['target_config_hex'])[14:17], bytes.fromhex('00ff00'))

    def test_lighting_switch_off_and_on_restores_brightness(self):
        original = self.config
        off = self.controller.apply_lighting({'lighting': False})
        self.assertTrue(off['changed'])
        self.assertEqual(self.world.config[9], 0)
        self.assertEqual(self.world.config[25], 0)
        self.assertEqual(self.world.config[8], original[8])
        self.assertEqual(self.world.config[14:17], original[14:17])
        on = self.controller.apply_lighting({'lighting': True})
        self.assertTrue(on['changed'])
        self.assertEqual(self.world.config[9], 100)
        self.assertEqual(self.world.config[25], 100)
        self.assertEqual(self.world.config[8], original[8])
        self.assertEqual(self.world.config[14:17], original[14:17])

    def test_lighting_switch_rejects_mixed_or_non_bool(self):
        for payload in ({'lighting': True, 'main': {'brightness': 20}},
                        {'lighting': 'yes'}, {'lighting': 1}):
            with self.assertRaises(ControllerError) as raised:
                self.controller.apply_lighting(payload)
            self.assertEqual(raised.exception.code, 'invalid_request')
        self.assertEqual(self.world.writes, [])

    def test_lighting_switch_dry_run_does_not_touch_memory(self):
        self.controller.apply_lighting({'main': {'brightness': 40}})
        self.world.writes.clear()
        before_memory = self.controller._lighting_memory.copy()
        before_config = bytes(self.world.config)
        self.controller.apply_lighting({'lighting': False}, dry_run=True)
        self.assertEqual(self.controller._lighting_memory, before_memory)
        self.assertEqual(bytes(self.world.config), before_config)
        self.assertEqual(self.world.writes, [])

    def test_unsafe_side_effect_pair_is_refused_before_write(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'side': {'effect': 'breathing'}})
        self.assertEqual(caught.exception.code, 'unsafe_side_mode')
        self.assertEqual(caught.exception.details['pair'], [3, 1])
        self.assertEqual(self.world.writes, [])
        self.assertFalse(self.snapshot_path.exists())

    def test_safe_side_off_pair_is_allowed(self):
        result = self.controller.apply_lighting(
            {'side': {'effect': 'off', 'speed': 3, 'brightness': 0}})
        self.assertTrue(result['changed'])
        self.assertEqual(result['after']['side']['effect'], 4)
        self.assertEqual(result['after']['side']['speed'], 3)
        self.assertEqual(self.world.config[24:27], bytes([4, 0, 1]))
        self.assertEqual(len(self.world.writes), 2)

    def test_preflight_interference_aborts_before_write(self):
        self.world.interfere_once = True
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 25}})
        self.assertEqual(caught.exception.code, 'interference')
        self.assertEqual(self.world.writes, [])

    def test_lost_main_ack_is_recovered_by_readback(self):
        self.world.drop_main_ack = True
        result = self.controller.apply_lighting({'main': {'brightness': 25}})
        self.assertTrue(result['changed'])
        self.assertIsNone(result['write']['main_ack_hex'])
        self.assertEqual(len(self.world.writes), 2)
        self.assertEqual(self.world.config[9], 25)

    def test_failed_main_write_is_retried_once(self):
        self.world.fail_main_writes = 1
        result = self.controller.apply_lighting({'main': {'brightness': 25}})
        self.assertTrue(result['changed'])
        self.assertEqual(self.world.config[9], 25)
        self.assertEqual(len(self.world.writes), 3)  # failed attempt, retry, companion

    def test_companion_failure_is_reported(self):
        self.world.fail_companion = True
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 25}})
        self.assertEqual(caught.exception.code, 'companion_failed')
        self.assertEqual(self.world.config[9], 25)  # main was applied
        self.assertEqual(len(self.world.writes), 3)  # main + two companion attempts

    def test_verify_failure_reports_actual(self):
        self.world.readback_override = bytearray(self.config)
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 25}})
        self.assertEqual(caught.exception.code, 'verify_failed')
        self.assertEqual(caught.exception.details['actual_hex'], self.config.hex())

    def test_rate_limit_between_writes(self):
        self.controller.min_interval = 10
        self.controller.apply_lighting({'main': {'brightness': 25}})
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 30}})
        self.assertEqual(caught.exception.code, 'rate_limited')

    def test_rate_limit_per_minute(self):
        self.controller.max_writes_per_minute = 1
        self.controller.apply_lighting({'main': {'brightness': 25}})
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 30}})
        self.assertEqual(caught.exception.code, 'rate_limited')

    def test_apply_then_restore_session_snapshot(self):
        self.controller.apply_lighting({'main': {'color': '#ff0000'}})
        self.assertEqual(self.world.config[14:17], bytes.fromhex('ff0000'))
        result = self.controller.restore()
        self.assertTrue(result['changed'])
        self.assertEqual(self.world.config, self.config)
        self.assertEqual(result['after']['raw_config_hex'], self.config.hex())

    def test_restore_specific_config(self):
        result = self.controller.restore(config_hex=self.config.hex())
        self.assertFalse(result['changed'])
        self.assertEqual(self.world.writes, [])

    def test_restore_without_snapshot_is_refused(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.restore()
        self.assertEqual(caught.exception.code, 'no_snapshot')

    def test_restore_rejects_other_device(self):
        self.snapshot_path.write_text(json.dumps({
            'device': {'vid': 0x1234, 'pid': 0x200e},
            'config_hex': self.config.hex(),
        }))
        with self.assertRaises(ControllerError) as caught:
            self.controller.restore()
        self.assertEqual(caught.exception.code, 'device_mismatch')

    def test_presets_match_verified_pairs(self):
        off = self.controller.apply_preset('off')
        self.assertEqual(off['after']['main']['brightness'], 0)
        self.assertEqual(off['after']['side']['brightness'], 0)
        self.assertEqual(off['after']['side']['effect'], 4)
        self.assertEqual(self.world.config[26], 1)
        self.clock.now += 60
        on = self.controller.apply_preset('on')
        self.assertEqual(on['after']['main']['brightness'], 100)
        self.assertEqual(on['after']['side']['brightness'], 100)
        self.assertEqual(on['after']['side']['effect'], 0)
        self.assertEqual(self.world.config[26], 0)

    def test_invalid_patch_is_invalid_request(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'main': {'brightness': 101}})
        self.assertEqual(caught.exception.code, 'invalid_request')
        self.assertEqual(self.world.writes, [])

    def test_serialized_writes(self):
        errors = []

        def worker(value):
            try:
                self.controller.apply_lighting({'main': {'brightness': value}})
            except Exception as exc:  # pragma: no cover - diagnostic
                errors.append(exc)

        threads = [threading.Thread(target=worker, args=(value,)) for value in (20, 80)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(errors, [])
        self.assertEqual(self.world.max_active, 1)
        self.assertIn(self.world.config[9], (20, 80))

    def test_vendor_app_warns_and_blocks(self):
        warning = K87SController(
            self.world.device, snapshot_path=self.snapshot_path, sleep=self.clock.sleep,
            monotonic=self.clock.monotonic, min_interval=0,
            vendor_running=lambda: ['MCHOSE HUB.exe'], vendor_mode='warn')
        result = warning.apply_lighting({'main': {'brightness': 25}})
        self.assertEqual(result['vendor_processes'], ['MCHOSE HUB.exe'])
        blocked = K87SController(
            self.world.device, snapshot_path=self.snapshot_path, sleep=self.clock.sleep,
            monotonic=self.clock.monotonic, min_interval=0,
            vendor_running=lambda: ['MCHOSE HUB.exe'], vendor_mode='block')
        before = list(self.world.writes)
        with self.assertRaises(ControllerError) as caught:
            blocked.apply_lighting({'main': {'brightness': 30}})
        self.assertEqual(caught.exception.code, 'vendor_conflict')
        self.assertEqual(self.world.writes, before)

    def test_side2_is_rejected_and_unknown_tail_is_preserved(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'side2': {'brightness': 50}})
        self.assertEqual(caught.exception.code, 'invalid_request')
        result = self.controller.apply_lighting({'main': {'brightness': 25}})
        target = bytes.fromhex(result['target_config_hex'])
        self.assertEqual(target[32:], self.config[32:])

    def test_status_without_device(self):
        def missing():
            raise RuntimeError('Expected exactly one verified control MI_01 with 65-byte reports, found 0; no commands sent')
        controller = K87SController(missing, snapshot_path=self.snapshot_path,
                                    sleep=self.clock.sleep, monotonic=self.clock.monotonic,
                                    min_interval=0)
        status = controller.status()
        self.assertFalse(status['connected'])
        with self.assertRaises(ControllerError) as caught:
            controller.read_state()
        self.assertEqual(caught.exception.code, 'device_not_found')


    def test_settings_write_uses_same_main_and_companion_sequence(self):
        result = self.controller.apply_settings({'sleep_time': 10, 'lock_win': True})
        self.assertTrue(result['changed'])
        self.assertEqual(len(self.world.writes), 2)
        main, companion = self.world.writes
        self.assertEqual(main[1], 6)
        self.assertEqual(main[5], 0)
        self.assertEqual(companion[5], 8)
        self.assertEqual(companion[8:], main[8:][8:] + main[8:][48:])
        self.assertEqual(result['performance_after']['sleep_time'], 10)
        self.assertTrue(result['performance_after']['lock_win'])
        self.assertEqual(result['after']['main'], result['before']['main'])
        self.assertEqual(result['after']['side'], result['before']['side'])
        self.assertTrue(self.snapshot_path.exists())
        self.assertTrue(any(event.get('event') == 'settings_write' for event in self.journal))

    def test_settings_dry_run_does_not_write(self):
        result = self.controller.apply_settings({'sleep_time': 10}, dry_run=True)
        self.assertTrue(result['dry_run'])
        self.assertTrue(result['changed'])
        self.assertEqual(self.world.writes, [])
        self.assertFalse(self.snapshot_path.exists())
        self.assertEqual(bytes.fromhex(result['target_config_hex'])[35], 10)

    def test_settings_noop_does_not_write(self):
        current = protocol.parse_performance(self.config)['sleep_time']
        result = self.controller.apply_settings({'sleep_time': current})
        self.assertFalse(result['changed'])
        self.assertEqual(self.world.writes, [])

    def test_settings_read_only_field_is_invalid_request(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_settings({'rf_battery': 50})
        self.assertEqual(caught.exception.code, 'invalid_request')

    def test_wireless_and_magnetic_settings_rejected_in_usb_mode(self):
        for field in ('report_rate_2_4g', 'rf_bt_ch', 'tachyon_mode', 'dead_zone'):
            with self.assertRaises(ControllerError) as caught:
                self.controller.apply_settings({field: 1})
            self.assertEqual(caught.exception.code, 'unsupported_setting')
            self.assertEqual(caught.exception.details['fields'], [field])
        self.assertEqual(self.world.writes, [])

    def test_unverified_side_mode_requires_explicit_override(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_lighting({'side': {'effect': 'breathing', 'speed': 4}})
        self.assertEqual(caught.exception.code, 'unsafe_side_mode')
        self.assertEqual(self.world.writes, [])
        result = self.controller.apply_lighting(
            {'side': {'effect': 'breathing', 'speed': 4}}, allow_unverified_side=True)
        self.assertTrue(result['changed'])
        self.assertEqual(len(self.world.writes), 2)
        self.assertEqual(protocol.indicator_mode_state(self.world.config)['indicator_mode_pair'], [3, 0])

    def test_mac_mode_write_is_read_back(self):
        with self.assertRaises(ControllerError) as caught:
            self.controller.apply_settings({'mac_mode': 2})
        self.assertEqual(caught.exception.code, 'risky_setting')
        self.assertEqual(self.world.writes, [])
        result = self.controller.apply_settings({'mac_mode': 2}, allow_risky=True)
        self.assertEqual(result['performance_after']['mac_mode'], 2)
        self.assertEqual(self.world.config[1], 2)


if __name__ == '__main__':
    unittest.main()
