import { ControllerState } from "./state.js";
import { DesktopUI } from "./desktop-ui.js";
import { HardwareScene3D } from "./scene3d.js";
import { tactileAudio } from "./audio.js";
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
  state,
});

// Theme toggle (exact localStorage key matching unioncyclist.github.io)
const themeBtn = document.getElementById("theme-toggle");
themeBtn.addEventListener("click", () => {
  const isDark = document.documentElement.getAttribute("data-theme") === "dark";
  if (isDark) {
    document.documentElement.removeAttribute("data-theme");
    localStorage.setItem("theme", "light");
  } else {
    document.documentElement.setAttribute("data-theme", "dark");
    localStorage.setItem("theme", "dark");
  }
});

// Language toggle
const langBtn = document.getElementById("lang-toggle");
langBtn.addEventListener("click", () => {
  setLang(getLang() === "zh" ? "en" : "zh");
});

window.addEventListener("langchange", () => {
  desktopUI.refreshLang();
  scene3d.refreshLang();
  syncSoundLabel();
  syncEnvBar(state);
});

// 3D Stage toolbar
const labelsBtn = document.getElementById("btn-labels");
labelsBtn.addEventListener("click", () => {
  const next = !labelsBtn.classList.contains("is-active");
  labelsBtn.classList.toggle("is-active", next);
  scene3d.setLabelsVisible(next);
});

const soundBtn = document.getElementById("btn-sound");
function syncSoundLabel() {
  soundBtn.textContent = t(tactileAudio.enabled ? "stage3d.soundOn" : "stage3d.soundOff");
  soundBtn.classList.toggle("is-active", tactileAudio.enabled);
}
soundBtn.addEventListener("click", () => {
  tactileAudio.setEnabled(!tactileAudio.enabled);
  syncSoundLabel();
  if (tactileAudio.enabled) tactileAudio.detent(1);
});

document.getElementById("btn-reset-view").addEventListener("click", () => {
  scene3d.resetView();
});

// Quick hardware strip bindings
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

// Environment controls
const btnPresent = document.getElementById("btn-present");
const btnAbsent = document.getElementById("btn-absent");
const presenceCountdown = document.getElementById("presence-countdown");
const ambientSlider = document.getElementById("ambient-slider");
const ambientReadout = document.getElementById("ambient-readout");
const dpSummary = document.getElementById("dp-summary");
const dpManual = document.getElementById("dp-ind-manual");
const dpAuto = document.getElementById("dp-ind-auto");
const dpOff = document.getElementById("dp-ind-off");

btnPresent.addEventListener("click", () => state.setPresence(true));
btnAbsent.addEventListener("click", () => state.setPresence(false));

// Slider moves left (Dark, ADC 2000) -> right (Bright, ADC 500) to match intuitive dark→bright UX
ambientSlider.addEventListener("input", (e) => {
  const val = Number(e.target.value);
  const adc = 2500 - val; // map left=2000 (dark) .. right=500 (bright)
  state.setAmbientAdc(adc);
});
// Set initial slider matching state.ambientAdc = 1100
ambientSlider.value = String(2500 - state.ambientAdc);

function syncEnvBar(s) {
  const now = performance.now();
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

  ambientReadout.textContent = `${t(ambKey)} · r=${s.ambientAdc} → ${s.brightness}/10`;

  const [mOff, aOff, scrOff] = s.dpMask;
  dpManual.classList.toggle("is-lit", mOff);
  dpAuto.classList.toggle("is-lit", aOff);
  dpOff.classList.toggle("is-lit", scrOff);
  const count = (mOff ? 1 : 0) + (aOff ? 1 : 0) + (scrOff ? 1 : 0);
  dpSummary.textContent = count === 0 ? t("env.dpNone") : `${count} ON`;

  // Highlight quickbar state buttons
  document.getElementById("qb-b6").classList.toggle("is-on", s.manualOff);
  document.getElementById("qb-b5").classList.toggle("is-on", !s.autoSleep);
  document.getElementById("qb-b4").classList.toggle("is-on", s.preview);
}

// Subscribe all views to state changes
state.subscribe((s) => {
  desktopUI.render(s);
  scene3d.syncState(s);
  syncEnvBar(s);
});

// Initial render
desktopUI.render(state);
syncEnvBar(state);
syncSoundLabel();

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
