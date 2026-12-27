import { getLang } from "./i18n.js";

// Firmware + K87S Panel state machine:
//   Row 1: CPU Temp (C)   | CPU Power (W) or Load (%)
//   Row 2: GPU Temp (C)   | GPU Power (W) or Load (%)
//   Row 3: RAM Usage (%)  | VRAM Usage (%)
// Overlay slots:
//   RAM row (left row 3):  Device 4-char short name / "MIC " / sticky "MUTE"
//   VRAM row (right row 3): Brightness % / "AUTO" / Volume % / sticky "MUTE"
// Status DP dots (right column, rightmost digit):
//   Row 1: manualOff (B6)
//   Row 2: !autoSleep (B5 off)
//   Row 3: screenOff (blanked)

export const AUDIO_DEVICES = [
  { id: "head", short: "HEAD", zh: "蓝牙头戴耳机", en: "Bluetooth Headphones" },
  { id: "spkr", short: "SPKR", zh: "桌面扬声器", en: "Desktop Speakers" },
  { id: "hdmi", short: "HDMI", zh: "显示器音频 (HDMI)", en: "Monitor Audio (HDMI)" },
  { id: "usbc", short: "USBC", zh: "USB-C 外置声卡", en: "USB-C Audio Interface" },
];

const AWAY_TIMEOUT_MS = 10000;
const OVERLAY_MS = 2600;
const PREVIEW_MS = 2200;
// Matches real firmware Program/Core/Src/control_ui.c:
//   ADC_DEMO_PERIOD_MS = 500 ms, UI_LDR_POLL_MS = 100 ms,
//   UI_LDR_EMA_SHIFT = 2 (>> 2 = 0.25), UI_LDR_SETTLE_MS = 3000 ms
const LDR_ADC_SAMPLE_MS = 500;
const LDR_POLL_MS = 100;
const LDR_SETTLE_MS = 3000;

function mapAdcToLevel(adc) {
  const clamped = Math.max(500, Math.min(2000, adc));
  const tVal = (2000 - clamped) / 1500;
  return Math.max(1, Math.min(10, Math.round(1 + tVal * 9)));
}

function pad3Unit(val, unit) {
  const n = Math.max(0, Math.min(999, Math.round(val)));
  return String(n).padStart(3, " ") + unit;
}

function formatNowTime() {
  const d = new Date();
  const p = (n) => String(n).padStart(2, "0");
  return `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`;
}

export class ControllerState {
  constructor() {
    this.listeners = new Set();

    // Live PC telemetry
    this.telemetry = {
      cpuTemp: 56,
      cpuPower: 77,
      cpuLoad: 34,
      gpuTemp: 52,
      gpuPower: 100,
      gpuLoad: 48,
      ram: 57,
      vram: 38,
    };

    // Display mode: 1 = Power (W), 0 = Load (%)
    this.dataMode = 1;
    this.preview = false;
    this.previewTarget = 1;
    this.previewUntil = 0;

    // Brightness (1..10) & ambient LDR ADC (500 bright .. 2000 dark)
    // Authentic firmware pipeline: 500 ms ADC -> 100 ms EMA (>>2) -> 3 s settle debounce
    this.autoBrightness = true;
    this.ambientAdc = 1000;
    this.ambientSampled = 1000;
    this.ambientEma = 1000;
    this.brightness = mapAdcToLevel(1000); // 7/10
    this.autoTarget = this.brightness;
    this.autoTargetSince = 0;
    this._lastAdcTick = 0;
    this._lastLdrPollTick = 0;

    // Audio state
    this.volume = 56;
    this.spkMuted = false;
    this.micMuted = false;
    this.deviceIdx = 0;

    // Presence / Sleep state
    this.present = true;
    this.autoSleep = true;
    this.manualOff = false;
    this.autoOffActive = false;
    this.absentSince = null;
    this.hidWakeUntil = 0;

    // PC Audio Flyout auto-open state
    this.flyoutOpen = false;
    this.flyoutUntil = 0;

    // Transient 2 s overlays on row 3
    this.overlay = {
      ram: { text: "", until: 0 },
      vram: { text: "", until: 0 },
    };

    // Transient link pulse indicator inside 3D scene
    this.pulseText = "";
    this.pulseUntil = 0;

    // Recent linkage events for the 2D K87S Panel log window
    const initTime = formatNowTime();
    this.events = [
      { time: initTime, tag: "panel", zh: "串口已连接 (COM8) · 同步就绪", en: "Serial connected (COM8) · ready" },
      { time: initTime, tag: "radar", zh: "有人在座 · 保持显示器与键盘亮起", en: "At desk · keeping display & K87S awake" },
      { time: initTime, tag: "light", zh: "自动调光开启 · 当前亮度 7/10", en: "Auto-dimming active · level 7/10" },
    ];

    this.onPhysical = null;
    this._t = 0;
  }

  subscribe(fn) {
    this.listeners.add(fn);
    return () => this.listeners.delete(fn);
  }

  emit() {
    this.listeners.forEach((fn) => fn(this));
  }

  get screenOff() {
    return this.manualOff || this.autoOffActive;
  }

  get currentDevice() {
    return AUDIO_DEVICES[this.deviceIdx];
  }

  get dpMask() {
    return [this.manualOff, !this.autoSleep, this.screenOff];
  }

  _log(tag, zh, en) {
    this.events.unshift({ time: formatNowTime(), tag, zh, en });
    if (this.events.length > 6) this.events.length = 6;
  }

  _pulse(zh, en = zh) {
    this.pulseText = getLang() === "zh" ? zh : en;
    this.pulseUntil = performance.now() + 2200;
  }

  _showOverlay(slot, text, duration = OVERLAY_MS) {
    this.overlay[slot] = {
      text: text.padEnd(4, " ").slice(0, 4),
      until: performance.now() + duration,
    };
  }

  _openFlyout(ms = 3800) {
    if (this.screenOff) return;
    this.flyoutOpen = true;
    this.flyoutUntil = performance.now() + ms;
  }

  tick(now, dtSec) {
    let changed = false;

    this._t += dtSec;
    if (this._t >= 1.2) {
      this._t = 0;
      const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
      const jitter = (s) => Math.round((Math.random() - 0.5) * s);
      this.telemetry.cpuTemp = clamp(this.telemetry.cpuTemp + jitter(3), 48, 72);
      this.telemetry.cpuPower = clamp(this.telemetry.cpuPower + jitter(8), 58, 108);
      this.telemetry.cpuLoad = clamp(this.telemetry.cpuLoad + jitter(10), 18, 78);
      this.telemetry.gpuTemp = clamp(this.telemetry.gpuTemp + jitter(3), 44, 68);
      this.telemetry.gpuPower = clamp(this.telemetry.gpuPower + jitter(14), 72, 240);
      this.telemetry.gpuLoad = clamp(this.telemetry.gpuLoad + jitter(12), 20, 92);
      this.telemetry.ram = clamp(this.telemetry.ram + jitter(2), 50, 68);
      this.telemetry.vram = clamp(this.telemetry.vram + jitter(2), 34, 48);
      changed = true;
    }

    if (this.preview && now >= this.previewUntil) {
      this.preview = false;
      this.dataMode = this.previewTarget;
      changed = true;
    }

    if (this.overlay.ram.until && now >= this.overlay.ram.until) {
      this.overlay.ram.until = 0;
      this.overlay.ram.text = "";
      changed = true;
    }
    if (this.overlay.vram.until && now >= this.overlay.vram.until) {
      this.overlay.vram.until = 0;
      this.overlay.vram.text = "";
      changed = true;
    }

    if (this.flyoutOpen && this.flyoutUntil > 0 && now >= this.flyoutUntil) {
      this.flyoutOpen = false;
      changed = true;
    }

    if (this.hidWakeUntil > 0 && now >= this.hidWakeUntil) {
      this.hidWakeUntil = 0;
      changed = true;
    }

    if (this.pulseUntil > 0 && now >= this.pulseUntil) {
      this.pulseUntil = 0;
      this.pulseText = "";
      changed = true;
    }

    // Real firmware LDR auto-brightness: 500 ms ADC -> 100 ms EMA (>>2) -> 3 s settle debounce
    if (this._lastAdcTick === 0) {
      this._lastAdcTick = now;
      this._lastLdrPollTick = now;
      this.autoTargetSince = now;
    }
    if (now - this._lastAdcTick >= LDR_ADC_SAMPLE_MS) {
      this._lastAdcTick = now;
      this.ambientSampled = this.ambientAdc;
    }
    if (this.autoBrightness && now - this._lastLdrPollTick >= LDR_POLL_MS) {
      this._lastLdrPollTick = now;
      this.ambientEma += (this.ambientSampled - this.ambientEma) * 0.25;
      const target = mapAdcToLevel(this.ambientEma);

      if (target !== this.autoTarget) {
        this.autoTarget = target;
        this.autoTargetSince = now;
        changed = true;
      } else if (target !== this.brightness) {
        if (now - this.autoTargetSince >= LDR_SETTLE_MS) {
          this.brightness = target;
          this._pulse(`环境光自动调光 → 亮度 ${target}/10`, `Auto brightness → ${target}/10`);
          this._log("light", `光敏自动调光 → 亮度 ${target}/10`, `LDR auto-dim → level ${target}/10`);
        }
        changed = true;
      } else if (mapAdcToLevel(this.ambientAdc) !== this.brightness) {
        changed = true;
      }
    }

    if (!this.present && this.autoSleep && !this.manualOff && !this.autoOffActive && this.absentSince !== null) {
      const elapsed = now - this.absentSince;
      if (elapsed >= AWAY_TIMEOUT_MS) {
        this.autoOffActive = true;
        this.flyoutOpen = false;
        this._pulse("无人超时 · 显示器与键盘已熄灭", "Away timeout · Display & K87S off");
        this._log("sleep", "无人离开超时 · 熄灭显示器并关闭键盘灯", "Away timeout · display & K87S off");
        changed = true;
      } else {
        changed = true;
      }
    }

    if (changed) this.emit();
  }

  getAutoBrightPending(now = performance.now()) {
    if (!this.autoBrightness) return null;
    const rawTarget = mapAdcToLevel(this.ambientAdc);
    if (this.autoTarget !== this.brightness) {
      const remMs = Math.max(0, LDR_SETTLE_MS - (now - this.autoTargetSince));
      return { target: this.autoTarget, remSec: Math.max(1, Math.ceil(remMs / 1000)) };
    }
    if (rawTarget !== this.brightness) {
      return { target: rawTarget, remSec: Math.ceil(LDR_SETTLE_MS / 1000) };
    }
    return null;
  }

  getAwayRemainingSec(now = performance.now()) {
    if (this.present || !this.autoSleep || this.manualOff || this.autoOffActive || this.absentSince === null) {
      return 0;
    }
    return Math.max(0, Math.ceil((AWAY_TIMEOUT_MS - (now - this.absentSince)) / 1000));
  }

  getDisplayRows(now = performance.now()) {
    if (this.screenOff) {
      return [
        ["    ", "    "],
        ["    ", "    "],
        ["    ", "    "],
      ];
    }

    if (this.preview) {
      const rightLabel = this.previewTarget === 0 ? "ULT%" : "POW ";
      return [
        ["CPU ", rightLabel],
        ["GPU ", rightLabel],
        ["RAM ", "VRAM"],
      ];
    }

    const t = this.telemetry;
    const rows = [
      [pad3Unit(t.cpuTemp, "C"), this.dataMode === 0 ? pad3Unit(t.cpuLoad, "%") : pad3Unit(t.cpuPower, "W")],
      [pad3Unit(t.gpuTemp, "C"), this.dataMode === 0 ? pad3Unit(t.gpuLoad, "%") : pad3Unit(t.gpuPower, "W")],
      [pad3Unit(t.ram, "%"), pad3Unit(t.vram, "%")],
    ];

    if (this.overlay.ram.until > now && this.overlay.ram.text) {
      rows[2][0] = this.overlay.ram.text;
    } else if (this.micMuted) {
      rows[2][0] = "MUTE";
    }

    if (this.overlay.vram.until > now && this.overlay.vram.text) {
      rows[2][1] = this.overlay.vram.text;
    } else if (this.spkMuted) {
      rows[2][1] = "MUTE";
    }

    return rows;
  }

  // --- Physical & UI actions ---

  // Right Knob: Brightness (1..10, leaves AUTO mode)
  rotateE1(delta) {
    const dir = delta > 0 ? 1 : -1;
    this.autoBrightness = false;
    this.brightness = Math.max(1, Math.min(10, this.brightness + dir));
    const pct = Math.round((this.brightness * 100) / 10);
    this._showOverlay("vram", pad3Unit(pct, "%"));
    this._pulse(`手动亮度 ${this.brightness}/10 (${pct}%)`, `Manual brightness ${this.brightness}/10 (${pct}%)`);
    this._log("light", `手动亮度调整 → ${this.brightness}/10`, `Manual brightness → ${this.brightness}/10`);
    this.onPhysical?.("knob", "e1", dir);
    this.emit();
  }

  // Right Knob Click: Brightness AUTO <-> MANUAL
  pressB2() {
    this.autoBrightness = !this.autoBrightness;
    if (this.autoBrightness) {
      // Matches control_ui.c: first apply upon entering AUTO follows immediately without 3 s wait
      const now = performance.now();
      this.ambientSampled = this.ambientAdc;
      this.ambientEma = this.ambientAdc;
      this.brightness = mapAdcToLevel(this.ambientEma);
      this.autoTarget = this.brightness;
      this.autoTargetSince = now;
      this._showOverlay("vram", "AUTO");
      this._pulse("已开启光敏自动调光", "Auto-dimming enabled");
      this._log("light", `切回自动调光 · 当前 ${this.brightness}/10`, `Auto-dimming on · level ${this.brightness}/10`);
    } else {
      const pct = Math.round((this.brightness * 100) / 10);
      this._showOverlay("vram", pad3Unit(pct, "%"));
      this._pulse(`切换为手动亮度 ${this.brightness}/10`, `Manual brightness ${this.brightness}/10`);
      this._log("light", `切换为手动调光 · ${this.brightness}/10`, `Switched to manual · ${this.brightness}/10`);
    }
    this.onPhysical?.("knobPress", "e1");
    this.emit();
  }

  // Center Knob: Volume (±2%)
  rotateE2(delta) {
    const dir = delta > 0 ? 1 : -1;
    this.volume = Math.max(0, Math.min(100, this.volume + dir * 2));
    this._showOverlay("vram", pad3Unit(this.volume, "%"));
    this._openFlyout();
    this._pulse(`系统音量 ${this.volume}%`, `System volume ${this.volume}%`);
    this._log("audio", `系统主音量 → ${this.volume}%`, `Master volume → ${this.volume}%`);
    this.onPhysical?.("knob", "e2", dir);
    this.emit();
  }

  setVolumeDirect(val) {
    this.volume = Math.max(0, Math.min(100, Math.round(val)));
    this._showOverlay("vram", pad3Unit(this.volume, "%"));
    this._openFlyout();
    this._pulse(`系统音量 ${this.volume}%`, `System volume ${this.volume}%`);
    this._log("audio", `电脑面板调音 → ${this.volume}%`, `PC volume → ${this.volume}%`);
    this.emit();
  }

  // Center Knob Click: Speaker Mute
  pressB1() {
    this.spkMuted = !this.spkMuted;
    if (!this.spkMuted) {
      this._showOverlay("vram", pad3Unit(this.volume, "%"));
      this._pulse(`取消静音 (${this.volume}%)`, `Speaker unmuted (${this.volume}%)`);
      this._log("audio", `扬声器取消静音 · ${this.volume}%`, `Speaker unmuted · ${this.volume}%`);
    } else {
      this.overlay.vram.until = 0;
      this._pulse("扬声器已静音", "Speaker muted");
      this._log("audio", "扬声器静音 (MUTE)", "Speaker muted (MUTE)");
    }
    this._openFlyout();
    this.onPhysical?.("knobPress", "e2");
    this.emit();
  }

  // Left Knob: Output Device step
  rotateE3(delta) {
    const dir = delta > 0 ? 1 : -1;
    const len = AUDIO_DEVICES.length;
    this.deviceIdx = (this.deviceIdx + dir + len) % len;
    const dev = this.currentDevice;
    this._showOverlay("ram", dev.short);
    this._openFlyout();
    this._pulse(`输出切换 → ${dev.zh}`, `Output → ${dev.en}`);
    this._log("device", `输出设备 → ${dev.short} (${dev.zh})`, `Output → ${dev.short} (${dev.en})`);
    this.onPhysical?.("knob", "e3", dir);
    this.emit();
  }

  selectDevice(idx) {
    if (idx < 0 || idx >= AUDIO_DEVICES.length) return;
    this.deviceIdx = idx;
    const dev = this.currentDevice;
    this._showOverlay("ram", dev.short);
    this._openFlyout();
    this._pulse(`输出切换 → ${dev.zh}`, `Output → ${dev.en}`);
    this._log("device", `输出设备 → ${dev.short}`, `Output → ${dev.short}`);
    this.emit();
  }

  // Left Knob Click: Mic Mute
  pressB3() {
    this.micMuted = !this.micMuted;
    if (!this.micMuted) {
      this._showOverlay("ram", "MIC ");
      this._pulse("麦克风已开启", "Microphone active");
      this._log("audio", "麦克风已开启", "Microphone active");
    } else {
      this.overlay.ram.until = 0;
      this._pulse("麦克风已闭麦", "Microphone muted");
      this._log("audio", "麦克风已闭麦 (MUTE)", "Microphone muted (MUTE)");
    }
    this._openFlyout();
    this.onPhysical?.("knobPress", "e3");
    this.emit();
  }

  // Bottom Key: Power W <-> Load % with 2 s preview
  pressB4() {
    this.onPhysical?.("key", "b4");
    if (this.preview || this.screenOff) return;
    this.preview = true;
    this.previewTarget = this.dataMode === 1 ? 0 : 1;
    this.previewUntil = performance.now() + PREVIEW_MS;
    if (this.previewTarget === 0) {
      this._pulse("预览 2 秒 → 切换为占用率 (%)", "2s preview → Load (%)");
      this._log("mode", "右列切换预览 → CPU/GPU 占用率 (%)", "Previewing → CPU/GPU Load (%)");
    } else {
      this._pulse("预览 2 秒 → 切换为功耗 (W)", "2s preview → Power (W)");
      this._log("mode", "右列切换预览 → CPU/GPU 功耗 (W)", "Previewing → CPU/GPU Power (W)");
    }
    this.emit();
  }

  // Middle Key: Auto-sleep toggle
  pressB5() {
    this.autoSleep = !this.autoSleep;
    if (this.autoSleep) {
      if (!this.present && !this.manualOff && !this.autoOffActive) {
        this.absentSince = performance.now();
      }
      this._pulse("无人自动息屏：已开启", "Auto-sleep: Enabled");
      this._log("radar", "无人自动息屏已开启", "Auto-sleep enabled");
    } else {
      this.absentSince = null;
      if (this.autoOffActive) {
        this.autoOffActive = false;
        this.hidWakeUntil = performance.now() + 2600;
        this._pulse("关闭自动息屏 · 已唤醒显示", "Auto-sleep off · Display woken");
        this._log("hid", "关闭自动息屏 · HID 唤醒主机显示", "Auto-sleep off · HID wake sent");
      } else {
        this._pulse("无人自动息屏：已关闭", "Auto-sleep: Disabled");
        this._log("radar", "无人自动息屏已关闭", "Auto-sleep disabled");
      }
    }
    this.onPhysical?.("key", "b5");
    this.emit();
  }

  // Top Key: Manual screen off / wake toggle
  pressB6() {
    const wasOff = this.screenOff;
    if (this.manualOff) {
      this.manualOff = false;
      this.autoOffActive = false;
      if (!this.present && this.autoSleep) {
        this.absentSince = performance.now();
      }
      if (wasOff) {
        this.hidWakeUntil = performance.now() + 2600;
      }
      this._pulse("手动唤醒 · 显示器与键盘亮起", "Manual wake · Display & K87S on");
      this._log("hid", "手动唤醒 · 发送 HID 微动脉冲", "Manual wake · HID wake pulse sent");
    } else {
      this.manualOff = true;
      this.flyoutOpen = false;
      this._pulse("立即息屏 · 显示器与键盘已熄灭", "Manual sleep · Display & K87S off");
      this._log("sleep", "手动息屏 · 关闭显示器与 K87S 灯光", "Manual sleep · display & K87S off");
    }
    this.onPhysical?.("key", "b6");
    this.emit();
  }

  // Presence radar toggle
  setPresence(occupied) {
    const next = Boolean(occupied);
    if (this.present === next) return;
    this.present = next;
    const now = performance.now();

    if (next) {
      this.absentSince = null;
      if (this.autoOffActive && !this.manualOff) {
        this.autoOffActive = false;
        this.hidWakeUntil = now + 2600;
        this._pulse("检测到有人返回 · 自动唤醒显示", "Presence detected · Auto-waking");
        this._log("hid", "有人返回 · HID 唤醒显示器与键盘", "Returned · HID wake display & K87S");
      } else {
        this._pulse("检测到有人在座", "Presence: At desk");
        this._log("radar", "雷达状态 → 有人在座", "Radar → at desk");
      }
    } else {
      if (this.autoSleep && !this.manualOff) {
        this.absentSince = now;
        this._pulse("已离开座位 · 10 秒后自动息屏", "Away · sleeping in 10s");
        this._log("radar", "离开座位 · 10 秒后自动息屏", "Away · auto-sleep timer 10s");
      } else {
        this._pulse("已离开座位（自动息屏已关）", "Away (auto-sleep disabled)");
        this._log("radar", "离开座位 · 自动息屏已关闭", "Away · auto-sleep paused");
      }
    }
    this.emit();
  }

  // Ambient light slider (ADC 500 bright .. 2000 dark)
  // Room lighting updates immediately; panel PWM follows lazily via EMA + 3 s settle debounce in tick()
  setAmbientAdc(adc) {
    this.ambientAdc = Math.max(500, Math.min(2000, Math.round(adc)));
    this.emit();
  }

  closeFlyout() {
    this.flyoutOpen = false;
    this.emit();
  }

  toggleFlyout() {
    if (this.screenOff) return;
    this.flyoutOpen = !this.flyoutOpen;
    this.flyoutUntil = 0;
    this.emit();
  }
}
