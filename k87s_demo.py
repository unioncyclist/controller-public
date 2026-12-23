"""Standalone Tkinter control panel for the K87S local control service.

This is a validation/demo GUI, not a second driver: every action goes through
the same local HTTP service (`k87s.py serve`) and therefore through the same
serialized read-modify-write / companion-packet path as the CLI and third-party
programs.

Run:
    python k87s_demo.py

The service is started on demand if it is not already running.
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import threading
import time
import tkinter as tk
from pathlib import Path
from tkinter import colorchooser, messagebox, scrolledtext, ttk

from k87s_client import ClientError, K87SClient

ROOT = Path(__file__).resolve().parent
HEX_RE = re.compile(r'^#[0-9a-fA-F]{6}$')

MAIN_EFFECT_CHOICES = [(code, f'light-{code}') for code in range(23)]
SIDE_EFFECT_CHOICES = [
    (0, 'flowing', '流动'),
    (1, 'neon', '霓虹'),
    (2, 'constant', '常亮'),
    (3, 'breathing', '呼吸'),
    (4, 'off', '关闭'),
]

# Used only when the service is not reachable yet; replaced by /v1/capabilities.
DEFAULT_SETTINGS = [
    {'name': 'mac_mode', 'type': 'int', 'min': 0, 'max': 15, 'applicable': True,
     'group': 'general', 'reason': 'wired Mac/Win layer; risky, requires allow_risky'},
    {'name': 'report_rate', 'type': 'int', 'min': 0, 'max': 15, 'applicable': True,
     'group': 'usb', 'reason': 'USB polling rate'},
    {'name': 'lock_win', 'type': 'bool', 'min': 0, 'max': 1, 'applicable': True,
     'group': 'general', 'reason': 'Windows-key lock'},
    {'name': 'lock_alt_tap', 'type': 'bool', 'min': 0, 'max': 1, 'applicable': True,
     'group': 'general', 'reason': 'Alt-Tab lock'},
    {'name': 'lock_alt_f4', 'type': 'bool', 'min': 0, 'max': 1, 'applicable': True,
     'group': 'general', 'reason': 'Alt-F4 lock'},
    {'name': 'debounce_level', 'type': 'int', 'min': 0, 'max': 7, 'applicable': True,
     'group': 'general', 'reason': 'mechanical debounce level'},
    {'name': 'sleep_time', 'type': 'int', 'min': 0, 'max': 255, 'applicable': True,
     'group': 'general', 'reason': 'idle sleep timer; one live write verified'},
    {'name': 'sleep_mode', 'type': 'int', 'min': 0, 'max': 255, 'applicable': True,
     'group': 'general', 'reason': 'idle sleep mode; not live-verified'},
]
DEFAULT_CAPABILITIES = {
    'lighting': {
        'main_effects': [{'code': code, 'id': f'light-{code}'} for code in range(23)],
        'side_effects': [{'code': code, 'name': name} for code, name, _ in SIDE_EFFECT_CHOICES],
        'fields': ['effect', 'brightness', 'speed', 'direction', 'color', 'color_disabled'],
    },
    'settings': DEFAULT_SETTINGS,
}

GROUP_TITLES = {
    'general': '通用',
    'usb': 'USB',
    'magnetic': '磁轴（K87S 不适用）',
    'wireless': '无线（K87S USB 不适用）',
    'vendor': '厂商内部（不适用）',
}


def _hex_or_raise(value):
    value = value.strip()
    if not HEX_RE.match(value):
        raise ValueError(f'颜色必须是 #rrggbb，当前是 {value!r}')
    return value.lower()


def _safe_int(value, name, low, high):
    try:
        number = int(str(value).strip())
    except (TypeError, ValueError):
        raise ValueError(f'{name} 必须是整数') from None
    if not low <= number <= high:
        raise ValueError(f'{name} 必须在 {low}..{high}')
    return number


class DemoApp:
    def __init__(self, root, autoload=True):
        self.root = root
        self.client = K87SClient(timeout=8.0)
        self.capabilities = DEFAULT_CAPABILITIES
        self.capabilities_loaded = False
        self.state = {}
        self._busy = False
        self._closing = False
        self.setting_vars = {}
        self.setting_specs = {}
        self.action_buttons = []

        root.title('K87S 控制服务 · 独立验证 Demo')
        root.geometry('1480x980')
        root.minsize(1100, 760)
        root.option_add('*Font', ('Microsoft YaHei UI', 10))
        style = ttk.Style()
        try:
            style.theme_use('vista')
        except tk.TclError:
            pass
        style.configure('Title.TLabel', font=('Microsoft YaHei UI', 15, 'bold'))
        style.configure('Status.TLabel', font=('Microsoft YaHei UI', 10, 'bold'))
        style.configure('Warn.TLabel', foreground='#a33')

        self._build()

        self.root.protocol('WM_DELETE_WINDOW', self._on_close)
        if autoload:
            self.root.after(150, self.refresh)

    # ------------------------------------------------------------------ layout
    def _build(self):
        header = ttk.Frame(self.root, padding=(12, 10, 12, 4))
        header.grid(row=0, column=0, sticky='ew')
        header.columnconfigure(1, weight=1)
        ttk.Label(header, text='K87S 控制服务', style='Title.TLabel').grid(row=0, column=0, sticky='w')
        self.connection_label = ttk.Label(header, text='未连接', style='Status.TLabel')
        self.connection_label.grid(row=0, column=1, sticky='w', padx=16)
        self.device_label = ttk.Label(header, text='')
        self.device_label.grid(row=0, column=2, sticky='e')

        controls = ttk.Frame(header)
        controls.grid(row=1, column=0, columnspan=3, sticky='ew', pady=(8, 0))
        self._button(controls, '刷新状态', self.refresh).pack(side='left')
        self._button(controls, '启动服务', self.start_service).pack(side='left', padx=(6, 0))
        self._button(controls, '停止服务', self.stop_service).pack(side='left', padx=(6, 0))
        ttk.Label(controls, text='所有操作都经由本地 127.0.0.1:47322 服务；GUI 不直接碰 HID。',
                  foreground='#666').pack(side='left', padx=14)

        panes = ttk.Panedwindow(self.root, orient='horizontal')
        panes.grid(row=1, column=0, sticky='nsew', padx=12, pady=6)
        self.root.grid_rowconfigure(1, weight=1)
        self.root.grid_columnconfigure(0, weight=1)

        left = ttk.Frame(panes)
        right = ttk.Frame(panes)
        panes.add(left, weight=3)
        panes.add(right, weight=2)
        self._build_lighting(left)
        self._build_settings(right)

        toolbar = ttk.Frame(self.root)
        toolbar.grid(row=2, column=0, sticky='ew', padx=12, pady=(0, 2))
        self._button(toolbar, '预览灯光（只读）', self.preview_lighting).pack(side='left')
        self._button(toolbar, '应用灯光', self.apply_lighting).pack(side='left', padx=(6, 0))
        ttk.Separator(toolbar, orient='vertical').pack(side='left', fill='y', padx=10)
        self._button(toolbar, '开灯预设', lambda: self.apply_preset('on')).pack(side='left')
        self._button(toolbar, '关灯预设', lambda: self.apply_preset('off')).pack(side='left', padx=(6, 0))
        ttk.Separator(toolbar, orient='vertical').pack(side='left', fill='y', padx=10)
        self._button(toolbar, '保存快照', self.save_snapshot).pack(side='left')
        self._button(toolbar, '恢复快照', self.restore_snapshot).pack(side='left', padx=(6, 0))
        ttk.Separator(toolbar, orient='vertical').pack(side='left', fill='y', padx=10)
        self._button(toolbar, '预览设置（只读）', self.preview_settings).pack(side='left')
        self._button(toolbar, '应用设置', self.apply_settings).pack(side='left', padx=(6, 0))

        log_frame = ttk.LabelFrame(self.root, text='操作日志（JSON 行用 pretty 显示；恢复会覆盖实时配置）', padding=6)
        log_frame.grid(row=3, column=0, sticky='nsew', padx=12, pady=(4, 10))
        self.log = scrolledtext.ScrolledText(log_frame, height=7, state='disabled',
                                             font=('Consolas', 9))
        self.log.pack(fill='both', expand=True)
        self.root.grid_rowconfigure(3, weight=0)

        self.status_var = tk.StringVar(value='就绪')
        ttk.Label(self.root, textvariable=self.status_var, anchor='w',
                  relief='sunken', padding=(8, 3)).grid(row=4, column=0, sticky='ew')

    def _button(self, parent, text, command, **kwargs):
        button = ttk.Button(parent, text=text, command=command, **kwargs)
        self.action_buttons.append(button)
        return button

    def _build_lighting(self, parent):
        parent.columnconfigure(0, weight=1)

        switch = ttk.LabelFrame(parent, text='灯光总开关（等价网页“灯光效果”）', padding=8)
        switch.grid(row=0, column=0, sticky='ew', pady=(0, 8))
        self.switch_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(switch, text='两区都亮（关闭只归零亮度）',
                        variable=self.switch_var).grid(row=0, column=0, sticky='w')
        self._button(switch, '应用总开关', self.apply_switch).grid(row=0, column=1, sticky='e', padx=(8, 0))
        switch.columnconfigure(0, weight=1)

        main = ttk.LabelFrame(parent, text='主背光', padding=8)
        main.grid(row=1, column=0, sticky='ew', pady=(0, 8))
        main.columnconfigure(1, weight=1)
        self.main_effect = tk.StringVar()
        self.main_brightness = tk.IntVar(value=100)
        self.main_speed = tk.IntVar(value=0)
        self.main_direction = tk.StringVar(value='0')
        self.main_color = tk.StringVar(value='#ffffff')
        self.main_color_disabled = tk.BooleanVar(value=False)

        self._row_combo(main, 0, '灯效', self.main_effect,
                        [f'{code}  ·  {name}' for code, name in MAIN_EFFECT_CHOICES])
        self._row_slider(main, 1, '亮度', self.main_brightness, 0, 100)
        self._row_slider(main, 2, '速度', self.main_speed, 0, 4)
        self._row_combo(main, 3, '方向代码', self.main_direction, ['0', '1'])
        self._row_color(main, 4, '颜色', self.main_color, 'main')
        ttk.Checkbutton(main, text='忽略自定义颜色（使用灯效自带颜色）',
                        variable=self.main_color_disabled).grid(row=5, column=0, columnspan=3, sticky='w')

        side = ttk.LabelFrame(parent, text='指示灯 / 侧灯', padding=8)
        side.grid(row=2, column=0, sticky='ew', pady=(0, 8))
        side.columnconfigure(1, weight=1)
        self.side_effect = tk.StringVar()
        self.side_brightness = tk.IntVar(value=100)
        self.side_speed = tk.IntVar(value=4)
        self.side_color = tk.StringVar(value='#ff0000')
        self.side_color_disabled = tk.BooleanVar(value=True)
        self.allow_unverified_side = tk.BooleanVar(value=False)

        self._row_combo(side, 0, '灯效', self.side_effect,
                        [f'{code}  ·  {name}  ·  {label}' for code, name, label in SIDE_EFFECT_CHOICES])
        self._row_slider(side, 1, '亮度', self.side_brightness, 0, 100)
        self._row_slider(side, 2, '速度', self.side_speed, 0, 4)
        self._row_color(side, 3, '颜色', self.side_color, 'side')
        ttk.Checkbutton(side, text='忽略自定义颜色（使用灯效自带颜色）',
                        variable=self.side_color_disabled).grid(row=4, column=0, columnspan=3, sticky='w')
        ttk.Checkbutton(side, text='允许未验证组合（可能锁 Fn/Win，盯键盘）',
                        variable=self.allow_unverified_side).grid(row=5, column=0, columnspan=3,
                                                                  sticky='w', pady=(3, 0))
        ttk.Label(side, text='已知安全：flowing + 速度 4 → (0,0)；off + 速度 3 → (4,1)。',
                  style='Warn.TLabel').grid(row=6, column=0, columnspan=3, sticky='w')

    def _row_combo(self, parent, row, text, var, values):
        ttk.Label(parent, text=text).grid(row=row, column=0, sticky='w', pady=2)
        combo = ttk.Combobox(parent, textvariable=var, values=values,
                             state='readonly', width=28)
        combo.grid(row=row, column=1, columnspan=2, sticky='ew', pady=2)
        return combo

    def _row_slider(self, parent, row, text, var, low, high):
        ttk.Label(parent, text=text).grid(row=row, column=0, sticky='w', pady=2)
        box = ttk.Frame(parent)
        box.grid(row=row, column=1, columnspan=2, sticky='ew', pady=2)
        scale = ttk.Scale(box, from_=low, to=high, variable=var, length=220)
        scale.pack(side='left', fill='x', expand=True)
        spin = ttk.Spinbox(box, from_=low, to=high, textvariable=var, width=5)
        spin.pack(side='left', padx=(8, 0))
        return scale, spin

    def _row_color(self, parent, row, text, var, band):
        ttk.Label(parent, text=text).grid(row=row, column=0, sticky='w', pady=2)
        box = ttk.Frame(parent)
        box.grid(row=row, column=1, columnspan=2, sticky='ew', pady=2)
        swatch = tk.Label(box, width=4, relief='sunken', bg=var.get())
        swatch.pack(side='left')
        entry = ttk.Entry(box, textvariable=var, width=12)
        entry.pack(side='left', padx=6)
        self._button(box, '选色…', lambda: self.pick_color(var, band)).pack(side='left')

        def update(*_args):
            try:
                swatch.configure(bg=_hex_or_raise(var.get()))
            except ValueError:
                swatch.configure(bg='#dddddd')

        var.trace_add('write', update)
        setattr(self, f'{band}_swatch', swatch)

    def _build_settings(self, parent):
        parent.columnconfigure(0, weight=1)
        parent.rowconfigure(1, weight=1)
        ttk.Label(parent, text='键盘行为 / 性能设置（网页设置页的字段）',
                  style='Title.TLabel').grid(row=0, column=0, sticky='w', pady=(0, 6))

        canvas = tk.Canvas(parent, highlightthickness=0)
        scrollbar = ttk.Scrollbar(parent, orient='vertical', command=canvas.yview)
        self.settings_inner = ttk.Frame(canvas)
        window = canvas.create_window((0, 0), window=self.settings_inner, anchor='nw')
        canvas.configure(yscrollcommand=scrollbar.set)
        canvas.grid(row=1, column=0, sticky='nsew')
        scrollbar.grid(row=1, column=1, sticky='ns')
        self.settings_inner.bind(
            '<Configure>', lambda _e: canvas.configure(scrollregion=canvas.bbox('all')))
        canvas.bind('<Configure>', lambda e: canvas.itemconfigure(window, width=e.width))
        canvas.bind('<MouseWheel>', lambda e: canvas.yview_scroll(int(-e.delta / 120), 'units'))

        bar = ttk.Frame(parent)
        bar.grid(row=2, column=0, columnspan=2, sticky='ew', pady=(6, 0))
        self.show_all_settings = tk.BooleanVar(value=False)
        ttk.Checkbutton(bar, text='显示不适用于 K87S 的字段', variable=self.show_all_settings,
                        command=self.rebuild_settings).pack(side='left')
        self.allow_risky = tk.BooleanVar(value=False)
        ttk.Checkbutton(bar, text='允许高风险设置（mac_mode）', variable=self.allow_risky).pack(side='left', padx=12)
        self.force_settings = tk.BooleanVar(value=False)
        ttk.Checkbutton(bar, text='强制写入相同值', variable=self.force_settings).pack(side='left')
        ttk.Label(bar, text='mac_mode 默认拒绝；无线字段 USB 下不适用。',
                  style='Warn.TLabel').pack(side='left', padx=8)

        self.rebuild_settings()

    # --------------------------------------------------------------- utilities
    def _log(self, message):
        stamp = time.strftime('%H:%M:%S')
        self.log.configure(state='normal')
        self.log.insert('end', f'[{stamp}] {message}\n')
        self.log.see('end')
        self.log.configure(state='disabled')

    def _set_busy(self, busy, text=None):
        self._busy = busy
        for button in self.action_buttons:
            try:
                button.configure(state='disabled' if busy else 'normal')
            except tk.TclError:
                pass
        if text:
            self.status_var.set(text)

    def _run(self, label, work, on_ok):
        if self._busy:
            self._log('上一个操作还没结束，忽略本次点击')
            return
        self._set_busy(True, label)

        def runner():
            try:
                result = work()
            except Exception as exc:  # noqa: BLE001 - shown in the GUI, never swallowed
                self.root.after(0, lambda e=exc: self._run_failed(label, e))
            else:
                self.root.after(0, lambda r=result: self._run_ok(label, r, on_ok))

        threading.Thread(target=runner, daemon=True).start()

    def _run_ok(self, label, result, on_ok):
        self._set_busy(False, label + ' 完成')
        if isinstance(result, tuple):
            self._log(f'{label}: 已刷新')
        else:
            self._log(f'{label}: {self._describe(result)}')
        try:
            on_ok(result)
        except Exception as exc:  # noqa: BLE001
            self._log(f'刷新界面失败：{exc}')

    def _run_failed(self, label, exc):
        self._set_busy(False, label + ' 失败')
        if isinstance(exc, ClientError):
            self._log(f'{label} 失败：{exc.code}: {exc.message}')
            if exc.details:
                self._log(f'详情：{exc.details}')
            if exc.code in ('service_unavailable', 'timeout'):
                self.connection_label.configure(text='服务不可用', foreground='#b00020')
        else:
            self._log(f'{label} 失败：{exc}')

    @staticmethod
    def _describe(result):
        if not isinstance(result, dict):
            return str(result)
        parts = []
        if 'changed' in result:
            parts.append(f"changed={result['changed']}")
        if 'dry_run' in result:
            parts.append(f"dry_run={result['dry_run']}")
        if 'writes_total' in result:
            parts.append(f"writes_total={result['writes_total']}")
        if 'after' in result and isinstance(result['after'], dict):
            main = result['after'].get('main') or {}
            side = result['after'].get('side') or {}
            if main:
                parts.append(f"main={main.get('effect_id')}@{main.get('brightness')}")
            if side:
                parts.append(f"side={side.get('effect_name')}@{side.get('brightness')}")
        return ', '.join(parts) or 'ok'

    # ------------------------------------------------------------------- load
    def refresh(self):
        def work():
            status = self.client.status()
            try:
                state = self.client.state()
            except ClientError:
                state = None
            capabilities = None if self.capabilities_loaded else self.client.capabilities()
            return status, state, capabilities

        def done(result):
            status, state, capabilities = result
            if capabilities:
                self.capabilities = capabilities
                self.capabilities_loaded = True
                self.rebuild_settings()
            self.state = state or {}
            self._apply_header(status, state)
            if state:
                self._populate_lighting(state.get('lighting') or {})
                self._populate_settings(state.get('performance') or {})

        self._run('刷新状态', work, done)

    def _apply_header(self, status, state):
        connected = bool(status.get('connected'))
        if connected:
            device = status.get('device') or {}
            self.connection_label.configure(text='服务在线 · 设备已连接', foreground='#0a7a2f')
            self.device_label.configure(
                text=f"{device.get('product') or 'K87S'}  "
                     f"{device.get('vid', 0):04x}:{device.get('pid', 0):04x}")
        else:
            self.connection_label.configure(text='服务在线 · 设备未连接', foreground='#b00020')
            self.device_label.configure(text='')
        vendors = status.get('vendor_processes') or []
        if vendors:
            self._log(f"检测到厂商软件进程：{', '.join(vendors)}；建议关闭后再做写入验证")

    def _populate_lighting(self, lighting):
        main = lighting.get('main') or {}
        side = lighting.get('side') or {}
        switch = lighting.get('lighting_switch')
        if main:
            self.main_effect.set(f"{main.get('effect', 0)}  ·  {main.get('effect_id') or 'light-0'}")
            self.main_brightness.set(int(main.get('brightness') or 0))
            self.main_speed.set(int(main.get('speed') or 0))
            self.main_direction.set(str(main.get('direction') or 0))
            self.main_color.set(main.get('color') or '#ffffff')
            self.main_color_disabled.set(bool(main.get('color_disabled')))
        if side:
            code = int(side.get('effect') or 0)
            name = side.get('effect_name') or 'flowing'
            label = dict((c, l) for c, _n, l in SIDE_EFFECT_CHOICES).get(code, '')
            self.side_effect.set(f'{code}  ·  {name}  ·  {label}')
            self.side_brightness.set(int(side.get('brightness') or 0))
            self.side_speed.set(int(side.get('speed') or 0))
            self.side_color.set(side.get('color') or '#ff0000')
            self.side_color_disabled.set(bool(side.get('color_disabled')))
        if switch is None:
            switch = {'main': bool(main.get('brightness')), 'side': bool(side.get('brightness'))}
        self.switch_var.set(bool(switch.get('main') or switch.get('side')))

    def _populate_settings(self, performance):
        for name, var in self.setting_vars.items():
            if name not in performance:
                continue
            value = performance[name]
            try:
                var.set(bool(value) if isinstance(var, tk.BooleanVar) else int(value))
            except (tk.TclError, ValueError):
                pass

    def rebuild_settings(self):
        for child in self.settings_inner.winfo_children():
            child.destroy()
        self.setting_vars.clear()
        self.setting_specs.clear()

        specs = self.capabilities.get('settings') or DEFAULT_SETTINGS
        if not self.show_all_settings.get():
            specs = [spec for spec in specs if spec.get('applicable')]
        groups = {}
        for spec in specs:
            group = spec.get('group') or 'general'
            groups.setdefault(group, []).append(spec)

        row = 0
        for group, group_specs in groups.items():
            frame = ttk.LabelFrame(self.settings_inner, text=GROUP_TITLES.get(group, group),
                                   padding=6)
            frame.grid(row=row, column=0, sticky='ew', pady=3)
            frame.columnconfigure(1, weight=1)
            self.settings_inner.columnconfigure(0, weight=1)
            for index, spec in enumerate(group_specs):
                name = spec['name']
                label = ttk.Label(frame, text=name)
                label.grid(row=index, column=0, sticky='w', pady=1)
                if spec.get('type') == 'bool':
                    var = tk.BooleanVar(value=False)
                    widget = ttk.Checkbutton(frame, variable=var)
                else:
                    var = tk.StringVar(value='0')
                    widget = ttk.Spinbox(frame, from_=spec.get('min', 0), to=spec.get('max', 255),
                                         textvariable=var, width=8)
                widget.grid(row=index, column=1, sticky='w', pady=1)
                note = spec.get('reason') or ''
                if not spec.get('applicable', True):
                    widget.configure(state='disabled')
                    note = '不适用：' + note
                ttk.Label(frame, text=note, foreground='#777', wraplength=300,
                          justify='left').grid(row=index, column=2, sticky='w', padx=10)
                if name == 'mac_mode':
                    ttk.Label(frame, text='高风险', style='Warn.TLabel').grid(
                        row=index, column=3, sticky='w')
                self.setting_vars[name] = var
                self.setting_specs[name] = spec
            row += 1
        if not specs:
            ttk.Label(self.settings_inner, text='（没有可显示的设置字段）').grid(row=0, column=0)

    # ------------------------------------------------------------------ actions
    def pick_color(self, var, band):
        current = var.get()
        try:
            initial = _hex_or_raise(current)
        except ValueError:
            initial = '#ffffff'
        _rgb, chosen = colorchooser.askcolor(color=initial, parent=self.root, title=f'选择{band}颜色')
        if chosen:
            var.set(chosen.lower())

    def _main_effect_code(self):
        return int(self.main_effect.get().split('·')[0].strip())

    def _side_effect_code(self):
        return int(self.side_effect.get().split('·')[0].strip())

    def _collect_lighting(self):
        main = {
            'effect': self._main_effect_code(),
            'brightness': _safe_int(self.main_brightness.get(), '主灯亮度', 0, 100),
            'speed': _safe_int(self.main_speed.get(), '主灯速度', 0, 4),
            'direction': _safe_int(self.main_direction.get(), '主灯方向', 0, 1),
            'color': _hex_or_raise(self.main_color.get()),
            'color_disabled': bool(self.main_color_disabled.get()),
        }
        side = {
            'effect': self._side_effect_code(),
            'brightness': _safe_int(self.side_brightness.get(), '侧灯亮度', 0, 100),
            'speed': _safe_int(self.side_speed.get(), '侧灯速度', 0, 4),
            'color': _hex_or_raise(self.side_color.get()),
            'color_disabled': bool(self.side_color_disabled.get()),
        }
        for band in (main, side):
            # color and color_disabled=true are mutually exclusive in the protocol layer.
            if band['color_disabled']:
                band.pop('color', None)
        return {'main': main, 'side': side}

    def _side_pair(self, patch):
        # The firmware stores speed as 4-speed and the guard reads (effect & 7, stored_speed & 7).
        return patch['side']['effect'] & 7, (4 - patch['side']['speed']) & 7

    def preview_lighting(self):
        try:
            patch = self._collect_lighting()
        except ValueError as exc:
            messagebox.showerror('参数错误', str(exc), parent=self.root)
            return
        self._run('预览灯光', lambda: self.client.lighting(patch, dry_run=True), self._after_write)

    def apply_lighting(self):
        try:
            patch = self._collect_lighting()
        except ValueError as exc:
            messagebox.showerror('参数错误', str(exc), parent=self.root)
            return
        pair = self._side_pair(patch)
        unsafe = pair not in {(0, 0), (4, 1)}
        if unsafe and not self.allow_unverified_side.get():
            messagebox.showwarning(
                '未验证的侧灯组合',
                f'侧灯 (effect, stored speed) = {pair} 不在已验证的 (0,0)/(4,1) 内。\n\n'
                '该组合可能通过地址 8 伴随报文锁住 Fn / Windows 键。\n'
                '确实要试，请勾选“允许未验证组合”，并盯着键盘。',
                parent=self.root)
            return
        if unsafe and not messagebox.askyesno(
                '确认危险组合',
                f'即将写入未验证侧灯组合 {pair}，可能卡 Fn / 锁 Windows 键。\n继续？',
                parent=self.root):
            return
        self._run('应用灯光',
                  lambda: self.client.lighting(patch, allow_unverified_side=unsafe),
                  self._after_write)

    def apply_switch(self):
        value = bool(self.switch_var.get())
        if not messagebox.askyesno(
                '确认总开关',
                f'{"打开" if value else "关闭"}主背光与指示灯？\n'
                '只改两区亮度，灯效和颜色保留。',
                parent=self.root):
            return
        self._run('应用总开关', lambda: self.client.lighting({'lighting': value}), self._after_write)

    def apply_preset(self, name):
        label = '开灯预设（指示灯 common，两区 100）' if name == 'on' else '关灯预设（两区 0，指示灯 off）'
        if not messagebox.askyesno('确认预设', f'执行{label}？', parent=self.root):
            return
        self._run(f'预设 {name}', lambda: self.client.preset(name), self._after_write)

    def save_snapshot(self):
        self._run('保存快照', self.client.snapshot,
                  lambda result: (self._log(f"快照配置：{result.get('config_hex')}"), self.refresh()))

    def restore_snapshot(self):
        if not messagebox.askyesno(
                '确认恢复',
                '恢复会话开始时保存的完整配置？\n这会覆盖当前所有灯光/设置字段。',
                parent=self.root):
            return
        self._run('恢复快照', self.client.restore, self._after_write)

    def _after_write(self, result):
        self._log('写后读回：' + self._describe(result))
        self.refresh()

    def _settings_payload(self):
        current = self.state.get('performance') or {}
        patch = {}
        for name, var in self.setting_vars.items():
            spec = self.setting_specs.get(name) or {}
            if not spec.get('applicable', True):
                continue
            if spec.get('type') == 'bool':
                value = bool(var.get())
            else:
                try:
                    value = _safe_int(var.get(), name, spec.get('min', 0), spec.get('max', 255))
                except ValueError as exc:
                    raise ValueError(str(exc)) from None
            if self.force_settings.get() or value != current.get(name):
                patch[name] = value
        return patch

    def preview_settings(self):
        try:
            patch = self._settings_payload()
        except ValueError as exc:
            messagebox.showerror('参数错误', str(exc), parent=self.root)
            return
        if not patch:
            self._log('设置没有改动；没有发送预览请求')
            return
        self._run('预览设置',
                  lambda: self.client.settings(patch, dry_run=True,
                                               allow_risky=self.allow_risky.get()),
                  self._after_settings)

    def apply_settings(self):
        try:
            patch = self._settings_payload()
        except ValueError as exc:
            messagebox.showerror('参数错误', str(exc), parent=self.root)
            return
        if not patch:
            self._log('设置没有改动；没有发送写入')
            return
        if 'mac_mode' in patch and not self.allow_risky.get():
            messagebox.showwarning('高风险字段', 'mac_mode 可能切到 Mac 层/锁键；请勾选“允许高风险设置”。',
                                   parent=self.root)
            return
        self._run('应用设置',
                  lambda: self.client.settings(patch, allow_risky=self.allow_risky.get()),
                  self._after_settings)

    def _after_settings(self, result):
        self._log('设置写后读回：' + self._describe(result))
        self.refresh()

    # ------------------------------------------------------------------ service
    def start_service(self):
        if self._busy:
            return
        python = Path(sys.executable)
        pythonw = python.with_name('pythonw.exe')
        executable = pythonw if pythonw.exists() else python
        cmd = [str(executable), str(ROOT / 'k87s.py'), 'serve', '--quiet', '--log-dir', 'logs']
        creationflags = 0
        if os.name == 'nt':
            creationflags = subprocess.CREATE_NO_WINDOW | subprocess.DETACHED_PROCESS
        try:
            subprocess.Popen(cmd, cwd=str(ROOT), stdout=subprocess.DEVNULL,
                             stderr=subprocess.DEVNULL, creationflags=creationflags)
            self._log('已请求启动服务，等待 127.0.0.1:47322 …')
        except OSError as exc:
            messagebox.showerror('启动失败', str(exc), parent=self.root)
            return
        self._set_busy(True, '启动服务中…')

        def poll():
            for _ in range(20):
                time.sleep(0.5)
                try:
                    probe = K87SClient(timeout=2.0)
                    probe.health()
                except Exception:  # noqa: BLE001 - polling
                    continue
                self.root.after(0, self._service_started)
                return
            self.root.after(0, lambda: self._run_failed('启动服务', RuntimeError('20 秒内未就绪，请查看 logs/')))

        threading.Thread(target=poll, daemon=True).start()

    def _service_started(self):
        self._set_busy(False, '服务已启动')
        self.client = K87SClient(timeout=8.0)
        self._log('服务就绪')
        self.refresh()

    def stop_service(self):
        if not messagebox.askyesno('停止服务', '停止本地控制服务？GUI 随后将无法控制键盘。',
                                   parent=self.root):
            return
        def work():
            try:
                self.client.stop()
            except ClientError as exc:
                if exc.code != 'service_unavailable':
                    raise
            time.sleep(0.8)
            return {'stopped': True}
        self._run('停止服务', work, lambda result: (
            self.connection_label.configure(text='服务已停止', foreground='#b00020'),
            self._log('服务已停止')))

    def _on_close(self):
        self._closing = True
        self.root.destroy()


def self_test():
    root = tk.Tk()
    app = DemoApp(root, autoload=False)
    root.update_idletasks()
    print(f'GUI OK: main_effects={len(app.capabilities["lighting"]["main_effects"])}, '
          f'settings={len(app.setting_vars)}')
    root.destroy()


def main(argv=None):
    parser = argparse.ArgumentParser(description='K87S standalone validation GUI')
    parser.add_argument('--self-test', action='store_true', help='build the UI, print counts, exit')
    args = parser.parse_args(argv)
    if args.self_test:
        self_test()
        return 0
    root = tk.Tk()
    DemoApp(root)
    root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
