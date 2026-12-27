// Web Audio tactile sounds (enabled by default):
// - Rate-limited detent clicks (max ~35 Hz) prevent rapid-drag oscillator stacking/clipping
// - Master brickwall DynamicsCompressorNode guarantees zero distortion under any gesture speed
// - Button press loudness calibrated to match gentle knob detent loudness

const GAIN_BOOST = Math.pow(10, 8 / 20); // +8 dB linear factor (≈ 2.512)
const MIN_DETENT_GAP_MS = 28; // clean mechanical ratchet ceiling (~35 ticks/s)
const MIN_CLICK_GAP_MS = 35;

class TactileAudio {
  constructor() {
    this.enabled = true;
    this.ctx = null;
    this.masterOut = null;
    this.noiseBuf = null;
    this._lastDetentMs = 0;
    this._lastClickMs = 0;
    this._bindAutoUnlock();
  }

  _bindAutoUnlock() {
    if (typeof window === "undefined") return;
    const unlock = () => {
      this._ensure();
      if (this.ctx && this.ctx.state === "running") {
        window.removeEventListener("pointerdown", unlock, true);
        window.removeEventListener("keydown", unlock, true);
        window.removeEventListener("wheel", unlock, true);
      }
    };
    window.addEventListener("pointerdown", unlock, { capture: true, passive: true });
    window.addEventListener("keydown", unlock, { capture: true, passive: true });
    window.addEventListener("wheel", unlock, { capture: true, passive: true });
  }

  setEnabled(on) {
    this.enabled = Boolean(on);
    if (this.enabled) this._ensure();
  }

  _ensure() {
    if (!this.enabled) return null;
    const AudioCtx = window.AudioContext || window.webkitAudioContext;
    if (!this.ctx && typeof AudioCtx !== "undefined") {
      this.ctx = new AudioCtx();

      // Master safety compressor/limiter so rapid spins or simultaneous clicks never clip or crackle
      const comp = this.ctx.createDynamicsCompressor();
      comp.threshold.setValueAtTime(-6, this.ctx.currentTime);
      comp.knee.setValueAtTime(6, this.ctx.currentTime);
      comp.ratio.setValueAtTime(14, this.ctx.currentTime);
      comp.attack.setValueAtTime(0.001, this.ctx.currentTime);
      comp.release.setValueAtTime(0.045, this.ctx.currentTime);
      comp.connect(this.ctx.destination);
      this.masterOut = comp;

      // Pre-allocate short exponential noise burst buffer once (zero GC per click)
      const len = Math.floor(this.ctx.sampleRate * 0.022);
      const buf = this.ctx.createBuffer(1, len, this.ctx.sampleRate);
      const data = buf.getChannelData(0);
      for (let i = 0; i < len; i++) {
        data[i] = (Math.random() * 2 - 1) * Math.exp(-i / (len * 0.24));
      }
      this.noiseBuf = buf;
    }
    if (this.ctx && this.ctx.state === "suspended") {
      this.ctx.resume().catch(() => {});
    }
    return this.ctx;
  }

  // Crisp metallic EC11 detent click (rate-limited so fast 10->100 drags sound like a clean ratchet, never clipping)
  detent(dir = 1) {
    const ctx = this._ensure();
    if (!ctx || !this.masterOut) return;

    const nowMs = performance.now();
    if (nowMs - this._lastDetentMs < MIN_DETENT_GAP_MS) return;
    this._lastDetentMs = nowMs;

    const now = ctx.currentTime;
    const osc = ctx.createOscillator();
    const gain = ctx.createGain();
    const peak = 0.08 * GAIN_BOOST; // ≈ 0.20, matching gentle ±10 rotation loudness

    osc.type = "triangle";
    osc.frequency.setValueAtTime(dir > 0 ? 1320 : 1080, now);
    osc.frequency.exponentialRampToValueAtTime(dir > 0 ? 420 : 340, now + 0.022);

    // 1.5 ms soft attack removes instantaneous step-click pops
    gain.gain.setValueAtTime(0.0001, now);
    gain.gain.linearRampToValueAtTime(peak, now + 0.0015);
    gain.gain.exponentialRampToValueAtTime(0.0001, now + 0.026);

    osc.connect(gain);
    gain.connect(this.masterOut);
    osc.onended = () => {
      osc.disconnect();
      gain.disconnect();
    };
    osc.start(now);
    osc.stop(now + 0.029);
  }

  // Tactile switch press click (loudness-matched to knob detent: clean body thock + crisp snap)
  keyClick(heavy = false) {
    const ctx = this._ensure();
    if (!ctx || !this.masterOut || !this.noiseBuf) return;

    const nowMs = performance.now();
    if (nowMs - this._lastClickMs < MIN_CLICK_GAP_MS) return;
    this._lastClickMs = nowMs;

    const now = ctx.currentTime;

    // 1. Pitched switch body thock (matches detent triangle RMS loudness cleanly)
    const bodyOsc = ctx.createOscillator();
    const bodyGain = ctx.createGain();
    const bodyPeak = (heavy ? 0.078 : 0.072) * GAIN_BOOST; // ≈ 0.18..0.196, matches detent ≈ 0.20

    bodyOsc.type = "triangle";
    bodyOsc.frequency.setValueAtTime(heavy ? 360 : 520, now);
    bodyOsc.frequency.exponentialRampToValueAtTime(heavy ? 115 : 190, now + 0.022);

    bodyGain.gain.setValueAtTime(0.0001, now);
    bodyGain.gain.linearRampToValueAtTime(bodyPeak, now + 0.0015);
    bodyGain.gain.exponentialRampToValueAtTime(0.0001, now + 0.028);

    bodyOsc.connect(bodyGain);
    bodyGain.connect(this.masterOut);
    bodyOsc.onended = () => {
      bodyOsc.disconnect();
      bodyGain.disconnect();
    };
    bodyOsc.start(now);
    bodyOsc.stop(now + 0.031);

    // 2. Crisp short mechanical contact snap transient
    const noise = ctx.createBufferSource();
    noise.buffer = this.noiseBuf;

    const filter = ctx.createBiquadFilter();
    filter.type = "bandpass";
    filter.frequency.setValueAtTime(heavy ? 1900 : 2450, now);
    filter.Q.setValueAtTime(1.2, now);

    const snapGain = ctx.createGain();
    const snapPeak = (heavy ? 0.095 : 0.082) * GAIN_BOOST; // ≈ 0.21..0.24 filtered noise transient
    snapGain.gain.setValueAtTime(0.0001, now);
    snapGain.gain.linearRampToValueAtTime(snapPeak, now + 0.001);
    snapGain.gain.exponentialRampToValueAtTime(0.0001, now + 0.021);

    noise.connect(filter);
    filter.connect(snapGain);
    snapGain.connect(this.masterOut);
    noise.onended = () => {
      noise.disconnect();
      filter.disconnect();
      snapGain.disconnect();
    };
    noise.start(now);
    noise.stop(now + 0.024);
  }
}

export const tactileAudio = new TactileAudio();
