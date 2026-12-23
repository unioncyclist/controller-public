"""Zero-dependency client for the local K87S control service."""
import json
import os
import urllib.error
import urllib.request
from pathlib import Path

DEFAULT_PORT = 47322
DEFAULT_URL = f'http://127.0.0.1:{DEFAULT_PORT}'


class ClientError(Exception):
    def __init__(self, code, message, status=None, details=None):
        super().__init__(message)
        self.code = code
        self.message = message
        self.status = status
        self.details = details or {}


def data_dir():
    return Path(os.environ.get('LOCALAPPDATA', Path.home())) / 'K87SControl'


def read_token(directory=None):
    path = Path(directory or data_dir()) / 'token'
    try:
        return path.read_text(encoding='utf-8').strip()
    except FileNotFoundError:
        return None


def read_client_info(directory=None):
    path = Path(directory or data_dir()) / 'client.json'
    try:
        return json.loads(path.read_text(encoding='utf-8'))
    except (FileNotFoundError, ValueError, OSError):
        return None


def resolve_url(url=None, directory=None):
    if url:
        return url.rstrip('/')
    env = os.environ.get('K87S_URL')
    if env:
        return env.rstrip('/')
    info = read_client_info(directory)
    if info and info.get('port'):
        return f"http://127.0.0.1:{int(info['port'])}"
    return DEFAULT_URL


def resolve_token(token=None, directory=None):
    if token is not None:
        return token
    env = os.environ.get('K87S_TOKEN')
    if env is not None:
        return env
    return read_token(directory)


class K87SClient:
    def __init__(self, url=None, token=None, directory=None, timeout=10.0):
        self.url = resolve_url(url, directory)
        self.token = resolve_token(token, directory)
        self.timeout = timeout

    def _call(self, method, path, payload=None, timeout=None):
        data = None
        headers = {'Accept': 'application/json'}
        if payload is not None:
            data = json.dumps(payload).encode('utf-8')
            headers['Content-Type'] = 'application/json'
        if self.token:
            headers['Authorization'] = 'Bearer ' + self.token
        request = urllib.request.Request(self.url + path, data=data, headers=headers, method=method)
        try:
            with urllib.request.urlopen(request, timeout=timeout or self.timeout) as response:
                body = response.read()
                status = response.status
        except urllib.error.HTTPError as exc:
            body = exc.read()
            status = exc.code
        except urllib.error.URLError as exc:
            raise ClientError('service_unavailable', f'Cannot reach {self.url}: {exc.reason}') from None
        except TimeoutError:
            raise ClientError('timeout', f'Request to {self.url} timed out') from None
        try:
            parsed = json.loads(body.decode('utf-8'))
        except (UnicodeDecodeError, ValueError):
            raise ClientError('bad_response', f'Service returned non-JSON HTTP {status}', status) from None
        if not parsed.get('ok'):
            error = parsed.get('error') or {}
            raise ClientError(error.get('code', 'unknown'),
                              error.get('message', 'Unknown service error'),
                              status, error)
        return parsed.get('result')

    def health(self):
        return self._call('GET', '/v1/health', timeout=2.0)

    def status(self):
        return self._call('GET', '/v1/status')

    def state(self):
        return self._call('GET', '/v1/state')

    def capabilities(self):
        return self._call('GET', '/v1/capabilities')

    def lighting(self, patch, force=False, dry_run=False, allow_unverified_side=False):
        body = dict(patch)
        body['force'] = bool(force)
        body['dry_run'] = bool(dry_run)
        body['allow_unverified_side'] = bool(allow_unverified_side)
        return self._call('POST', '/v1/lighting', body)

    def settings(self, patch, force=False, dry_run=False, allow_risky=False):
        body = dict(patch)
        body['force'] = bool(force)
        body['dry_run'] = bool(dry_run)
        body['allow_risky'] = bool(allow_risky)
        return self._call('POST', '/v1/settings', body)

    def preset(self, name):
        return self._call('POST', '/v1/preset', {'name': name})

    def snapshot(self):
        return self._call('POST', '/v1/snapshot', {})

    def restore(self, config_hex=None, force=False):
        body = {'force': bool(force)}
        if config_hex is not None:
            body['config_hex'] = config_hex
        return self._call('POST', '/v1/restore', body)

    def stop(self):
        return self._call('POST', '/v1/stop', {}, timeout=2.0)
