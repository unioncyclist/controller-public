import { AUDIO_DEVICES } from "./state.js";
import { getLang, t } from "./i18n.js";

const ICON_SPK_ON = `
  <polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5" />
  <path d="M15.54 8.46a5 5 0 0 1 0 7.07" />
  <path d="M19.07 4.93a10 10 0 0 1 0 14.14" />`;

const ICON_SPK_MUTE = `
  <polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5" />
  <line x1="23" y1="9" x2="17" y2="15" />
  <line x1="17" y1="9" x2="23" y2="15" />`;

export class DesktopUI {
  constructor(state) {
    this.state = state;
    this._lastEventSig = "";

    this.el = {
      statusBadge: document.getElementById("pc-status-badge"),
      openAudioBtn: document.getElementById("btn-open-audio"),
      appStateText: document.getElementById("app-state-text"),
      dotKbd: document.getElementById("dot-kbd"),
      valKbd: document.getElementById("val-kbd"),
      dotDisplay: document.getElementById("dot-display"),
      valDisplay: document.getElementById("val-display"),
      dotPresence: document.getElementById("dot-presence"),
      valPresence: document.getElementById("val-presence"),
      valBrightness: document.getElementById("val-brightness"),
      telCpu: document.getElementById("tel-cpu"),
      telGpu: document.getElementById("tel-gpu"),
      telMem: document.getElementById("tel-mem"),
      eventLog: document.getElementById("pc-event-log"),

      flyout: document.getElementById("win-audio-flyout"),
      flyoutClose: document.getElementById("flyout-close"),
      flyoutMuteBtn: document.getElementById("flyout-mute-btn"),
      flyoutSpkIcon: document.getElementById("flyout-spk-icon"),
      flyoutRange: document.getElementById("flyout-volume-range"),
      flyoutFill: document.getElementById("flyout-volume-fill"),
      flyoutVal: document.getElementById("flyout-volume-val"),
      flyoutDevices: document.getElementById("flyout-devices"),
      flyoutMicBtn: document.getElementById("flyout-mic-btn"),
      flyoutMicText: document.getElementById("flyout-mic-text"),
      flyoutShortTag: document.getElementById("flyout-short-tag"),

      sleepOverlay: document.getElementById("pc-sleep-overlay"),
      sleepReason: document.getElementById("sleep-reason-text"),
      hidWakeBanner: document.getElementById("hid-wake-banner"),

      tbAudioHint: document.getElementById("tb-audio-hint"),
      tbAudioBtn: document.getElementById("tb-audio-btn"),
      tbMicBadge: document.getElementById("tb-mic-badge"),
      tbVolIcon: document.getElementById("tb-vol-icon"),
      tbClock: document.getElementById("tb-clock"),
    };

    this._buildDeviceList();
    this._bindEvents();
    this._updateClock();
    setInterval(() => this._updateClock(), 15000);
  }

  _buildDeviceList() {
    this.el.flyoutDevices.innerHTML = "";
    AUDIO_DEVICES.forEach((dev, idx) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "flyout-dev-btn";
      btn.dataset.idx = String(idx);
      btn.innerHTML = `
        <span class="dev-bar"></span>
        <span class="dev-name">${getLang() === "zh" ? dev.zh : dev.en}</span>
        <span class="dev-short">${dev.short}</span>`;
      btn.addEventListener("click", () => this.state.selectDevice(idx));
      this.el.flyoutDevices.appendChild(btn);
    });
  }

  refreshLang() {
    this._lastEventSig = "";
    this._buildDeviceList();
    this.render(this.state);
  }

  _bindEvents() {
    this.el.flyoutClose.addEventListener("click", () => this.state.closeFlyout());
    this.el.flyoutMuteBtn.addEventListener("click", () => this.state.pressB1());
    this.el.flyoutMicBtn.addEventListener("click", () => this.state.pressB3());
    this.el.flyoutRange.addEventListener("input", (e) => {
      this.state.setVolumeDirect(Number(e.target.value));
    });
    this.el.tbAudioBtn.addEventListener("click", () => this.state.toggleFlyout());
    this.el.openAudioBtn?.addEventListener("click", () => this.state.toggleFlyout());
  }

  _updateClock() {
    const now = new Date();
    const hh = String(now.getHours()).padStart(2, "0");
    const mm = String(now.getMinutes()).padStart(2, "0");
    this.el.tbClock.textContent = `${hh}:${mm}`;
  }

  _renderEvents(events) {
    if (!this.el.eventLog) return;
    const lang = getLang();
    const sig = `${lang}:${events.map((e) => e.time + e.tag + e.zh).join("|")}`;
    if (sig === this._lastEventSig) return;
    this._lastEventSig = sig;

    this.el.eventLog.innerHTML = "";
    events.slice(0, 5).forEach((ev) => {
      const li = document.createElement("li");
      const timeSpan = document.createElement("span");
      timeSpan.className = "ev-time";
      timeSpan.textContent = ev.time;

      const tagSpan = document.createElement("span");
      tagSpan.className = "ev-tag";
      tagSpan.textContent = ev.tag;

      const msgSpan = document.createElement("span");
      msgSpan.className = "ev-msg";
      msgSpan.textContent = lang === "zh" ? ev.zh : ev.en;

      li.append(timeSpan, tagSpan, msgSpan);
      this.el.eventLog.appendChild(li);
    });
  }

  render(s) {
    const now = performance.now();
    const off = s.screenOff;

    // Top bar badge & audio panel button state
    this.el.statusBadge.classList.toggle("is-on", !off);
    this.el.statusBadge.textContent = t(off ? "stage2d.statusOff" : "stage2d.statusOn");
    this.el.openAudioBtn?.classList.toggle("is-active", s.flyoutOpen && !off);

    // K87S Panel app header state
    if (off) {
      this.el.appStateText.textContent = t("win.sleeping");
    } else if (s.preview) {
      this.el.appStateText.textContent = t("win.preview");
    } else {
      this.el.appStateText.textContent = t("win.idle");
    }

    this.el.dotKbd.className = "dot " + (off ? "is-off" : "is-ok");
    this.el.valKbd.textContent = t(off ? "win.kbdOff" : "win.kbdOn");

    this.el.dotDisplay.className = "dot " + (off ? "is-off" : s.autoSleep ? "is-ok" : "is-warn");
    if (s.manualOff) {
      this.el.valDisplay.textContent = t("win.displayOffManual");
    } else if (s.autoOffActive) {
      this.el.valDisplay.textContent = t("win.displayOffAuto");
    } else {
      this.el.valDisplay.textContent = t(s.autoSleep ? "win.displayOnAuto" : "win.displayOnNoAuto");
    }

    this.el.dotPresence.className = "dot " + (s.present ? "is-ok" : "is-warn");
    const rem = s.getAwayRemainingSec(now);
    if (s.present) {
      this.el.valPresence.textContent = t("countdown.present");
    } else if (rem > 0) {
      this.el.valPresence.textContent = t("countdown.sec", rem);
    } else if (!s.autoSleep) {
      this.el.valPresence.textContent = t("countdown.paused");
    } else {
      this.el.valPresence.textContent = t("countdown.off");
    }

    this.el.valBrightness.textContent = t("win.briVal", s.autoBrightness, s.brightness);

    const tel = s.telemetry;
    this.el.telCpu.textContent =
      s.dataMode === 0 ? `${tel.cpuTemp}°C · ${tel.cpuLoad}%` : `${tel.cpuTemp}°C · ${tel.cpuPower}W`;
    this.el.telGpu.textContent =
      s.dataMode === 0 ? `${tel.gpuTemp}°C · ${tel.gpuLoad}%` : `${tel.gpuTemp}°C · ${tel.gpuPower}W`;
    this.el.telMem.textContent = `${tel.ram}% / ${tel.vram}%`;

    this._renderEvents(s.events);

    // Win11 Audio Flyout
    this.el.flyout.classList.toggle("is-open", s.flyoutOpen && !off);
    this.el.flyoutMuteBtn.classList.toggle("is-muted", s.spkMuted);
    this.el.flyoutSpkIcon.innerHTML = s.spkMuted ? ICON_SPK_MUTE : ICON_SPK_ON;
    this.el.flyoutRange.value = String(s.volume);
    this.el.flyoutFill.style.width = `${s.spkMuted ? 0 : s.volume}%`;
    this.el.flyoutVal.textContent = s.spkMuted ? "M" : String(s.volume);

    this.el.flyoutDevices.querySelectorAll(".flyout-dev-btn").forEach((btn, i) => {
      btn.classList.toggle("is-active", i === s.deviceIdx);
    });

    this.el.flyoutMicBtn.classList.toggle("is-muted", s.micMuted);
    this.el.flyoutMicText.textContent = t(s.micMuted ? "audio.micMuted" : "audio.micOn");
    this.el.flyoutShortTag.textContent = s.currentDevice.short;

    // Sleep overlay & HID wake toast
    this.el.sleepOverlay.classList.toggle("is-sleeping", off);
    this.el.sleepReason.textContent = t(s.manualOff ? "win.sleepManual" : "win.sleepAuto");
    this.el.hidWakeBanner.classList.toggle("is-show", s.hidWakeUntil > now && !off);

    // Taskbar
    this.el.tbAudioHint.textContent = `${s.currentDevice.short} · ${s.spkMuted ? "MUTE" : `${s.volume}%`}`;
    this.el.tbMicBadge.classList.toggle("is-muted", s.micMuted);
    this.el.tbMicBadge.textContent = s.micMuted ? "OFF" : "MIC";
    this.el.tbVolIcon.textContent = s.spkMuted ? "🔇" : s.volume > 50 ? "🔊" : s.volume > 0 ? "🔉" : "🔈";
  }
}
