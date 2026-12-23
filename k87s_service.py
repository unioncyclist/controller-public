"""Local HTTP control service for the K87S.

Loopback only, bearer-token authenticated, one controller instance serializes all HID access.
This is a user-mode protocol service, not a Windows kernel driver.
"""
import hmac
import json
import os
import secrets
import threading
import time
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from k87s_controller import ControllerError, K87SController
from k87s_process import vendor_processes

API_VERSION = 1
SERVICE_VERSION = '1.0.0'
DEFAULT_PORT = 47322
MAX_BODY = 8192
STATUS_BY_CODE = {
    'invalid_request': 400,
    'unauthorized': 401,
    'not_found': 404,
    'interference': 409,
    'vendor_conflict': 409,
    'device_mismatch': 409,
    'unsupported_setting': 409,
    'unsafe_side_mode': 409,
    'risky_setting': 409,
    'no_snapshot': 409,
    'rate_limited': 429,
    'device_not_found': 503,
    'device_ambiguous': 503,
    'device_io': 503,
    'device_offline': 503,
    'write_failed': 500,
    'companion_failed': 500,
    'verify_failed': 500,
    'snapshot_failed': 500,
}


def data_dir():
    return Path(os.environ.get('LOCALAPPDATA', Path.home())) / 'K87SControl'


def token_path(directory=None):
    return Path(directory or data_dir()) / 'token'


def client_json_path(directory=None):
    return Path(directory or data_dir()) / 'client.json'


def load_or_create_token(path):
    path = Path(path)
    try:
        token = path.read_text(encoding='utf-8').strip()
        if len(token) >= 32:
            return token
    except FileNotFoundError:
        pass
    token = secrets.token_hex(32)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(token + '\n', encoding='utf-8')
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass
    return token


def _utc8_now():
    return datetime.now(timezone(timedelta(hours=8))).isoformat(timespec='seconds')


class ServiceApp:
    def __init__(self, controller=None, token=None, journal=None, vendor_mode='warn',
                 snapshot_path=None, version=SERVICE_VERSION, started_at=None):
        self.token = token
        self.journal = journal or (lambda event: None)
        self.version = version
        self.started_at = started_at if started_at is not None else time.monotonic()
        self.stop_requested = False
        self.server = None
        self.controller = controller or K87SController(
            journal=self.journal, vendor_mode=vendor_mode, snapshot_path=snapshot_path,
            vendor_running=vendor_processes)

    def _authorized(self, headers):
        if self.token is None:
            return True
        value = headers.get('authorization', '')
        if not value.lower().startswith('bearer '):
            return False
        return hmac.compare_digest(value[7:].strip(), self.token)

    def _error(self, status, code, message, **details):
        return status, {'ok': False, 'api': API_VERSION,
                        'error': {'code': code, 'message': message, **details}}

    def dispatch(self, method, path, headers, body=b''):
        headers = {str(key).lower(): str(value) for key, value in (headers or {}).items()}
        if not self._authorized(headers):
            return self._error(401, 'unauthorized', 'Missing or invalid bearer token')
        path = path.split('?', 1)[0]
        try:
            if method == 'GET' and path == '/v1/health':
                return 200, {'ok': True, 'api': API_VERSION,
                             'result': {'status': 'ok', 'service_version': self.version,
                                        'pid': os.getpid(),
                                        'uptime_s': round(time.monotonic() - self.started_at, 1),
                                        'authenticated': self.token is not None}}
            if method == 'GET' and path == '/v1/status':
                return 200, {'ok': True, 'api': API_VERSION, 'result': self.controller.status()}
            if method == 'GET' and path == '/v1/state':
                result = self.controller.read_state()
                return 200, {'ok': True, 'api': API_VERSION, 'result': result}
            if method == 'GET' and path == '/v1/capabilities':
                return 200, {'ok': True, 'api': API_VERSION,
                             'result': self.controller.capabilities()}
            if method == 'POST' and path == '/v1/lighting':
                return self._lighting(body)
            if method == 'POST' and path == '/v1/settings':
                return self._settings(body)
            if method == 'POST' and path == '/v1/preset':
                payload = self._json_object(body)
                return 200, {'ok': True, 'api': API_VERSION,
                             'result': self.controller.apply_preset(payload.get('name'))}
            if method == 'POST' and path == '/v1/snapshot':
                return 200, {'ok': True, 'api': API_VERSION, 'result': self.controller.snapshot()}
            if method == 'POST' and path == '/v1/restore':
                payload = self._json_object(body)
                result = self.controller.restore(config_hex=payload.get('config_hex'),
                                                 force=bool(payload.get('force', False)))
                return 200, {'ok': True, 'api': API_VERSION, 'result': result}
            if method == 'POST' and path == '/v1/stop':
                self.stop_requested = True
                return 200, {'ok': True, 'api': API_VERSION,
                             'result': {'stopping': True, 'pid': os.getpid()}}
            if path.startswith('/v1/'):
                return self._error(404, 'not_found', f'Unknown endpoint: {path}')
            return self._error(404, 'not_found', 'Unknown endpoint')
        except ControllerError as exc:
            status = STATUS_BY_CODE.get(exc.code, 500)
            return status, {'ok': False, 'api': API_VERSION, 'error': exc.to_dict()}
        except ValueError as exc:
            return self._error(400, 'invalid_request', str(exc))
        except Exception as exc:  # pragma: no cover - defensive boundary
            return self._error(500, 'internal', f'Internal error: {exc.__class__.__name__}')

    def _json_object(self, body):
        if len(body) > MAX_BODY:
            raise ControllerError('invalid_request', f'Request body exceeds {MAX_BODY} bytes')
        try:
            payload = json.loads(body.decode('utf-8') or '{}')
        except (UnicodeDecodeError, ValueError):
            raise ControllerError('invalid_request', 'Body must be UTF-8 JSON') from None
        if not isinstance(payload, dict):
            raise ControllerError('invalid_request', 'Body must be a JSON object')
        return payload

    def _lighting(self, body):
        payload = self._json_object(body)
        force = bool(payload.pop('force', False))
        dry_run = bool(payload.pop('dry_run', False))
        allow_unverified_side = bool(payload.pop('allow_unverified_side', False))
        if not payload:
            raise ControllerError('invalid_request', 'No lighting fields supplied')
        result = self.controller.apply_lighting(
            payload, force=force, dry_run=dry_run,
            allow_unverified_side=allow_unverified_side)
        return 200, {'ok': True, 'api': API_VERSION, 'result': result}

    def _settings(self, body):
        payload = self._json_object(body)
        force = bool(payload.pop('force', False))
        dry_run = bool(payload.pop('dry_run', False))
        allow_risky = bool(payload.pop('allow_risky', False))
        if not payload:
            raise ControllerError('invalid_request', 'No settings fields supplied')
        result = self.controller.apply_settings(payload, force=force, dry_run=dry_run,
                                                allow_risky=allow_risky)
        return 200, {'ok': True, 'api': API_VERSION, 'result': result}


class K87SHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    # Do not let a second process bind the same port on Windows.
    allow_reuse_address = False

    def __init__(self, address, app):
        self.app = app
        super().__init__(address, K87SHandler)


class K87SHandler(BaseHTTPRequestHandler):
    server_version = 'K87SControl/' + SERVICE_VERSION
    sys_version = ''

    def log_message(self, fmt, *args):
        pass

    def _send(self, status, payload):
        body = json.dumps(payload, ensure_ascii=False).encode('utf-8')
        self.send_response(status)
        self.send_header('Content-Type', 'application/json; charset=utf-8')
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(body)

    def _dispatch(self, method):
        try:
            length = int(self.headers.get('Content-Length') or 0)
        except ValueError:
            length = 0
        if length > MAX_BODY:
            self._send(413, {'ok': False, 'api': API_VERSION,
                             'error': {'code': 'invalid_request',
                                       'message': f'Request body exceeds {MAX_BODY} bytes'}})
            return
        body = self.rfile.read(length) if length else b''
        status, payload = self.server.app.dispatch(method, self.path, dict(self.headers), body)
        self._send(status, payload)
        if self.server.app.stop_requested:
            threading.Thread(target=self.server.shutdown, daemon=True).start()

    def do_GET(self):
        self._dispatch('GET')

    def do_POST(self):
        self._dispatch('POST')

    def do_HEAD(self):
        self._send(405, {'ok': False, 'api': API_VERSION,
                         'error': {'code': 'method_not_allowed', 'message': 'HEAD is not supported'}})

    def do_OPTIONS(self):
        self._send(405, {'ok': False, 'api': API_VERSION,
                         'error': {'code': 'method_not_allowed', 'message': 'OPTIONS is not supported'}})

    do_DELETE = do_OPTIONS
    do_PUT = do_OPTIONS
    do_PATCH = do_OPTIONS


def _journal_writer(directory):
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)

    def write(event):
        record = {'at': _utc8_now(), **event}
        path = directory / ('service-' + datetime.now().strftime('%Y%m%d') + '.jsonl')
        with path.open('a', encoding='utf-8') as handle:
            handle.write(json.dumps(record, ensure_ascii=False) + '\n')
    return write


def write_client_file(port, directory=None):
    path = client_json_path(directory)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix('.json.tmp')
    temporary.write_text(json.dumps({'port': port, 'pid': os.getpid(),
                                     'started_at': _utc8_now(), 'api': API_VERSION}),
                         encoding='utf-8')
    os.replace(temporary, path)


def remove_client_file(directory=None):
    try:
        client_json_path(directory).unlink()
    except FileNotFoundError:
        pass


def _acquire_instance_lock():
    """Hold a per-user named mutex so two services cannot write HID at once."""
    if os.name != 'nt':
        return None
    import ctypes
    kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel32.CreateMutexW.restype = ctypes.c_void_p
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_wchar_p]
    handle = kernel32.CreateMutexW(None, False, 'Local\\K87SControl')
    if not handle:
        raise OSError('CreateMutexW failed')
    if ctypes.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
        kernel32.CloseHandle(handle)
        raise RuntimeError('another K87S control service is already running')
    return handle


def _release_instance_lock(handle):
    if handle is None:
        return
    import ctypes
    ctypes.WinDLL('kernel32', use_last_error=True).CloseHandle(handle)


def serve(port=DEFAULT_PORT, no_auth=False, log_dir=None, vendor_mode='warn',
          snapshot_path=None, directory=None, quiet=False):
    lock = _acquire_instance_lock()
    directory = Path(directory) if directory else data_dir()
    token = None if no_auth else load_or_create_token(token_path(directory))
    logs = Path(log_dir) if log_dir else directory / 'logs'
    journal = _journal_writer(logs)
    app = ServiceApp(token=token, journal=journal, vendor_mode=vendor_mode,
                     snapshot_path=snapshot_path or directory / 'session-backup.json')
    try:
        server = K87SHTTPServer(('127.0.0.1', port), app)
    except OSError:
        _release_instance_lock(lock)
        raise
    app.server = server
    actual_port = server.server_address[1]
    write_client_file(actual_port, directory)
    journal({'event': 'service_start', 'port': actual_port, 'pid': os.getpid(),
             'version': SERVICE_VERSION, 'auth': token is not None})
    if not quiet:
        print(f'K87S control service listening on http://127.0.0.1:{actual_port}')
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
        remove_client_file(directory)
        _release_instance_lock(lock)
        journal({'event': 'service_stop', 'pid': os.getpid()})
