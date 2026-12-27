// Authentic firmware + K87SPanel state machine matching Program/README.md
// and the user's real hardware layout (confirmed from the 5 close-up photos):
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
  { id: "head", short: "HEAD", zh: "索尼耳机 (WH-1000XM5)", en: "Sony Headphones (WH-1000XM5)" },
  { id: "spkr", short: "SPKR", zh: "桌面扬声器 (Realtek)", en: "Desktop Speakers (Realtek)" },
  { id: "hdmi", short: "HDMI", zh: "显示器音频 (HDMI)", en: "Monitor Audio (HDMI)" },
  { id: "usbc", short: "USBC", zh: "USB-C 外置声卡", en: "USB-C Audio Interface" },
];

const AWAY_TIMEOUT_MS = 10000;
const OVERLAY_MS = 2600;
const PREVIEW_MS = 2200;

function pad3Unit(val, unit) {
  const n = Math.max(0, Math.min(999, Math.round(val)));
  return String(n).padStart(3, " ") + unit;
}

export class ControllerState {
  constructor() {
    this.listeners = new Set();

    // Live PC telemetry (gentle realistic fluctuation anchored near user's photos)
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

    // Display mode: 1 = Power (W, matching user's photos), 0 = Load (%)
    this.dataMode = 1;
    this.preview = false;
    this.previewTarget = 1;
    this.previewUntil = 0;

    // Brightness (1..10) & PA0 LDR ADC (500..2000, higher = darker in real firmware)
    this.autoBrightness = true;
    this.brightness = 7; // initial mid-bright
    this.ambientAdc = 1100; // bright/normal room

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

    // Win11 Audio Flyout auto-open state
    this.flyoutOpen = false;
    this.flyoutUntil = 0;

    // Transient 2 s overlays: ram (left row 3), vram (right row 3)
    this.overlay = {
      ram: { text: "", until: 0 },
      vram: { text: "", until: 0 },
    };

    // Transient link pulse indicator inside 3D scene
    this.pulseText = "";
    this.pulseUntil = 0;

    // Event callback for physical animations (knob rotate, key press)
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

  _showOverlay(slot, text, duration = OVERLAY_MS) {
    this.overlay[slot] = {
      text: text.padEnd(4, " ").slice(0, 4),
      until: performance.now() + duration,
    };
  }

  _pulse(text) {
    this.pulseText = text;
    this.pulseUntil = performance.now() + 2100;
  }

  _openFlyout(ms = 3800) {
    if (this.screenOff) return;
    this.flyoutOpen = true;
    this.flyoutUntil = performance.now() + ms;
  }

  // Called every frame (~60 Hz) or timer tick
  tick(now, dtSec) {
    let changed = false;

    // Gentle realistic telemetry drift every ~1.2 s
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

    // Expire B4 2 s preview
    if (this.preview && now >= this.previewUntil) {
      this.preview = false;
      this.dataMode = this.previewTarget;
      changed = true;
    }

    // Expire overlays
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

    // Expire flyout
    if (this.flyoutOpen && this.flyoutUntil > 0 && now >= this.flyoutUntil) {
      this.flyoutOpen = false;
      changed = true;
    }

    // Expire HID wake banner
    if (this.hidWakeUntil > 0 && now >= this.hidWakeUntil) {
      this.hidWakeUntil = 0;
      changed = true;
    }

    // Expire link pulse
    if (this.pulseUntil > 0 && now >= this.pulseUntil) {
      this.pulseUntil = 0;
      this.pulseText = "";
      changed = true;
    }

    // LD2410D Auto-sleep countdown
    if (!this.present && this.autoSleep && !this.manualOff && !this.autoOffActive && this.absentSince !== null) {
      const elapsed = now - this.absentSince;
      if (elapsed >= AWAY_TIMEOUT_MS) {
        this.autoOffActive = true;
        this.flyoutOpen = false;
        this._pulse("#S,0  →  PC Sleep · K87S Off");
        changed = true;
      } else {
        // Trigger UI countdown update smoothly
        changed = true;
      }
    }

    if (changed) this.emit();
  }

  getAwayRemainingSec(now = performance.now()) {
    if (this.present || !this.autoSleep || this.manualOff || this.autoOffActive || this.absentSince === null) {
      return 0;
    }
    return Math.max(0, Math.ceil((AWAY_TIMEOUT_MS - (now - this.absentSince)) / 1000));
  }

  // Build exact 3x2 TM1680 character cells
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

    // Priority: transient (2s) > sticky (MUTE) > telemetry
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

  // --- Physical actions ---

  // E1: Brightness knob (steps 1..10, leaves AUTO mode)
  rotateE1(delta) {
    const dir = delta > 0 ? 1 : -1;
    this.autoBrightness = false;
    this.brightness = Math.max(1, Math.min(10, this.brightness + dir));
    const pct = Math.round((this.brightness * 100) / 10);
    this._showOverlay("vram", pad3Unit(pct, "%"));
    this._pulse(`PWM ${this.brightness}/10 (${pct}%)`);
    this.onPhysical?.("knob", "e1", dir);
    this.emit();
  }

  // B2: Brightness AUTO <-> MANUAL
  pressB2() {
    this.autoBrightness = !this.autoBrightness;
    if (this.autoBrightness) {
      this._applyAmbientAdc(this.ambientAdc, false);
      this._showOverlay("vram", "AUTO");
      this._pulse("Brightness → AUTO");
    } else {
      const pct = Math.round((this.brightness * 100) / 10);
      this._showOverlay("vram", pad3Unit(pct, "%"));
      this._pulse(`Brightness → MANUAL ${pct}%`);
    }
    this.onPhysical?.("knobPress", "e1");
    this.emit();
  }

  // E2: Volume knob (±2% per detent)
  rotateE2(delta) {
    const dir = delta > 0 ? 1 : -1;
    this.volume = Math.max(0, Math.min(100, this.volume + dir * 2));
    this._showOverlay("vram", pad3Unit(this.volume, "%"));
    this._openFlyout();
    this._pulse(`#V,${this.volume}  →  !V,${this.volume},${this.spkMuted ? 1 : 0}`);
    this.onPhysical?.("knob", "e2", dir);
    this.emit();
  }

  setVolumeDirect(val) {
    this.volume = Math.max(0, Math.min(100, Math.round(val)));
    this._showOverlay("vram", pad3Unit(this.volume, "%"));
    this._openFlyout();
    this._pulse(`#V,${this.volume}`);
    this.emit();
  }

  // B1: Speaker Mute
  pressB1() {
    this.spkMuted = !this.spkMuted;
    if (!this.spkMuted) {
      this._showOverlay("vram", pad3Unit(this.volume, "%"));
    } else {
      // Sticky MUTE takes immediate effect
      this.overlay.vram.until = 0;
    }
    this._openFlyout();
    this._pulse(`#M,${this.spkMuted ? 1 : 0}  →  !V,${this.volume},${this.spkMuted ? 1 : 0}`);
    this.onPhysical?.("knobPress", "e2");
    this.emit();
  }

  // E3: Output Device step
  rotateE3(delta) {
    const dir = delta > 0 ? 1 : -1;
    const len = AUDIO_DEVICES.length;
    this.deviceIdx = (this.deviceIdx + dir + len) % len;
    const dev = this.currentDevice;
    this._showOverlay("ram", dev.short);
    this._openFlyout();
    this._pulse(`#D,${dir > 0 ? "+1" : "-1"}  →  !D,${this.deviceIdx},${len},${dev.short}`);
    this.onPhysical?.("knob", "e3", dir);
    this.emit();
  }

  selectDevice(idx) {
    if (idx < 0 || idx >= AUDIO_DEVICES.length) return;
    this.deviceIdx = idx;
    const dev = this.currentDevice;
    this._showOverlay("ram", dev.short);
    this._openFlyout();
    this._pulse(`!D,${idx},${AUDIO_DEVICES.length},${dev.short}`);
    this.emit();
  }

  // B3: Microphone Mute
  pressB3() {
    this.micMuted = !this.micMuted;
    if (!this.micMuted) {
      this._showOverlay("ram", "MIC ");
    } else {
      this.overlay.ram.until = 0;
    }
    this._openFlyout();
    this._pulse(`#Q,${this.micMuted ? 1 : 0}  →  !Q,${this.micMuted ? 1 : 0},1`);
    this.onPhysical?.("knobPress", "e3");
    this.emit();
  }

  // B4 ("大"): Load <-> Power with 2 s full-screen preview
  pressB4() {
    this.onPhysical?.("key", "b4");
    if (this.preview || this.screenOff) return;
    this.preview = true;
    this.previewTarget = this.dataMode === 1 ? 0 : 1;
    this.previewUntil = performance.now() + PREVIEW_MS;
    this._pulse(this.previewTarget === 0 ? "B4 Preview → Load (%)" : "B4 Preview → Power (W)");
    this.emit();
  }

  // B5 ("科"): Auto-sleep toggle
  pressB5() {
    this.autoSleep = !this.autoSleep;
    if (this.autoSleep) {
      if (!this.present && !this.manualOff && !this.autoOffActive) {
        this.absentSince = performance.now();
      }
      this._pulse("#H Auto-sleep → ON");
    } else {
      this.absentSince = null;
      if (this.autoOffActive) {
        this.autoOffActive = false;
        this.hidWakeUntil = performance.now() + 2600;
        this._pulse("#S,1 + HID Wake");
      } else {
        this._pulse("#H Auto-sleep → OFF");
      }
    }
    this.onPhysical?.("key", "b5");
    this.emit();
  }

  // B6 (🔥): Manual screen off toggle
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
      this._pulse("#S,1  →  PC Wake · K87S On");
    } else {
      this.manualOff = true;
      this.flyoutOpen = false;
      this._pulse("#S,0  →  PC Sleep · K87S Off");
    }
    this.onPhysical?.("key", "b6");
    this.emit();
  }

  // LD2410D Presence toggle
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
        this._pulse("#H,1,0 → #S,1 + HID Wake");
      } else {
        this._pulse("#H,1 → Occupied");
      }
    } else {
      if (this.autoSleep && !this.manualOff) {
        this.absentSince = now;
        this._pulse("#H,0 → Away timer 10s");
      } else {
        this._pulse("#H,0 → Away (auto paused)");
      }
    }
    this.emit();
  }

  // PA0 LDR ambient slider (ADC 500..2000; higher = darker)
  setAmbientAdc(adc) {
    this.ambientAdc = Math.max(500, Math.min(2000, Math.round(adc)));
    this._applyAmbientAdc(this.ambientAdc, true);
    this.emit();
  }

  _applyAmbientAdc(adc, showHint) {
    if (!this.autoBrightness) return;
    // Matches firmware: t = (2000 - ema) / 1500 mapped to 1..10
    const tVal = Math.max(0, Math.min(1, (2000 - adc) / 1500));
    const level = Math.max(1, Math.min(10, Math.round(1 + tVal * 9)));
    if (level !== this.brightness) {
      this.brightness = level;
      if (showHint) {
        this._pulse(`PA0 r=${adc} → PWM ${level}/10`);
      }
    }
  }

  closeFlyout() {
    this.flyoutOpen = false;
    this.emit();
  }

  toggleFlyout() {
    if (this.screenOff) return;
    this.flyoutOpen = !this.flyoutOpen;
    this.flyoutUntil = this.flyoutOpen ? 0 : 0; // stays open when clicked directly until dismissed
    this.emit();
  }
}
