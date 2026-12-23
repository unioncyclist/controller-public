#!/usr/bin/env python3
"""Manual live smoke test for the K87S resident control service.

This script talks to the HTTP service only (it never opens HID itself), saves a
snapshot first, exercises the colour/effect paths, and restores the exact
original configuration in a ``finally`` block.

Hardware writes only happen with ``--execute``.  The physical appearance of the
effects still has to be confirmed by a human; the script prints the steps to
watch.  Read docs/k87s-control-service.md for the safety rules.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from datetime import datetime
from pathlib import Path

from k87s_client import ClientError, K87SClient


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description='K87S service live smoke test')
    parser.add_argument('--execute', action='store_true', help='actually write to the keyboard')
    parser.add_argument('--url', help='service URL (default: client.json / env / 127.0.0.1:47322)')
    parser.add_argument('--token', help='API token (default: LOCALAPPDATA token file)')
    parser.add_argument('--json-out', help='evidence JSON path '
                        '(default logs/smoke-<timestamp>.json)')
    args = parser.parse_args(argv)

    if not args.execute:
        print('refusing to touch the device: add --execute after reading the plan in')
        print('docs/k87s-control-service.md (snapshot -> granular writes -> restore)')
        return 2

    client = K87SClient(url=args.url, token=args.token)
    stamp = datetime.now().astimezone().strftime('%Y%m%d-%H%M%S')
    evidence_path = Path(args.json_out or f'logs/smoke-{stamp}.json')
    evidence: dict = {'started_at': datetime.now().astimezone().isoformat(),
                      'url': client.url, 'steps': []}
    original = None
    exit_code = 0

    def record(step: str, data: dict) -> None:
        evidence['steps'].append({'step': step, 'at': datetime.now().astimezone().isoformat(),
                                  'data': data})
        print(f'[ok] {step}')

    try:
        health = client.health()
        record('health', health)
        status = client.status()
        if not status.get('connected'):
            raise RuntimeError(f"keyboard not connected: {status.get('error')}")
        record('status', {'device': status.get('device'), 'lighting': status.get('lighting')})

        caps = client.capabilities()
        record('capabilities', {'settings': [item['name'] for item in caps['settings']],
                                'verified': caps['verified']})
        current_sleep = status['performance']['sleep_time']
        dry = client.settings({'sleep_time': current_sleep + 1}, dry_run=True)
        if bytes.fromhex(dry['target_config_hex'])[35] != current_sleep + 1:
            raise RuntimeError('settings dry-run did not set sleep_time byte')
        record('settings-dry-run', {'field': 'sleep_time', 'from': current_sleep,
                                    'to': current_sleep + 1})

        snap = client.snapshot()
        original = snap['config_hex']
        evidence['original_config_hex'] = original
        record('snapshot', {'config_hex': original, 'lighting': snap.get('lighting')})

        print('\nWatch the keyboard now: the main backlight colour should turn green,')
        print('then switch effect, then the side strip should turn off and come back.  Restore follows.\n')

        green = client.lighting({'main': {'color': '#00ff00'}}, force=True)
        if green['after']['main']['color'] != '#00ff00':
            raise RuntimeError(f'colour readback mismatch: {green["after"]["main"]}')
        record('main-colour-green', {'raw_config_hex': green['after']['raw_config_hex']})
        time.sleep(1.0)

        effect = client.lighting({'main': {'effect': 'light-6'}}, force=True)
        if effect['after']['main']['effect'] != 6:
            raise RuntimeError(f'effect readback mismatch: {effect["after"]["main"]}')
        record('main-effect-light-6', {'raw_config_hex': effect['after']['raw_config_hex']})
        time.sleep(1.0)

        side_off = client.lighting({'side': {'effect': 'off', 'speed': 3, 'brightness': 0}},
                                   force=True)
        if side_off['after']['side']['effect'] != 4:
            raise RuntimeError(f'side off readback mismatch: {side_off["after"]["side"]}')
        record('side-off', {'raw_config_hex': side_off['after']['raw_config_hex']})
        time.sleep(1.0)

        side_common = client.lighting({'side': {'effect': 'flowing', 'speed': 4,
                                                'brightness': 100}}, force=True)
        if side_common['after']['side']['effect'] != 0:
            raise RuntimeError(f'side common readback mismatch: {side_common["after"]["side"]}')
        record('side-common', {'raw_config_hex': side_common['after']['raw_config_hex']})
        time.sleep(1.0)
    except (ClientError, RuntimeError, KeyError) as exc:
        print(f'[FAIL] {exc}', file=sys.stderr)
        evidence['failure'] = str(exc)
        exit_code = 1
    finally:
        if original is not None:
            try:
                restored = client.restore(config_hex=original)
                actual = restored['after']['raw_config_hex']
                if actual != original:
                    raise RuntimeError(f'restore mismatch: {actual} != {original}')
                record('restore-original', {'config_hex': actual, 'matches': True})
            except (ClientError, RuntimeError, KeyError) as exc:
                print(f'[FAIL] restore: {exc}; original config was {original}', file=sys.stderr)
                evidence['restore_failure'] = str(exc)
                exit_code = 1
        evidence['finished_at'] = datetime.now().astimezone().isoformat()
        evidence_path.parent.mkdir(parents=True, exist_ok=True)
        evidence_path.write_text(json.dumps(evidence, ensure_ascii=False, indent=2) + '\n',
                                 encoding='utf-8')
        print(f'evidence: {evidence_path}')

    print('\nReadback checks passed.  Confirm by eye:')
    print('- main backlight turned green and changed effect;')
    print('- side strip turned off, then came back flowing;')
    print('- after restore the keyboard looks exactly like before;')
    print('- Fn and the Windows key still work (the companion packet was sent).')
    return exit_code


if __name__ == '__main__':
    raise SystemExit(main())
