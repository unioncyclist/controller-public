"""Capture-derived protocol for VID 3837 / PID 200E, main config, verified lighting regions."""
CONFIG_SIZE = 56
# Verified config addresses. 0 is the main config used everywhere else in this module; 8 is the
# companion block the vendor software always writes right after it (42/42 captured pairs).
VERIFIED_ADDRESSES = (0, 8)
COMPANION_ADDRESS = 8
# The web driver codec `xe` shows index 1 is `mac_mode` (low nibble). Bytes 0/2/3 are fixed
# 50 aa bb; 5000aabb and 5001aabb are therefore the same layout with mac_mode 0 and 1, not two
# unrelated magic values. Other layouts are still refused.
CONFIG_PREFIX = bytes.fromhex('50')
CONFIG_TRAILER = bytes.fromhex('aabb')
BRIGHTNESS_OFFSET = 9
BRIGHTNESS_OFFSETS = {"backlight": BRIGHTNESS_OFFSET, "indicator": 25}
INDICATOR_MODE_OFFSETS = (24, 26)
# Values confirmed by the user's own on-screen check on 2026-10-09: (4,1) is the indicator's closed
# mode and (0,0) the usual one. The 2026-10-08 capture labels had these two the other way round.
INDICATOR_MODE_PROFILES = {"off": (4, 1), "common": (0, 0)}


def brightness_offset(region):
    try:
        return BRIGHTNESS_OFFSETS[region]
    except (KeyError, TypeError):
        raise ValueError("Unknown brightness region") from None


def _validate_config(config):
    if (len(config) != CONFIG_SIZE or config[:1] != CONFIG_PREFIX
            or config[2:4] != CONFIG_TRAILER):
        raise ValueError('Unrecognized config layout; refusing write')
    if any(config[offset] > 100 for offset in BRIGHTNESS_OFFSETS.values()):
        raise ValueError('Unexpected brightness range; refusing write')


def _packet(opcode, payload=b'', address=0):
    if address not in VERIFIED_ADDRESSES:
        raise ValueError('Only the verified config addresses 0 and 8 are permitted')
    packet = bytearray(64)
    packet[:8] = bytes([0x55, opcode, 0, 0, CONFIG_SIZE, address, 0, 0])
    packet[8:8+len(payload)] = payload
    packet[3] = sum(packet[4:]) & 0xff
    return bytes(packet)


def read_config_packet():
    return _packet(5)


def parse_config_reply(packet):
    if len(packet) != 64 or packet[:3] != b'\xaa\x05\x00':
        raise ValueError('Not a successful main-config read reply')
    if packet[4:8] != b'\x38\x00\x00\x00':
        raise ValueError('Wrong config size or address')
    if packet[3] != sum(packet[4:]) & 0xff:
        raise ValueError('Reply checksum mismatch')
    config = packet[8:]
    _validate_config(config)
    return config


def brightness_packet(config, brightness, region="backlight"):
    _validate_config(config)
    if type(brightness) is not int or not 0 <= brightness <= 100:
        raise ValueError('Brightness must be an integer from 0 to 100')
    changed = bytearray(config)
    changed[brightness_offset(region)] = brightness
    return _packet(6, bytes(changed))


def restore_packet(config):
    _validate_config(config)
    return _packet(6, config)


def lighting_packet(config, backlight=None, indicator=None, mode=None):
    """One config write that changes any combination of the verified lighting fields together."""
    _validate_config(config)
    if backlight is None and indicator is None and mode is None:
        raise ValueError('Nothing to change')
    changed = bytearray(config)
    for region, value in (('backlight', backlight), ('indicator', indicator)):
        if value is None:
            continue
        if type(value) is not int or not 0 <= value <= 100:
            raise ValueError('Brightness must be an integer from 0 to 100')
        changed[brightness_offset(region)] = value
    if mode is not None:
        try:
            pair = INDICATOR_MODE_PROFILES[mode]
        except (KeyError, TypeError):
            raise ValueError("Only captured indicator profiles 'off' and 'common' are permitted") from None
        for offset, value in zip(INDICATOR_MODE_OFFSETS, pair):
            changed[offset] = value
    return _packet(6, bytes(changed))


def companion_packet(config):
    """Address-8 block the vendor software always sends after a main-config write.

    Captured rule (42/42 pairs across offplan/onplan/all): the payload is the main config with its
    eight-byte header stripped and the eight trailing bytes repeated, so it is derived from the live
    config instead of being replayed from a capture.
    """
    _validate_config(config)
    return _packet(6, config[8:] + config[48:], address=COMPANION_ADDRESS)


def indicator_mode_state(config):
    _validate_config(config)
    pair = tuple(config[offset] for offset in INDICATOR_MODE_OFFSETS)
    name = next((name for name, value in INDICATOR_MODE_PROFILES.items() if value == pair), "unknown")
    return {"indicator_mode": name, "indicator_mode_pair": list(pair)}


def indicator_mode_packet(config, profile):
    _validate_config(config)
    try:
        pair = INDICATOR_MODE_PROFILES[profile]
    except (KeyError, TypeError):
        raise ValueError("Only captured indicator profiles 'off' and 'common' are permitted") from None
    changed = bytearray(config)
    for offset, value in zip(INDICATOR_MODE_OFFSETS, pair):
        changed[offset] = value
    return _packet(6, bytes(changed))


# Lighting layout recovered from the MCHOSE web driver (main bundle `be`/`Ce`) and checked against
# the captured 56-byte main config. The K87S web layout has exactly one side band and no side2;
# bytes 32..55 are preserved verbatim. Values are config-relative offsets (header excluded).
LIGHT_LAYOUT = {
    "main": {
        "effect": 8, "brightness": 9, "speed": 10, "direction": 11,
        "color_disabled": 12, "color_index": 13, "color": (14, 15, 16),
    },
    "side": {
        "effect": 24, "brightness": 25, "speed": 26,
        "color_disabled": 27, "color_index": 28, "color": (29, 30, 31),
    },
}
MAIN_EFFECTS = tuple(f'light-{index}' for index in range(23))
# Exact ids from layout-k87s.js; names are the short labels used by the web UI.
SIDE_EFFECTS = {0: "flowing", 1: "neon", 2: "constant", 3: "breathing", 4: "off"}
SIDE_EFFECT_IDS = {
    0: "side-light-flowing-light-mode-0",
    1: "side-light-neon-1",
    2: "side-light-constant-on-2",
    3: "side-light-breathing-3",
    4: "side-light-off-4",
}
_SIDE_EFFECT_CODES = {name: code for code, name in SIDE_EFFECTS.items()}
_SIDE_EFFECT_CODES.update({effect_id: code for code, effect_id in SIDE_EFFECT_IDS.items()})
_BAND_KEYS = frozenset((
    "effect", "brightness", "speed", "direction", "color", "color_index", "color_disabled",
))

# Keyboard-behaviour / performance fields recovered from the web driver codec `xe` / `we` / `ke`.
# They live in the same 56-byte func-config as the lighting bytes, so every write keeps the
# existing address-0 + address-8 companion sequence. Values are raw on purpose: the web UI does
# not expose stable names or units for several of them yet.
PERFORMANCE_LAYOUT = {
    "mac_mode": {"offset": 1, "mask": 0x0F, "shift": 0, "max": 15},
    "report_rate": {"offset": 4, "mask": 0x0F, "shift": 0, "max": 15},
    "tick_rate": {"offset": 4, "mask": 0xF0, "shift": 4, "max": 15},
    "dead_zone": {"offset": 5, "mask": 0xFF, "shift": 0, "max": 255},
    "lock_win": {"offset": 6, "mask": 0x01, "shift": 0, "max": 1, "bool": True},
    "lock_alt_tap": {"offset": 6, "mask": 0x02, "shift": 1, "max": 1, "bool": True},
    "lock_alt_f4": {"offset": 6, "mask": 0x04, "shift": 2, "max": 1, "bool": True},
    "tachyon_mode": {"offset": 7, "mask": 0x01, "shift": 0, "max": 1, "bool": True},
    "bottom_rapid_trigger": {"offset": 7, "mask": 0x02, "shift": 1, "max": 1, "bool": True},
    "travel_check": {"offset": 7, "mask": 0x04, "shift": 2, "max": 1, "bool": True},
    "debug_mode": {"offset": 7, "mask": 0x08, "shift": 3, "max": 1, "bool": True},
    "debounce_level": {"offset": 7, "mask": 0xE0, "shift": 5, "max": 7},
    "rtsmart": {"offset": 20, "mask": 0xFF, "shift": 0, "max": 255},
    "roller_type": {"offset": 33, "mask": 0xFF, "shift": 0, "max": 255},
    "sleep_time": {"offset": 35, "mask": 0xFF, "shift": 0, "max": 255},
    "sleep_mode": {"offset": 36, "mask": 0xFF, "shift": 0, "max": 255},
    "rf_bt_ch": {"offset": 37, "mask": 0xFF, "shift": 0, "max": 255},
    "report_rate_2_4g": {"offset": 38, "mask": 0xFF, "shift": 0, "max": 255},
}
PERFORMANCE_READ_ONLY = {
    "rf_battery": {"offset": 32, "mask": 0x7F, "shift": 0},
    "is_charging": {"offset": 32, "mask": 0x80, "shift": 7, "bool": True},
    "work_mode": {"offset": 34, "mask": 0xFF, "shift": 0},
}

# K87S is a wired mechanical keyboard: the web device table says isWireless=false,
# switchOptions=[] and no magnetic/rapid-trigger featSupport. Fields that only make
# sense on the 2.4G/BT SKU or on a magnetic-switch model are therefore exposed as
# read-only/unsupported instead of being written blindly to the shared func config.
SETTING_GROUPS = {
    "mac_mode": {"applicable": True, "group": "general",
                 "reason": "wired Mac/Win layer; risky, requires allow_risky"},
    "report_rate": {"applicable": True, "group": "usb",
                    "reason": "USB polling rate"},
    "tick_rate": {"applicable": False, "group": "magnetic",
                  "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "dead_zone": {"applicable": False, "group": "magnetic",
                  "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "lock_win": {"applicable": True, "group": "general", "reason": "Windows-key lock"},
    "lock_alt_tap": {"applicable": True, "group": "general", "reason": "Alt-Tab lock"},
    "lock_alt_f4": {"applicable": True, "group": "general", "reason": "Alt-F4 lock"},
    "tachyon_mode": {"applicable": False, "group": "magnetic",
                     "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "bottom_rapid_trigger": {"applicable": False, "group": "magnetic",
                             "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "travel_check": {"applicable": False, "group": "magnetic",
                     "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "debug_mode": {"applicable": False, "group": "vendor",
                   "reason": "vendor debug field; not exposed by the web UI for K87S"},
    "debounce_level": {"applicable": True, "group": "general",
                       "reason": "mechanical debounce level"},
    "rtsmart": {"applicable": False, "group": "magnetic",
                "reason": "magnetic/rapid-trigger field; K87S has no switchOptions"},
    "roller_type": {"applicable": False, "group": "vendor",
                    "reason": "roller field; K87S has no roller"},
    "sleep_time": {"applicable": True, "group": "general",
                   "reason": "idle sleep timer; one live write verified"},
    "sleep_mode": {"applicable": True, "group": "general",
                   "reason": "idle sleep mode; not live-verified"},
    "rf_bt_ch": {"applicable": False, "group": "wireless",
                 "reason": "2.4G/BT channel; K87S USB is_wireless=false"},
    "report_rate_2_4g": {"applicable": False, "group": "wireless",
                         "reason": "2.4G-only polling rate; K87S USB is_wireless=false"},
}
READ_ONLY_GROUPS = {
    "rf_battery": {"applicable": False, "group": "wireless",
                   "reason": "wireless battery status; not meaningful in USB mode"},
    "is_charging": {"applicable": False, "group": "wireless",
                    "reason": "wireless charging status; not meaningful in USB mode"},
    "work_mode": {"applicable": False, "group": "wireless",
                  "reason": "wired/wireless transport indicator; read-only"},
}


def setting_info(name):
    """Return applicability metadata for one writable/read-only setting."""
    return (SETTING_GROUPS.get(name) or READ_ONLY_GROUPS.get(name) or
            {"applicable": False, "group": "unknown", "reason": "not in the K87S table"})



def _int_field(name, value, low, high):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f'{name} must be an integer from {low} to {high}')
    return value


def _color_bytes(value):
    if not isinstance(value, str):
        raise ValueError('color must be a #RRGGBB string')
    text = value[1:] if value.startswith('#') else value
    if len(text) != 6:
        raise ValueError('color must be a #RRGGBB string')
    try:
        return bytes.fromhex(text)
    except ValueError:
        raise ValueError('color must be a #RRGGBB string') from None


def _effect_value(band, value):
    if isinstance(value, str):
        if value.startswith('light-'):
            suffix = value[6:]
            if not suffix.isdigit():
                raise ValueError('Unknown effect id')
            code = int(suffix)
        elif band != 'main' and value in _SIDE_EFFECT_CODES:
            code = _SIDE_EFFECT_CODES[value]
        else:
            raise ValueError('Unknown effect id')
    else:
        code = value
    high = 22 if band == 'main' else 4
    return _int_field(f'{band}.effect', code, 0, high)


def _apply_band(changed, band, patch):
    if not isinstance(patch, dict) or not patch:
        raise ValueError(f'{band} must be a non-empty object')
    unknown = set(patch) - _BAND_KEYS
    if unknown:
        raise ValueError(f'Unknown {band} field(s): {", ".join(sorted(unknown))}')
    if 'color' in patch and 'color_index' in patch:
        raise ValueError('color and color_index are mutually exclusive')
    layout = LIGHT_LAYOUT[band]
    if 'effect' in patch:
        changed[layout['effect']] = _effect_value(band, patch['effect'])
    if 'brightness' in patch:
        changed[layout['brightness']] = _int_field(f'{band}.brightness', patch['brightness'], 0, 100)
    if 'speed' in patch:
        speed = _int_field(f'{band}.speed', patch['speed'], 0, 4)
        changed[layout['speed']] = 4 - speed
    if 'direction' in patch:
        if band != 'main':
            raise ValueError('direction is only valid for the main band')
        changed[layout['direction']] = _int_field('main.direction', patch['direction'], 0, 1)
    if 'color' in patch:
        rgb = _color_bytes(patch['color'])
        for offset, value in zip(layout['color'], rgb):
            changed[offset] = value
        changed[layout['color_disabled']] = 0
    if 'color_index' in patch:
        changed[layout['color_index']] = _int_field('color_index', patch['color_index'], 0, 255)
        changed[layout['color_disabled']] = 1
    if 'color_disabled' in patch:
        if not isinstance(patch['color_disabled'], bool):
            raise ValueError(f'{band}.color_disabled must be a boolean')
        if patch['color_disabled'] and 'color' in patch:
            raise ValueError(f'{band}.color and color_disabled=true are mutually exclusive')
        if not patch['color_disabled'] and 'color_index' in patch:
            raise ValueError(f'{band}.color_index implies color_disabled=true')
        changed[layout['color_disabled']] = int(patch['color_disabled'])


def parse_lighting(config):
    """Decode the lighting fields from a live config without touching the device."""
    _validate_config(config)
    def color(offsets):
        return '#%02x%02x%02x' % tuple(config[offset] for offset in offsets)
    def band(name):
        layout = LIGHT_LAYOUT[name]
        raw_effect = config[layout['effect']]
        if name == 'main':
            effect_name = None
            effect_id = f'light-{raw_effect}' if raw_effect < len(MAIN_EFFECTS) else None
        else:
            effect_name = SIDE_EFFECTS.get(raw_effect)
            effect_id = SIDE_EFFECT_IDS.get(raw_effect)
        raw_speed = config[layout['speed']]
        return {
            'effect': raw_effect,
            'effect_id': effect_id,
            'effect_name': effect_name,
            'brightness': config[layout['brightness']],
            'speed': 4 - raw_speed if raw_speed <= 4 else None,
            'direction': config[layout['direction']] if name == 'main' else None,
            'color': color(layout['color']),
            'color_disabled': bool(config[layout['color_disabled']]),
            'color_index': config[layout['color_index']],
        }
    return {
        'main': band('main'),
        'side': band('side'),
        'raw_config_hex': config.hex(),
    }


def apply_lighting(config, patch):
    """Return a new config with only the requested lighting fields changed."""
    _validate_config(config)
    if not isinstance(patch, dict) or not patch:
        raise ValueError('Lighting patch must be a non-empty object')
    unknown = set(patch) - {'main', 'side'}
    if unknown:
        raise ValueError(f'Unknown or unsupported lighting field(s): {", ".join(sorted(unknown))}')
    changed = bytearray(config)
    for band in ('main', 'side'):
        if band in patch:
            _apply_band(changed, band, patch[band])
    return bytes(changed)


def lighting_patch_packet(config, patch):
    return _packet(6, apply_lighting(config, patch))


def _extract(config, spec):
    return (config[spec['offset']] & spec['mask']) >> spec.get('shift', 0)


def parse_performance(config):
    """Decode the keyboard-behaviour fields from a live config without touching the device."""
    _validate_config(config)
    result = {}
    for name, spec in PERFORMANCE_LAYOUT.items():
        value = _extract(config, spec)
        result[name] = bool(value) if spec.get('bool') else value
    for name, spec in PERFORMANCE_READ_ONLY.items():
        value = _extract(config, spec)
        result[name] = bool(value) if spec.get('bool') else value
    return result


def apply_settings(config, patch):
    """Return a new config with only the requested performance fields changed.

    The web driver's setter (`we` / `ke`) preserves every other bit; this mirrors that.
    The only implicit rule kept is `setMacMode`: switching to profile-0 layer 2 clears
    `lock_win` unless the caller explicitly sets it, matching the vendor UI.
    """
    _validate_config(config)
    if not isinstance(patch, dict) or not patch:
        raise ValueError('Settings patch must be a non-empty object')
    read_only = set(patch) & set(PERFORMANCE_READ_ONLY)
    if read_only:
        raise ValueError(f'Read-only field(s): {", ".join(sorted(read_only))}')
    unknown = set(patch) - set(PERFORMANCE_LAYOUT) - set(PERFORMANCE_READ_ONLY)
    if unknown:
        raise ValueError(f'Unknown settings field(s): {", ".join(sorted(unknown))}')
    changed = bytearray(config)
    if 'mac_mode' in patch and 'lock_win' not in patch:
        # Web `setMacMode(profile, 4*profile+2)` also clears lockWin; for profile 0 that is 2.
        mac_mode = patch['mac_mode']
        if type(mac_mode) is int and mac_mode == 2:
            changed[PERFORMANCE_LAYOUT['lock_win']['offset']] &= ~PERFORMANCE_LAYOUT['lock_win']['mask']
    for name, value in patch.items():
        spec = PERFORMANCE_LAYOUT[name]
        if spec.get('bool') and isinstance(value, bool):
            value = int(value)
        if type(value) is not int or not 0 <= value <= spec['max']:
            raise ValueError(f'settings.{name} must be an integer from 0 to {spec["max"]}')
        offset = spec['offset']
        mask = spec['mask']
        shift = spec.get('shift', 0)
        changed[offset] = (changed[offset] & ~mask) | ((value << shift) & mask)
    return bytes(changed)


def settings_patch_packet(config, patch):
    return _packet(6, apply_settings(config, patch))


def parse_state(config):
    """Combined lighting + keyboard-behaviour view used by the service state endpoint."""
    return {
        'lighting': parse_lighting(config),
        'performance': parse_performance(config),
    }


def capabilities():
    """Static description of what this build can control (no device access)."""
    settings = []
    for name, spec in PERFORMANCE_LAYOUT.items():
        info = setting_info(name)
        settings.append({
            'name': name,
            'type': 'bool' if spec.get('bool') else 'int',
            'min': 0,
            'max': spec['max'],
            'applicable': info['applicable'],
            'group': info['group'],
            'reason': info['reason'],
        })
    read_only = []
    for name, spec in PERFORMANCE_READ_ONLY.items():
        info = setting_info(name)
        read_only.append({
            'name': name,
            'type': 'bool' if spec.get('bool') else 'int',
            'applicable': info['applicable'],
            'group': info['group'],
            'reason': info['reason'],
        })
    return {
        'lighting': {
            'main_effects': [{'code': code, 'id': f'light-{code}'} for code in range(23)],
            'side_effects': [{'code': code, 'id': SIDE_EFFECT_IDS[code], 'name': name}
                             for code, name in SIDE_EFFECTS.items()],
            'fields': ['effect', 'brightness', 'speed', 'direction', 'color', 'color_index'],
            'notes': [
                'main effect ids are light-0..light-22; display names are not in the web bundle',
                'side effect/speed pairs are limited to verified (0,0) and (4,1)',
            ],
        },
        'settings': settings,
        'read_only': read_only,
        'risky_settings': ['mac_mode'],
        'transport': {
            'usb': True,
            'wireless_2_4g': False,
            'bluetooth': False,
            'note': 'K87S web device table: isWireless=false, switchOptions=[] for this USB unit',
        },
        'verified': {
            'lighting': True,
            'settings': ['sleep_time'],
            'unverified_settings': [name for name in PERFORMANCE_LAYOUT if name != 'sleep_time'],
            'note': 'settings bytes are decoded from the web driver; sleep_time has one live '
                    'write/readback/restore round-trip, other settings writes are unverified',
        },
    }
