import { ControllerState } from "./state.js";
import { DesktopUI } from "./desktop-ui.js";
import { HardwareScene3D } from "./scene3d.js";
import { applyTranslations, getLang, setLang, t } from "./i18n.js";

// Apply initial language translations
document.documentElement.lang = getLang() === "zh" ? "zh-CN" : "en";
applyTranslations();

const state = new ControllerState();
const desktopUI = new DesktopUI(state);
const scene3d = new HardwareScene3D({
  container: document.getElementById("scene-container"),
  canvas: document.getElementById("scene-canvas"),
  loadingEl: document.getElementById("scene-loading"),
  calloutLayer: document.getElementById("callout-layer"),
  pulseEl: document.getElementById("link-pulse"),
  tooltipEl: document.getElementById("scene-tooltip"),
  hoverStatusEl: document.getElementById("hover-status"),
  state,
});

// Theme toggle matching unioncyclist.github.io (dark default, shared localStorage key "theme")
const themeBtn = document.getElementById("theme-toggle");
const themeLabel = document.getElementById("theme-label");

function syncThemeLabel() {
  const isLight = document.documentElement.getAttribute("data-theme") === "light";
  if (themeLabel) {
    themeLabel.textContent = isLight ? "Dark" : "Light";
  }
}
syncThemeLabel();

themeBtn.addEventListener("click", () => {
  const isLight = document.documentElement.getAttribute("data-theme") === "light";
  const next = isLight ? "dark" : "light";
  document.documentElement.setAttribute("data-theme", next);
  localStorage.setItem("theme", next);
  syncThemeLabel();
});

// Language toggle
const langBtn = document.getElementById("lang-toggle");
langBtn.addEventListener("click", () => {
  setLang(getLang() === "zh" ? "en" : "zh");
});

window.addEventListener("langchange", () => {
  desktopUI.refreshLang();
  scene3d.refreshLang();
  syncControls(state);
});

// Appbar nav link highlight on click
const navLinks = document.querySelectorAll(".appbar-nav .nav-link");
navLinks.forEach((link) => {
  link.addEventListener("click", () => {
    navLinks.forEach((l) => l.classList.remove("is-active"));
    link.classList.add("is-active");
  });
});

// 3D Stage toolbar
const labelsBtn = document.getElementById("btn-labels");
labelsBtn.addEventListener("click", () => {
  const next = !labelsBtn.classList.contains("is-active");
  labelsBtn.classList.toggle("is-active", next);
  scene3d.setLabelsVisible(next);
});

document.getElementById("btn-reset-view").addEventListener("click", () => {
  scene3d.resetView();
});

// Plain-language Control Deck bindings
document.getElementById("qb-e3-dec").addEventListener("click", () => state.rotateE3(-1));
document.getElementById("qb-e3-inc").addEventListener("click", () => state.rotateE3(1));
document.getElementById("qb-b3").addEventListener("click", () => state.pressB3());

document.getElementById("qb-e2-dec").addEventListener("click", () => state.rotateE2(-1));
document.getElementById("qb-e2-inc").addEventListener("click", () => state.rotateE2(1));
document.getElementById("qb-b1").addEventListener("click", () => state.pressB1());

document.getElementById("qb-e1-dec").addEventListener("click", () => state.rotateE1(-1));
document.getElementById("qb-e1-inc").addEventListener("click", () => state.rotateE1(1));
document.getElementById("qb-b2").addEventListener("click", () => state.pressB2());

document.getElementById("qb-b6").addEventListener("click", () => state.pressB6());
document.getElementById("qb-b5").addEventListener("click", () => state.pressB5());
document.getElementById("qb-b4").addEventListener("click", () => state.pressB4());

// Environment & Status controls
const btnPresent = document.getElementById("btn-present");
const btnAbsent = document.getElementById("btn-absent");
const presenceCountdown = document.getElementById("presence-countdown");
const ambientSlider = document.getElementById("ambient-slider");
const ambientReadout = document.getElementById("ambient-readout");
const dpSummary = document.getElementById("dp-summary");
const dpManual = document.getElementById("dp-ind-manual");
const dpAuto = document.getElementById("dp-ind-auto");
const dpOff = document.getElementById("dp-ind-off");

const valChipDevice = document.getElementById("val-chip-device");
const valChipVolume = document.getElementById("val-chip-volume");
const valChipBrightness = document.getElementById("val-chip-brightness");
const btnMic = document.getElementById("qb-b3");
const btnMute = document.getElementById("qb-b1");
const btnAutoBri = document.getElementById("qb-b2");
const btnB6 = document.getElementById("qb-b6");
const btnB5 = document.getElementById("qb-b5");
const btnB4 = document.getElementById("qb-b4");
const stateChipB6 = document.getElementById("state-chip-b6");
const stateChipB5 = document.getElementById("state-chip-b5");
const stateChipB4 = document.getElementById("state-chip-b4");

btnPresent.addEventListener("click", () => state.setPresence(true));
btnAbsent.addEventListener("click", () => state.setPresence(false));

// Slider left = Dark (ADC 2000) -> right = Bright (ADC 500)
ambientSlider.addEventListener("input", (e) => {
  const val = Number(e.target.value);
  state.setAmbientAdc(2500 - val);
});
ambientSlider.value = String(2500 - state.ambientAdc);

function syncControls(s) {
  const now = performance.now();

  // Knob pads live values & button states
  valChipDevice.textContent = s.micMuted ? `${s.currentDevice.short} · MUTE` : s.currentDevice.short;
  valChipDevice.classList.toggle("is-alert", s.micMuted);
  btnMic.textContent = t(s.micMuted ? "ctrl.micMuted" : "ctrl.micToggle");
  btnMic.classList.toggle("is-danger", s.micMuted);

  valChipVolume.textContent = s.spkMuted ? "MUTE" : `${s.volume}%`;
  valChipVolume.classList.toggle("is-alert", s.spkMuted);
  btnMute.textContent = t(s.spkMuted ? "ctrl.muted" : "ctrl.muteToggle");
  btnMute.classList.toggle("is-danger", s.spkMuted);

  valChipBrightness.textContent = s.autoBrightness
    ? t("ctrl.briAutoVal", s.brightness)
    : t("ctrl.briManVal", s.brightness);
  btnAutoBri.textContent = t(s.autoBrightness ? "ctrl.autoBriOn" : "ctrl.autoBriManual");
  btnAutoBri.classList.toggle("is-active", s.autoBrightness);

  // Key pads live status
  btnB6.classList.toggle("is-on", s.manualOff);
  stateChipB6.textContent = t(s.screenOff ? "ctrl.stateSleeping" : "ctrl.stateAwake");

  btnB5.classList.toggle("is-on", s.autoSleep);
  stateChipB5.textContent = t(s.autoSleep ? "ctrl.stateOn" : "ctrl.stateOff");

  btnB4.classList.toggle("is-on", s.preview);
  if (s.preview) {
    stateChipB4.textContent = t("ctrl.modePreview");
  } else {
    stateChipB4.textContent = t(s.dataMode === 1 ? "ctrl.modePower" : "ctrl.modeLoad");
  }

  // Environment bar
  btnPresent.classList.toggle("is-active", s.present);
  btnAbsent.classList.toggle("is-active", !s.present);

  const rem = s.getAwayRemainingSec(now);
  if (s.present) {
    presenceCountdown.textContent = t("countdown.present");
  } else if (s.manualOff) {
    presenceCountdown.textContent = t("countdown.manual");
  } else if (rem > 0) {
    presenceCountdown.textContent = t("countdown.sec", rem);
  } else if (!s.autoSleep) {
    presenceCountdown.textContent = t("countdown.paused");
  } else {
    presenceCountdown.textContent = t("countdown.off");
  }

  let ambKey = "amb.normal";
  if (s.ambientAdc >= 1650) ambKey = "amb.veryDark";
  else if (s.ambientAdc >= 1250) ambKey = "amb.dim";
  else if (s.ambientAdc <= 750) ambKey = "amb.bright";

  const pending = s.getAutoBrightPending(now);
  if (pending) {
    ambientReadout.textContent = t("amb.settling", t(ambKey), s.brightness, pending.target, pending.remSec);
  } else {
    ambientReadout.textContent = t("amb.readout", t(ambKey), s.brightness);
  }

  const [mOff, aOff, scrOff] = s.dpMask;
  dpManual.classList.toggle("is-lit", mOff);
  dpAuto.classList.toggle("is-lit", aOff);
  dpOff.classList.toggle("is-lit", scrOff);
  const count = (mOff ? 1 : 0) + (aOff ? 1 : 0) + (scrOff ? 1 : 0);
  dpSummary.textContent = count === 0 ? t("env.dpNone") : `${count} ON`;
}

// Subscribe all views to state changes
state.subscribe((s) => {
  desktopUI.render(s);
  scene3d.syncState(s);
  syncControls(s);
});

// Initial render
desktopUI.render(state);
syncControls(state);

// Animation loop
let last = performance.now();
function animate(now) {
  const dt = Math.min(0.05, (now - last) / 1000);
  last = now;
  state.tick(now, dt);
  scene3d.update(dt);
  requestAnimationFrame(animate);
}
requestAnimationFrame(animate);
