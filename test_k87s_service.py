"""HTTP service tests: no real HID device and no fixed port are used."""
import json
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from pathlib import Path

import keyboard_protocol as protocol
from k87s_controller import K87SController
from k87s_service import API_VERSION, K87SHTTPServer, ServiceApp
from test_k87s_controller import Clock, World, captured_config


AUTH = {'Authorization': 'Bearer secret'}


def make_controller(world, clock, directory, **kwargs):
    return K87SController(world.device, snapshot_path=Path(directory) / 'session.json',
                          sleep=clock.sleep, monotonic=clock.monotonic,
                          preflight_delay=0.25, settle_delay=0.3,
                          min_interval=0, max_writes_per_minute=20, **kwargs)


class HttpServiceTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.world = World(captured_config())
        self.clock = Clock()
        self.controller = make_controller(self.world, self.clock, self.tmp.name)
        self.app = ServiceApp(controller=self.controller, token='secret')
        self.server = K87SHTTPServer(('127.0.0.1', 0), self.app)
        self.thread = threading.Thread(target=self.server.serve_forever,
                                       kwargs={'poll_interval': 0.01}, daemon=True)
        self.thread.start()
        self.base = f'http://127.0.0.1:{self.server.server_address[1]}'

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=2)
        self.tmp.cleanup()

    def request(self, method, path, body=None, token='secret'):
        headers = {'Accept': 'application/json'}
        data = None
        if body is not None:
            data = json.dumps(body).encode('utf-8')
            headers['Content-Type'] = 'application/json'
        if token:
            headers['Authorization'] = 'Bearer ' + token
        request = urllib.request.Request(self.base + path, data=data, headers=headers, method=method)
        try:
            with urllib.request.urlopen(request, timeout=5) as response:
                return response.status, json.loads(response.read().decode('utf-8'))
        except urllib.error.HTTPError as exc:
            return exc.code, json.loads(exc.read().decode('utf-8'))

    def test_health_requires_token(self):
        status, payload = self.request('GET', '/v1/health', token=None)
        self.assertEqual(status, 401)
        self.assertEqual(payload['error']['code'], 'unauthorized')
        status, payload = self.request('GET', '/v1/health', token='wrong')
        self.assertEqual(status, 401)
        status, payload = self.request('GET', '/v1/health')
        self.assertEqual(status, 200)
        self.assertEqual(payload['api'], API_VERSION)
        self.assertEqual(payload['result']['service_version'], '1.0.0')

    def test_status_and_state(self):
        status, payload = self.request('GET', '/v1/status')
        self.assertEqual(status, 200)
        self.assertTrue(payload['result']['connected'])
        self.assertEqual(payload['result']['lighting']['main']['effect'], 2)
        status, payload = self.request('GET', '/v1/state')
        self.assertEqual(status, 200)
        self.assertEqual(payload['result']['lighting']['main']['color'], '#ffe6ff')

    def test_lighting_patch_readback(self):
        status, payload = self.request('POST', '/v1/lighting',
                                       {'main': {'brightness': 25, 'effect': 'light-6',
                                                 'color': '#ff0000', 'speed': 3, 'direction': 1}})
        self.assertEqual(status, 200, payload)
        result = payload['result']
        self.assertTrue(result['changed'])
        self.assertEqual(len(self.world.writes), 2)  # main + companion
        self.assertEqual(self.world.config[9], 25)
        self.assertEqual(self.world.config[14:17], bytes.fromhex('ff0000'))
        status, payload = self.request('GET', '/v1/state')
        self.assertEqual(payload['result']['lighting']['main']['brightness'], 25)
        self.assertEqual(payload['result']['lighting']['main']['color'], '#ff0000')

    def test_lighting_switch_endpoint(self):
        status, payload = self.request('POST', '/v1/lighting', {'lighting': False})
        self.assertEqual(status, 200, payload)
        self.assertTrue(payload['result']['changed'])
        self.assertEqual(self.world.config[9], 0)
        self.assertEqual(self.world.config[25], 0)
        status, payload = self.request('GET', '/v1/state')
        self.assertFalse(payload['result']['lighting_switch']['main'])
        self.assertFalse(payload['result']['lighting_switch']['side'])
        status, payload = self.request('POST', '/v1/lighting', {'lighting': True})
        self.assertEqual(status, 200, payload)
        self.assertEqual(self.world.config[9], 100)
        self.assertEqual(self.world.config[25], 100)
        status, payload = self.request('GET', '/v1/state')
        self.assertTrue(payload['result']['lighting_switch']['main'])
        self.assertTrue(payload['result']['lighting_switch']['side'])

    def test_preset_dry_run_and_force(self):
        status, payload = self.request('POST', '/v1/preset', {'name': 'off'})
        self.assertEqual(status, 200, payload)
        self.assertEqual(self.world.config[8], 2)  # main effect is preserved by the off preset
        self.assertEqual(self.world.config[9], 0)
        self.assertEqual(self.world.config[24], 4)
        self.assertEqual(self.world.config[25], 0)
        self.assertEqual(self.world.config[26], 1)  # UI speed 3 is stored as 4 - 3
        before = len(self.world.writes)
        status, payload = self.request('POST', '/v1/lighting',
                                       {'main': {'brightness': 50}, 'dry_run': True})
        self.assertEqual(status, 200, payload)
        self.assertEqual(len(self.world.writes), before)
        self.assertTrue(payload['result']['dry_run'])
        status, payload = self.request('POST', '/v1/lighting',
                                       {'main': {'brightness': 0}, 'force': True})
        self.assertEqual(status, 200, payload)

    def test_invalid_payloads(self):
        status, payload = self.request('POST', '/v1/lighting', {'main': {'brightness': 101}})
        self.assertEqual(status, 400)
        self.assertEqual(payload['error']['code'], 'invalid_request')
        status, payload = self.request('POST', '/v1/lighting', {'main': {}})
        self.assertEqual(status, 400)
        status, payload = self.request('POST', '/v1/lighting', {'bogus': 1})
        self.assertEqual(status, 400)
        status, payload = self.request('POST', '/v1/preset', {'name': 'maybe'})
        self.assertEqual(status, 400)

    def test_unknown_endpoint_and_method(self):
        status, payload = self.request('GET', '/v1/nope')
        self.assertEqual(status, 404)
        status, payload = self.request('GET', '/v1/lighting')
        self.assertEqual(status, 404)
        status, payload = self.request('DELETE', '/v1/lighting')
        self.assertEqual(status, 405)

    def test_snapshot_and_restore(self):
        status, payload = self.request('POST', '/v1/snapshot', {})
        self.assertEqual(status, 200, payload)
        original = payload['result']['config_hex']
        self.request('POST', '/v1/lighting', {'main': {'color': '#00ff00'}})
        status, payload = self.request('POST', '/v1/restore', {})
        self.assertEqual(status, 200, payload)
        self.assertEqual(self.world.config.hex(), original)

    def test_restore_without_snapshot_is_409(self):
        status, payload = self.request('POST', '/v1/restore', {})
        self.assertEqual(status, 409)
        self.assertEqual(payload['error']['code'], 'no_snapshot')

    def test_stop_request(self):
        status, payload = self.request('POST', '/v1/stop', {})
        self.assertEqual(status, 200, payload)
        self.assertTrue(self.app.stop_requested)

    def test_missing_device_status_and_state(self):
        def missing():
            raise RuntimeError('Expected exactly one verified control MI_01 with 65-byte reports, found 0')
        controller = K87SController(missing, snapshot_path=Path(self.tmp.name) / 'missing.json',
                                    sleep=self.clock.sleep, monotonic=self.clock.monotonic,
                                    min_interval=0)
        app = ServiceApp(controller=controller, token='secret')
        status, payload = app.dispatch('GET', '/v1/status', AUTH)
        self.assertEqual(status, 200)
        self.assertFalse(payload['result']['connected'])
        status, payload = app.dispatch('GET', '/v1/state', AUTH)
        self.assertEqual(status, 503)
        self.assertEqual(payload['error']['code'], 'device_not_found')

    def test_rate_limit_maps_to_429(self):
        self.controller.min_interval = 10
        status, payload = self.request('POST', '/v1/lighting', {'main': {'brightness': 25}})
        self.assertEqual(status, 200, payload)
        status, payload = self.request('POST', '/v1/lighting', {'main': {'brightness': 30}})
        self.assertEqual(status, 429)
        self.assertEqual(payload['error']['code'], 'rate_limited')

    def test_oversized_body_is_rejected(self):
        status, payload = self.app.dispatch('POST', '/v1/lighting', AUTH, b'x' * 9000)
        self.assertEqual(status, 400)
        self.assertEqual(payload['error']['code'], 'invalid_request')

    def test_two_clients_are_serialized(self):
        results = []
        errors = []

        def worker(value):
            try:
                results.append(self.request('POST', '/v1/lighting', {'main': {'brightness': value}}))
            except Exception as exc:  # pragma: no cover - diagnostic
                errors.append(exc)

        threads = [threading.Thread(target=worker, args=(value,)) for value in (20, 80)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(errors, [])
        self.assertTrue(all(status == 200 for status, _ in results))
        self.assertEqual(self.world.max_active, 1)
        self.assertIn(self.world.config[9], (20, 80))
        self.assertEqual(self.controller.writes_total, 2)

    def test_unauthorized_dispatch_does_not_touch_device(self):
        status, payload = self.app.dispatch('POST', '/v1/lighting', {'X': 'y'}, b'{}')
        self.assertEqual(status, 401)
        self.assertEqual(self.world.writes, [])

    def test_capabilities_and_settings(self):
        status, payload = self.request('GET', '/v1/capabilities')
        self.assertEqual(status, 200, payload)
        self.assertIn('mac_mode', {item['name'] for item in payload['result']['settings']})
        self.assertEqual(len(payload['result']['lighting']['main_effects']), 23)

        status, payload = self.request('POST', '/v1/settings',
                                       {'sleep_time': 10, 'lock_win': True})
        self.assertEqual(status, 200, payload)
        self.assertTrue(payload['result']['performance_after']['lock_win'])
        self.assertEqual(payload['result']['performance_after']['sleep_time'], 10)
        self.assertEqual(len(self.world.writes), 2)

        status, payload = self.request('GET', '/v1/state')
        self.assertEqual(status, 200, payload)
        self.assertEqual(payload['result']['performance']['sleep_time'], 10)

    def test_settings_dry_run_and_invalid_field(self):
        status, payload = self.request('POST', '/v1/settings',
                                       {'sleep_mode': 1, 'dry_run': True})
        self.assertEqual(status, 200, payload)
        self.assertTrue(payload['result']['dry_run'])
        self.assertEqual(self.world.writes, [])
        status, payload = self.request('POST', '/v1/settings', {'rf_battery': 10})
        self.assertEqual(status, 400)
        self.assertEqual(payload['error']['code'], 'invalid_request')

    def test_risky_mac_mode_needs_explicit_flag(self):
        status, payload = self.request('POST', '/v1/settings', {'mac_mode': 2})
        self.assertEqual(status, 409, payload)
        self.assertEqual(payload['error']['code'], 'risky_setting')
        self.assertEqual(self.world.writes, [])
        status, payload = self.request('POST', '/v1/settings',
                                       {'mac_mode': 2, 'allow_risky': True})
        self.assertEqual(status, 200, payload)
        self.assertEqual(payload['result']['performance_after']['mac_mode'], 2)


if __name__ == '__main__':
    unittest.main()
