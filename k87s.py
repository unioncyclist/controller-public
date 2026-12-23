"""Command line entry point for the K87S lighting control service."""
import argparse
import json
import sys
from pathlib import Path

import k87s_client
from k87s_client import ClientError


def _print_json(value):
    print(json.dumps(value, ensure_ascii=False, indent=2))


def _print_lighting(state):
    if not state:
        return
    for band in ('main', 'side'):
        if band not in state:
            continue
        item = state[band]
        print(f"{band:5s} effect={item.get('effect')} ({item.get('effect_name') or item.get('effect_id') or 'unknown'}) "
              f"brightness={item.get('brightness')} speed={item.get('speed')} "
              f"color={item.get('color')} color_disabled={item.get('color_disabled')}")


def _print_state(state):
    if not state:
        return
    _print_lighting(state.get('lighting'))
    performance = state.get('performance') or {}
    if performance:
        print('settings: ' + ' '.join(f'{name}={value}' for name, value in performance.items()))


def _handle_error(exc):
    if isinstance(exc, ClientError):
        print(f"error: {exc.code}: {exc.message}", file=sys.stderr)
    else:
        print(f"error: {exc.__class__.__name__}: {exc}", file=sys.stderr)
    return 2


def _lighting_patch(args):
    patch = {}
    for band, prefix in (('main', 'main'), ('side', 'side')):
        values = {}
        for field in ('effect', 'brightness', 'speed', 'direction', 'color'):
            value = getattr(args, f'{prefix}_{field}', None)
            if value is not None:
                values[field] = value
        if values:
            patch[band] = values
    return patch


def _settings_patch(args):
    patch = {}
    for item in args.set_field or []:
        if '=' not in item:
            raise ClientError('invalid_request', f'--set expects NAME=VALUE, got {item!r}')
        name, raw = item.split('=', 1)
        name = name.strip()
        raw = raw.strip()
        try:
            value = int(raw, 0)
        except ValueError:
            lowered = raw.lower()
            if lowered in ('true', 'on', 'yes'):
                value = 1
            elif lowered in ('false', 'off', 'no'):
                value = 0
            else:
                raise ClientError('invalid_request', f'Invalid integer for {name}: {raw!r}') from None
        patch[name] = value
    return patch


def _doctor(args):
    print(f'service: {k87s_client.resolve_url()}')
    token = k87s_client.resolve_token()
    print(f'token: {"present" if token else "missing"} ({k87s_client.data_dir() / "token"})')
    healthy = False
    try:
        health = k87s_client.K87SClient().health()
        healthy = True
        print(f'health: {json.dumps(health, ensure_ascii=False)}')
    except ClientError as exc:
        print(f'health: unavailable ({exc.code}: {exc.message})')
    try:
        import windows_hid
        devices = windows_hid.discover()
        control = [d for d in devices if (d.get('vid'), d.get('pid')) == (0x3837, 0x200e)
                   and 'vid_3837&pid_200e&mi_01' in d.get('path', '').lower()]
        print(f'hid: {len(devices)} interface(s), {len(control)} control candidate(s)')
        for device in control[:2]:
            print(f"  {device.get('product')!r} usage={device.get('usage_page')}/{device.get('usage')} "
                  f"reports={device.get('input_length')}/{device.get('output_length')}")
    except Exception as exc:
        print(f'hid: probe failed ({exc})')
    try:
        from k87s_process import vendor_processes
        print(f'vendor processes: {vendor_processes() or "none"}')
    except Exception as exc:
        print(f'vendor processes: probe failed ({exc})')
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                            r'Software\Microsoft\Windows\CurrentVersion\Run') as key:
            value, _ = winreg.QueryValueEx(key, 'K87SControl')
        print(f'autostart: {value}')
    except FileNotFoundError:
        print('autostart: not installed')
    except OSError as exc:
        print(f'autostart: unreadable ({exc})')
    return 0 if healthy else 2


def _install_autostart(args):
    import winreg
    script = Path(__file__).resolve()
    python = Path(args.python) if args.python else Path(sys.executable)
    if python.name.lower() == 'python.exe':
        candidate = python.with_name('pythonw.exe')
        if candidate.exists():
            python = candidate
    command = f'"{python}" "{script}" serve --port {args.port}'
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                        r'Software\Microsoft\Windows\CurrentVersion\Run', 0,
                        winreg.KEY_SET_VALUE) as key:
        winreg.SetValueEx(key, 'K87SControl', 0, winreg.REG_SZ, command)
    print(command)
    return 0


def _uninstall_autostart(args):
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER,
                            r'Software\Microsoft\Windows\CurrentVersion\Run', 0,
                            winreg.KEY_SET_VALUE) as key:
            winreg.DeleteValue(key, 'K87SControl')
        print('autostart removed')
    except FileNotFoundError:
        print('autostart was not installed')
    return 0


def build_parser():
    parser = argparse.ArgumentParser(prog='k87s.py', description='K87S lighting control service and client')
    sub = parser.add_subparsers(dest='command', required=True)

    serve = sub.add_parser('serve', help='run the local control service')
    serve.add_argument('--port', type=int, default=k87s_client.DEFAULT_PORT)
    serve.add_argument('--no-auth', action='store_true', help='disable bearer-token auth (development only)')
    serve.add_argument('--log-dir', default=None)
    serve.add_argument('--vendor-app', choices=('warn', 'block'), default='warn')
    serve.add_argument('--quiet', action='store_true')

    sub.add_parser('stop', help='stop the running service')
    sub.add_parser('doctor', help='read-only diagnostics')

    for name in ('status', 'state'):
        command = sub.add_parser(name)
        command.add_argument('--json', action='store_true')
    sub.add_parser('capabilities', help='list supported lighting and settings fields')

    for name in ('on', 'off'):
        command = sub.add_parser(name)
        command.add_argument('--json', action='store_true')

    switch_parser = sub.add_parser(
        'switch', help='turn all keyboard lighting on/off, keeping effects/colours')
    switch_parser.add_argument('state', choices=('on', 'off'))
    switch_parser.add_argument('--json', action='store_true')

    set_parser = sub.add_parser('set', help='change lighting fields (read-modify-write)')
    set_parser.add_argument('--main-effect')
    set_parser.add_argument('--main-brightness', type=int)
    set_parser.add_argument('--main-speed', type=int)
    set_parser.add_argument('--main-direction', type=int)
    set_parser.add_argument('--main-color')
    set_parser.add_argument('--side-effect')
    set_parser.add_argument('--side-brightness', type=int)
    set_parser.add_argument('--side-speed', type=int)
    set_parser.add_argument('--side-color')
    set_parser.add_argument('--force', action='store_true')
    set_parser.add_argument('--dry-run', action='store_true')
    set_parser.add_argument('--allow-unverified-side', action='store_true',
                            help='DANGER: allow side effect/speed pairs that are not '
                                 '(0,0)/(4,1); watch Fn/Windows keys while testing')
    set_parser.add_argument('--json', action='store_true')

    settings_parser = sub.add_parser('settings', help='change keyboard-behaviour fields')
    settings_parser.add_argument('--set', dest='set_field', action='append', default=[],
                                 metavar='NAME=VALUE', help='repeatable, e.g. --set sleep_time=10')
    settings_parser.add_argument('--force', action='store_true')
    settings_parser.add_argument('--dry-run', action='store_true')
    settings_parser.add_argument('--allow-risky', action='store_true',
                                 help='allow mac_mode (may switch to the Mac layer / lock keys)')
    settings_parser.add_argument('--json', action='store_true')

    snapshot = sub.add_parser('snapshot')
    snapshot.add_argument('--json', action='store_true')
    restore = sub.add_parser('restore')
    restore.add_argument('--config', dest='config_hex')
    restore.add_argument('--force', action='store_true')
    restore.add_argument('--json', action='store_true')

    install = sub.add_parser('install-autostart')
    install.add_argument('--port', type=int, default=k87s_client.DEFAULT_PORT)
    install.add_argument('--python')
    sub.add_parser('uninstall-autostart')
    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    if args.command == 'serve':
        try:
            from k87s_service import serve
            serve(port=args.port, no_auth=args.no_auth, log_dir=args.log_dir,
                  vendor_mode=args.vendor_app, quiet=args.quiet)
        except OSError as exc:
            print(f'error: cannot start service: {exc}', file=sys.stderr)
            return 2
        except RuntimeError as exc:
            print(f'error: {exc}', file=sys.stderr)
            return 2
        return 0
    if args.command == 'doctor':
        return _doctor(args)
    if args.command == 'install-autostart':
        return _install_autostart(args)
    if args.command == 'uninstall-autostart':
        return _uninstall_autostart(args)

    client = k87s_client.K87SClient()
    try:
        if args.command == 'stop':
            _print_json(client.stop())
        elif args.command == 'status':
            result = client.status()
            _print_json(result) if args.json else print(json.dumps(result, ensure_ascii=False))
        elif args.command == 'state':
            result = client.state()
            _print_json(result) if args.json else _print_state(result)
        elif args.command == 'capabilities':
            _print_json(client.capabilities())
        elif args.command == 'settings':
            patch = _settings_patch(args)
            if not patch:
                print('error: settings needs at least one --set', file=sys.stderr)
                return 2
            result = client.settings(patch, force=args.force, dry_run=args.dry_run,
                                     allow_risky=args.allow_risky)
            if args.json:
                _print_json(result)
            else:
                print(f"changed={result.get('changed')} dry_run={result.get('dry_run')}")
                _print_state({'lighting': result.get('after'),
                              'performance': result.get('performance_after')})
        elif args.command in ('on', 'off'):
            result = client.preset(args.command)
            if args.json:
                _print_json(result)
            else:
                print(f"{args.command}: changed={result.get('changed')}")
                _print_lighting(result.get('after'))
        elif args.command == 'switch':
            result = client.lighting({'lighting': args.state == 'on'})
            if args.json:
                _print_json(result)
            else:
                print(f"lighting {args.state}: changed={result.get('changed')}")
                _print_lighting(result.get('after'))
        elif args.command == 'set':
            patch = _lighting_patch(args)
            if not patch:
                print('error: set needs at least one field', file=sys.stderr)
                return 2
            result = client.lighting(patch, force=args.force, dry_run=args.dry_run,
                                     allow_unverified_side=args.allow_unverified_side)
            if args.json:
                _print_json(result)
            else:
                print(f"changed={result.get('changed')} dry_run={result.get('dry_run')}")
                _print_lighting(result.get('after'))
        elif args.command == 'snapshot':
            result = client.snapshot()
            _print_json(result) if args.json else print(result.get('config_hex'))
        elif args.command == 'restore':
            result = client.restore(args.config_hex, force=args.force)
            if args.json:
                _print_json(result)
            else:
                print(f"restored: changed={result.get('changed')}")
                _print_lighting(result.get('after'))
        else:  # pragma: no cover - argparse guarantees a command
            return 2
    except (ClientError, OSError) as exc:
        return _handle_error(exc)
    return 0


if __name__ == '__main__':
    sys.exit(main())
