"""Client and CLI tests against the real HTTP service with a fake HID transport."""
import io
import json
import os
import tempfile
import threading
import unittest
import urllib.error
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

import k87s
import k87s_client
from k87s_client import ClientError, K87SClient
from k87s_service import K87SHTTPServer, ServiceApp
from test_k87s_controller import Clock, World, captured_config
from test_k87s_service import make_controller


class ServiceFixture:
    def __init__(self, test, config=None):
        self.tmp = tempfile.TemporaryDirectory()
        test.addCleanup(self.tmp.cleanup)
        self.world = World(config or captured_config())
        self.clock = Clock()
        self.controller = make_controller(self.world, self.clock, self.tmp.name)
        self.app = ServiceApp(controller=self.controller, token='secret')
        self.server = K87SHTTPServer(('127.0.0.1', 0), self.app)
        self.thread = threading.Thread(target=self.server.serve_forever,
                                       kwargs={'poll_interval': 0.01}, daemon=True)
        self.thread.start()
        test.addCleanup(self._close)
        self.base = f'http://127.0.0.1:{self.server.server_address[1]}'

    def _close(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=2)


class ClientTests(unittest.TestCase):
    def setUp(self):
        self.fixture = ServiceFixture(self)
        self.client = K87SClient(url=self.fixture.base, token='secret', timeout=5)

    def test_health_status_state(self):
        self.assertEqual(self.client.health()['status'], 'ok')
        status = self.client.status()
        self.assertTrue(status['connected'])
        state = self.client.state()
        self.assertEqual(state['lighting']['main']['effect'], 2)

    def test_lighting_preset_snapshot_restore(self):
        result = self.client.lighting({'main': {'brightness': 25, 'color': '#ff0000'}})
        self.assertTrue(result['changed'])
        self.assertEqual(self.fixture.world.config[9], 25)
        self.client.preset('off')
        self.assertEqual(self.fixture.world.config[9], 0)
        original = self.client.snapshot()['config_hex']
        self.client.lighting({'main': {'color': '#00ff00'}})
        restored = self.client.restore(original)
        self.assertEqual(self.fixture.world.config.hex(), original)
        self.assertEqual(restored['after']['raw_config_hex'], original)

    def test_capabilities_and_settings_roundtrip(self):
        caps = self.client.capabilities()
        self.assertIn('sleep_time', {item['name'] for item in caps['settings']})
        dry = self.client.settings({'sleep_time': 10}, dry_run=True)
        self.assertTrue(dry['dry_run'])
        self.assertEqual(self.fixture.world.writes, [])
        result = self.client.settings({'sleep_time': 10, 'lock_win': True})
        self.assertEqual(result['performance_after']['sleep_time'], 10)
        self.assertTrue(result['performance_after']['lock_win'])
        self.assertEqual(len(self.fixture.world.writes), 2)
        state = self.client.state()
        self.assertEqual(state['performance']['sleep_time'], 10)

    def test_unauthorized_raises_code(self):
        with self.assertRaises(ClientError) as caught:
            K87SClient(url=self.fixture.base, token='wrong', timeout=5).status()
        self.assertEqual(caught.exception.code, 'unauthorized')
        self.assertEqual(caught.exception.status, 401)

    def test_unavailable_service_raises_code(self):
        client = K87SClient(url='http://127.0.0.1:1', token='x', timeout=0.5)
        with self.assertRaises(ClientError) as caught:
            client.health()
        self.assertEqual(caught.exception.code, 'service_unavailable')

    def test_resolve_from_files_and_env(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, 'token').write_text('abc123\n', encoding='utf-8')
            Path(directory, 'client.json').write_text(json.dumps({'port': 51234}), encoding='utf-8')
            with mock.patch.dict(os.environ, {}, clear=True):
                self.assertEqual(k87s_client.resolve_url(directory=directory), 'http://127.0.0.1:51234')
                self.assertEqual(k87s_client.resolve_token(directory=directory), 'abc123')
                os.environ['K87S_URL'] = 'http://127.0.0.1:9/'
                os.environ['K87S_TOKEN'] = 'env-token'
                self.assertEqual(k87s_client.resolve_url(directory=directory), 'http://127.0.0.1:9')
                self.assertEqual(k87s_client.resolve_token(directory=directory), 'env-token')


class CliTests(unittest.TestCase):
    def setUp(self):
        self.fixture = ServiceFixture(self)
        self.env = mock.patch.dict(os.environ, {'K87S_URL': self.fixture.base, 'K87S_TOKEN': 'secret'})
        self.env.start()
        self.addCleanup(self.env.stop)

    def run_cli(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = k87s.main(list(argv))
        return code, out.getvalue(), err.getvalue()

    def test_state_and_status_json(self):
        code, out, err = self.run_cli('state', '--json')
        self.assertEqual(code, 0, err)
        self.assertEqual(json.loads(out)['lighting']['main']['effect'], 2)
        code, out, err = self.run_cli('status')
        self.assertEqual(code, 0, err)
        self.assertTrue(json.loads(out)['connected'])

    def test_set_and_preset(self):
        code, out, err = self.run_cli('set', '--main-brightness', '25', '--main-color', '#00ff00', '--json')
        self.assertEqual(code, 0, err)
        self.assertEqual(self.fixture.world.config[9], 25)
        self.assertEqual(self.fixture.world.config[14:17], bytes.fromhex('00ff00'))
        code, out, err = self.run_cli('off')
        self.assertEqual(code, 0, err)
        self.assertEqual(self.fixture.world.config[9], 0)
        code, out, err = self.run_cli('on')
        self.assertEqual(code, 0, err)
        self.assertEqual(self.fixture.world.config[9], 100)

    def test_set_without_fields_is_usage_error(self):
        code, out, err = self.run_cli('set')
        self.assertEqual(code, 2)
        self.assertIn('at least one field', err)

    def test_invalid_effect_reports_client_error(self):
        code, out, err = self.run_cli('set', '--main-effect', 'light-99')
        self.assertEqual(code, 2)
        self.assertIn('invalid_request', err)

    def test_snapshot_and_restore_cli(self):
        code, out, err = self.run_cli('snapshot')
        self.assertEqual(code, 0, err)
        original = out.strip()
        self.run_cli('set', '--main-color', '#00ff00')
        code, out, err = self.run_cli('restore', '--config', original, '--json')
        self.assertEqual(code, 0, err)
        self.assertEqual(self.fixture.world.config.hex(), original)


if __name__ == '__main__':
    unittest.main()
