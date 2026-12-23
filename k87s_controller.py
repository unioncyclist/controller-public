"""Read-modify-write controller for the K87S main config.

All device access is serialized; every write is the verified main-config write followed by the
address-8 companion write. The controller never retries without reading back first, because a
timed-out write may already have taken effect.
"""
import json
import os
import threading
import time
from collections import deque
from datetime import datetime, timedelta, timezone
from pathlib import Path

import keyboard_protocol as protocol


class ControllerError(Exception):
    def __init__(self, code, message, **details):
        super().__init__(message)
        self.code = code
        self.message = message
        self.details = details

    def to_dict(self):
        return {'code': self.code, 'message': self.message, **self.details}


def _utc8_now():
    return datetime.now(timezone(timedelta(hours=8))).isoformat(timespec='seconds')


class _WindowsDevice:
    def __init__(self, info, device):
        self.info = info
        self._device = device

    def __enter__(self):
        self._device.__enter__()
        return self

    def __exit__(self, *args):
        return self._device.__exit__(*args)

    def exchange(self, packet):
        return self._device.exchange(packet)


class K87SController:
    MIN_WRITE_INTERVAL_S = 0.3
    MAX_WRITES_PER_MINUTE = 20

    PRESETS = {
        # Matches the verified single-packet both() profiles: off=(4,1), common=(0,0).
        'off': {'main': {'brightness': 0},
                'side': {'brightness': 0, 'effect': 4, 'speed': 3}},
        'on': {'main': {'brightness': 100},
               'side': {'brightness': 100, 'effect': 0, 'speed': 4}},
    }

    def __init__(self, device_factory=None, *, vendor_running=None, journal=None,
                 snapshot_path=None, sleep=time.sleep, monotonic=time.monotonic,
                 preflight_delay=0.25, settle_delay=0.3,
                 min_interval=None, max_writes_per_minute=None, vendor_mode='warn'):
        self._device_factory = device_factory or self._open_windows_device
        self._vendor_running = vendor_running or (lambda: [])
        self._journal = journal
        self._sleep = sleep
        self._monotonic = monotonic
        self.preflight_delay = preflight_delay
        self.settle_delay = settle_delay
        self.min_interval = self.MIN_WRITE_INTERVAL_S if min_interval is None else min_interval
        self.max_writes_per_minute = (self.MAX_WRITES_PER_MINUTE
                                      if max_writes_per_minute is None
                                      else max_writes_per_minute)
        self.vendor_mode = vendor_mode
        self.snapshot_path = Path(snapshot_path) if snapshot_path else (
            Path(os.environ.get('LOCALAPPDATA', Path.home())) / 'K87SControl' / 'session-backup.json')
        self._lock = threading.RLock()
        self._write_times = deque()
        self._writes_total = 0
        self._session_snapshot = None
        self._last_error = None
        self._lighting_memory = {'main': None, 'side': None}

    # ---------------------------------------------------------------- device access
    @staticmethod
    def _open_windows_device():
        import windows_hid
        devices = windows_hid.discover()
        try:
            info = windows_hid.select_control(devices)
        except RuntimeError as exc:
            text = str(exc)
            code = 'device_ambiguous' if 'found 2' in text or 'found 3' in text else 'device_not_found'
            raise ControllerError(code, text) from None
        return _WindowsDevice(info, windows_hid.Device(info))

    def _open_device(self):
        try:
            return self._device_factory()
        except ControllerError:
            raise
        except RuntimeError as exc:
            text = str(exc)
            count = None
            for part in text.replace(',', ' ').split():
                if part.isdigit() and int(part) > 0:
                    count = int(part)
            code = 'device_ambiguous' if count and count > 1 else 'device_not_found'
            raise ControllerError(code, text) from None
        except OSError as exc:
            raise ControllerError('device_io', f'Cannot open HID device: {exc}') from None

    @staticmethod
    def _device_info(info):
        keys = ('path', 'product', 'manufacturer', 'vid', 'pid',
                'usage_page', 'usage', 'input_length', 'output_length')
        return {key: info.get(key) for key in keys}

    def _read(self, device):
        try:
            reply = device.exchange(protocol.read_config_packet())
        except (TimeoutError, OSError, ValueError) as exc:
            raise ControllerError('device_io', f'Config read failed: {exc}') from None
        try:
            return protocol.parse_config_reply(reply)
        except ValueError as exc:
            raise ControllerError('device_io', f'Invalid config reply: {exc}') from None

    def _safe_read(self, device):
        return self._read(device)

    # ---------------------------------------------------------------- snapshot/journal
    def _emit(self, event):
        if self._journal is None:
            return
        try:
            self._journal(event)
        except Exception:
            pass

    def _write_snapshot_file(self, payload):
        self.snapshot_path.parent.mkdir(parents=True, exist_ok=True)
        temporary = self.snapshot_path.with_suffix(self.snapshot_path.suffix + '.tmp')
        temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding='utf-8')
        os.replace(temporary, self.snapshot_path)

    def _ensure_snapshot(self, config, info):
        if self._session_snapshot is not None:
            return
        payload = {
            'taken_at': _utc8_now(),
            'device': self._device_info(info),
            'config_hex': config.hex(),
            'lighting': protocol.parse_lighting(config),
        }
        try:
            self._write_snapshot_file(payload)
        except OSError as exc:
            raise ControllerError('snapshot_failed', f'Cannot save session snapshot: {exc}') from None
        self._session_snapshot = payload

    def snapshot(self):
        with self._lock:
            try:
                with self._open_device() as device:
                    config = self._read(device)
                    info = device.info
            except ControllerError:
                raise
            payload = {
                'taken_at': _utc8_now(),
                'device': self._device_info(info),
                'config_hex': config.hex(),
                'lighting': protocol.parse_lighting(config),
            }
            try:
                self._write_snapshot_file(payload)
            except OSError as exc:
                raise ControllerError('snapshot_failed', f'Cannot save snapshot: {exc}') from None
            self._session_snapshot = payload
            return payload

    def _load_session_snapshot(self):
        if self._session_snapshot is not None:
            return self._session_snapshot
        try:
            payload = json.loads(self.snapshot_path.read_text(encoding='utf-8'))
        except FileNotFoundError:
            raise ControllerError('no_snapshot', 'No session snapshot exists; take one first') from None
        except (OSError, ValueError) as exc:
            raise ControllerError('no_snapshot', f'Cannot read session snapshot: {exc}') from None
        self._session_snapshot = payload
        return payload

    # ---------------------------------------------------------------- rate limiting
    def _prune_writes(self):
        now = self._monotonic()
        while self._write_times and now - self._write_times[0] >= 60:
            self._write_times.popleft()

    def _check_rate(self):
        self._prune_writes()
        now = self._monotonic()
        if len(self._write_times) >= self.max_writes_per_minute:
            raise ControllerError('rate_limited', 'More than %d writes in one minute' % self.max_writes_per_minute,
                                  retry_after_s=60)
        if self._write_times and now - self._write_times[-1] < self.min_interval:
            wait = self.min_interval - (now - self._write_times[-1])
            raise ControllerError('rate_limited', 'Writes must be at least %.2f s apart' % self.min_interval,
                                  retry_after_s=round(wait, 3))

    def _record_write(self):
        self._write_times.append(self._monotonic())
        self._writes_total += 1

    @property
    def writes_total(self):
        return self._writes_total

    @property
    def writes_last_minute(self):
        with self._lock:
            self._prune_writes()
            return len(self._write_times)

    def _check_vendor(self):
        processes = list(self._vendor_running() or [])
        if processes and self.vendor_mode == 'block':
            raise ControllerError('vendor_conflict', 'MCHOSE HUB is running; refusing to write',
                                  processes=processes[:10])
        return processes

    # ---------------------------------------------------------------- reads
    def read_state(self):
        with self._lock:
            with self._open_device() as device:
                config = self._read(device)
                info = self._device_info(device.info)
            lighting = protocol.parse_lighting(config)
            return {
                'connected': True,
                'device': info,
                'config_hex': config.hex(),
                'lighting': lighting,
                'lighting_switch': {
                    'main': bool(lighting['main']['brightness']),
                    'side': bool(lighting['side']['brightness']),
                },
                'performance': protocol.parse_performance(config),
                'indicator_mode': protocol.indicator_mode_state(config),
                'writes_total': self._writes_total,
                'writes_last_minute': self.writes_last_minute,
                'vendor_processes': list(self._vendor_running() or []),
            }

    def status(self):
        with self._lock:
            processes = list(self._vendor_running() or [])
            result = {
                'connected': False,
                'device': None,
                'vendor_processes': processes,
                'vendor_mode': self.vendor_mode,
                'writes_total': self._writes_total,
                'writes_last_minute': self.writes_last_minute,
                'rate_limit': {'min_interval_s': self.min_interval,
                               'max_writes_per_minute': self.max_writes_per_minute},
                'last_error': self._last_error,
            }
            try:
                with self._open_device() as device:
                    config = self._read(device)
                    result.update({
                        'connected': True,
                        'device': self._device_info(device.info),
                        'lighting': protocol.parse_lighting(config),
                        'performance': protocol.parse_performance(config),
                        'indicator_mode': protocol.indicator_mode_state(config),
                    })
            except ControllerError as exc:
                self._last_error = exc.to_dict()
                result['last_error'] = self._last_error
                result['error'] = self._last_error
            return result

    # ---------------------------------------------------------------- writes
    def _exchange(self, device, packet):
        try:
            return device.exchange(packet), None
        except (TimeoutError, OSError, ValueError) as exc:
            return None, exc

    def _perform_write(self, device, before, target):
        main = protocol.restore_packet(target)
        companion = protocol.companion_packet(target)
        ack_main = None
        ack_main, error = self._exchange(device, main)
        if error is not None:
            actual = self._safe_read(device)
            if actual == target:
                ack_main = None  # ACK was lost, the write landed
            elif actual == before:
                ack_main, error = self._exchange(device, main)
                if error is not None:
                    actual = self._safe_read(device)
                    if actual != target:
                        raise ControllerError('write_failed', 'Main config write failed',
                                              before_hex=before.hex(), target_hex=target.hex(),
                                              actual_hex=actual.hex(), cause=str(error))
            else:
                raise ControllerError('write_failed', 'Main config changed while writing',
                                      before_hex=before.hex(), target_hex=target.hex(),
                                      actual_hex=actual.hex(), cause=str(error))

        ack_companion, error = self._exchange(device, companion)
        if error is not None:
            ack_companion, error = self._exchange(device, companion)
            if error is not None:
                raise ControllerError('companion_failed',
                                      'Address-8 companion write failed; main config was applied',
                                      before_hex=before.hex(), target_hex=target.hex(),
                                      main_ack_hex=ack_main.hex() if ack_main else None,
                                      cause=str(error))

        self._sleep(self.settle_delay)
        after = self._safe_read(device)
        if after != target:
            raise ControllerError('verify_failed', 'Readback does not match the requested config',
                                  before_hex=before.hex(), target_hex=target.hex(),
                                  actual_hex=after.hex())
        self._record_write()
        return {
            'main_packet_hex': main.hex(),
            'companion_packet_hex': companion.hex(),
            'main_ack_hex': ack_main.hex() if ack_main else None,
            'companion_ack_hex': ack_companion.hex() if ack_companion else None,
        }

    def _reject_unsafe_side_mode(self, patch, target):
        """Side effect/speed share bytes 24/26 with the address-8 keyboard-behaviour state.

        Only the two captured pairs are known-safe. Arbitrary side effects (for example
        breathing -> (3,0)) mirror into the address-8 companion and have reproduced the
        stuck-Fn / Windows-key-lock failure, so refuse them until that mapping is captured.
        """
        side = patch.get('side') if isinstance(patch, dict) else None
        if not isinstance(side, dict) or not ({'effect', 'speed'} & set(side)):
            return
        state = protocol.indicator_mode_state(target)
        if state['indicator_mode'] == 'unknown':
            raise ControllerError(
                'unsafe_side_mode',
                'Side effect/speed would set an unverified indicator-mode pair; '
                'only common (0,0) and off (4,1) are known-safe',
                pair=state['indicator_mode_pair'])

    def _expand_lighting_switch(self, patch, base):
        """Translate the web UI's lighting master switch into brightness fields.

        The switch is deliberately implemented as brightness 0 / restore-brightness:
        effects, colours, speed and the side-mode byte stay untouched.  It is not a
        separate firmware bit in the captured legacy protocol.
        """
        if not isinstance(patch, dict) or 'lighting' not in patch:
            return patch, dict(self._lighting_memory)
        value = patch['lighting']
        if type(value) is not bool:
            raise ControllerError('invalid_request', "'lighting' must be true or false")
        if set(patch) != {'lighting'}:
            raise ControllerError('invalid_request',
                                  "'lighting' cannot be combined with other lighting fields")
        state = protocol.parse_lighting(base)
        memory = dict(self._lighting_memory)
        if value:
            target_main = memory['main'] or state['main']['brightness'] or 100
            target_side = memory['side'] or state['side']['brightness'] or 100
        else:
            if state['main']['brightness']:
                memory['main'] = state['main']['brightness']
            if state['side']['brightness']:
                memory['side'] = state['side']['brightness']
            target_main = 0
            target_side = 0
        return {
            'main': {'brightness': target_main},
            'side': {'brightness': target_side},
        }, memory

    def _remember_brightness(self, config):
        state = protocol.parse_lighting(config)
        if state['main']['brightness']:
            self._lighting_memory['main'] = state['main']['brightness']
        if state['side']['brightness']:
            self._lighting_memory['side'] = state['side']['brightness']

    def _result(self, before, after, target, write=None, dry_run=False, changed=True):
        return {
            'changed': changed,
            'dry_run': dry_run,
            'before': protocol.parse_lighting(before),
            'after': protocol.parse_lighting(after),
            'performance_before': protocol.parse_performance(before),
            'performance_after': protocol.parse_performance(after),
            'target_config_hex': None if target is None else target.hex(),
            'write': write,
            'writes_total': self._writes_total,
            'writes_last_minute': self.writes_last_minute,
        }

    def apply_lighting(self, patch, force=False, dry_run=False, allow_unverified_side=False):
        with self._lock:
            vendor = self._check_vendor()
            if dry_run:
                with self._open_device() as device:
                    before = self._read(device)
                try:
                    patch, memory = self._expand_lighting_switch(patch, before)
                    target = protocol.apply_lighting(before, patch)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
                if not allow_unverified_side:
                    self._reject_unsafe_side_mode(patch, target)
                main = protocol.restore_packet(target)
                companion = protocol.companion_packet(target)
                result = self._result(before, target, target,
                                      write={'main_packet_hex': main.hex(),
                                             'companion_packet_hex': companion.hex(),
                                             'main_ack_hex': None, 'companion_ack_hex': None},
                                      dry_run=True, changed=target != before)
                result['vendor_processes'] = vendor
                return result

            started = self._monotonic()
            with self._open_device() as device:
                before = self._read(device)
                self._sleep(self.preflight_delay)
                current = self._read(device)
                if current != before:
                    raise ControllerError('interference',
                                          'Config changed between preflight reads; no write sent',
                                          before_hex=before.hex(), current_hex=current.hex())
                try:
                    patch, memory = self._expand_lighting_switch(patch, current)
                    target = protocol.apply_lighting(current, patch)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
                if not allow_unverified_side:
                    self._reject_unsafe_side_mode(patch, target)
                if target == current and not force:
                    result = self._result(current, current, current, changed=False)
                    result['vendor_processes'] = vendor
                    self._lighting_memory.update(memory)
                    return result
                self._check_rate()
                self._ensure_snapshot(current, device.info)
                write = self._perform_write(device, current, target)
            self._lighting_memory.update(memory)
            self._remember_brightness(target)
            result = self._result(current, target, target, write=write)
            result['vendor_processes'] = vendor
            self._emit({
                'event': 'lighting_write', 'at': _utc8_now(),
                'before_hex': current.hex(), 'target_hex': target.hex(),
                'writes_total': self._writes_total,
                'duration_ms': round((self._monotonic() - started) * 1000, 1),
            })
            return result

    def apply_settings(self, patch, force=False, dry_run=False, allow_risky=False):
        """Change keyboard-behaviour bytes using the same serialized read-modify-write path."""
        with self._lock:
            vendor = self._check_vendor()
            if isinstance(patch, dict) and 'mac_mode' in patch and not allow_risky:
                raise ControllerError(
                    'risky_setting',
                    'mac_mode can switch the keyboard into the Mac layer / lock keys; '
                    'pass allow_risky=true only with the keyboard in front of you')
            if isinstance(patch, dict):
                unsupported = sorted(
                    name for name in patch
                    if name in protocol.PERFORMANCE_LAYOUT
                    and not protocol.setting_info(name)['applicable'])
                if unsupported:
                    reasons = {name: protocol.setting_info(name)['reason'] for name in unsupported}
                    raise ControllerError(
                        'unsupported_setting',
                        'These fields are not applicable to the K87S in USB mode: '
                        + ', '.join(unsupported),
                        fields=unsupported, reasons=reasons)
            if dry_run:
                with self._open_device() as device:
                    before = self._read(device)
                try:
                    target = protocol.apply_settings(before, patch)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
                main = protocol.restore_packet(target)
                companion = protocol.companion_packet(target)
                result = self._result(before, target, target,
                                      write={'main_packet_hex': main.hex(),
                                             'companion_packet_hex': companion.hex(),
                                             'main_ack_hex': None, 'companion_ack_hex': None},
                                      dry_run=True, changed=target != before)
                result['vendor_processes'] = vendor
                return result

            started = self._monotonic()
            with self._open_device() as device:
                before = self._read(device)
                self._sleep(self.preflight_delay)
                current = self._read(device)
                if current != before:
                    raise ControllerError('interference',
                                          'Config changed between preflight reads; no write sent',
                                          before_hex=before.hex(), current_hex=current.hex())
                try:
                    target = protocol.apply_settings(current, patch)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
                if target == current and not force:
                    result = self._result(current, current, current, changed=False)
                    result['vendor_processes'] = vendor
                    return result
                self._check_rate()
                self._ensure_snapshot(current, device.info)
                write = self._perform_write(device, current, target)
            result = self._result(current, target, target, write=write)
            result['vendor_processes'] = vendor
            self._emit({
                'event': 'settings_write', 'at': _utc8_now(),
                'before_hex': current.hex(), 'target_hex': target.hex(),
                'writes_total': self._writes_total,
                'duration_ms': round((self._monotonic() - started) * 1000, 1),
            })
            return result

    def capabilities(self):
        return protocol.capabilities()

    def apply_preset(self, name):
        try:
            patch = self.PRESETS[name]
        except (KeyError, TypeError):
            raise ControllerError('invalid_request', "Preset must be 'on' or 'off'") from None
        return self.apply_lighting(patch)

    def restore(self, config_hex=None, force=False):
        with self._lock:
            self._check_vendor()
            payload = None
            if config_hex is None:
                payload = self._load_session_snapshot()
                target = bytes.fromhex(payload['config_hex'])
            else:
                try:
                    target = bytes.fromhex(config_hex)
                except (TypeError, ValueError):
                    raise ControllerError('invalid_request', 'config_hex is not valid hexadecimal') from None
                try:
                    protocol._validate_config(target)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
            started = self._monotonic()
            with self._open_device() as device:
                before = self._read(device)
                info = self._device_info(device.info)
                if payload is not None:
                    saved = payload.get('device') or {}
                    if (saved.get('vid'), saved.get('pid')) != (info.get('vid'), info.get('pid')):
                        raise ControllerError('device_mismatch',
                                              'Snapshot belongs to a different device',
                                              snapshot_device=saved, current_device=info)
                try:
                    protocol._validate_config(target)
                except ValueError as exc:
                    raise ControllerError('invalid_request', str(exc)) from None
                if target == before and not force:
                    return self._result(before, before, before, changed=False)
                self._check_rate()
                write = self._perform_write(device, before, target)
            self._remember_brightness(target)
            result = self._result(before, target, target, write=write)
            result['device'] = info
            self._emit({
                'event': 'restore', 'at': _utc8_now(),
                'before_hex': before.hex(), 'target_hex': target.hex(),
                'writes_total': self._writes_total,
                'duration_ms': round((self._monotonic() - started) * 1000, 1),
            })
            return result
