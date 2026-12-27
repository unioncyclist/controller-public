import * as THREE from "three";
import { STLLoader } from "three/addons/loaders/STLLoader.js";
import { OrbitControls } from "three/addons/controls/OrbitControls.js";
import { TM1680Renderer } from "./tm1680.js";
import { tactileAudio } from "./audio.js";
import { t } from "./i18n.js";

const SCALE = 0.01; // 100 mm = 1 scene unit
const TILT_RAD = (15 * Math.PI) / 180;

// Exact millimeter offsets derived from inspecting the three repository STLs
const LOWER_OFFSET = { x: 0, y: 8.69, z: 9.0 };
const UPPER_OFFSET = { x: 0, y: 24.15, z: 9.0 };

// --- Procedural PBR Canvas Textures ---

function makeFdmTextures() {
  const size = 256;
  const bumpCanvas = document.createElement("canvas");
  bumpCanvas.width = size;
  bumpCanvas.height = size;
  const bCtx = bumpCanvas.getContext("2d");

  const roughCanvas = document.createElement("canvas");
  roughCanvas.width = size;
  roughCanvas.height = size;
  const rCtx = roughCanvas.getContext("2d");

  for (let y = 0; y < size; y++) {
    // Subtle FDM layer line oscillation + slight organic variation
    const wave = Math.sin(y * 1.45) * 18 + Math.sin(y * 0.35) * 7;
    const base = Math.max(0, Math.min(255, Math.round(128 + wave)));
    bCtx.fillStyle = `rgb(${base},${base},${base})`;
    bCtx.fillRect(0, y, size, 1);

    // Matte black PLA roughness variation
    const rv = Math.max(135, Math.min(215, Math.round(175 + wave * 0.7)));
    rCtx.fillStyle = `rgb(${rv},${rv},${rv})`;
    rCtx.fillRect(0, y, size, 1);
  }
  // Micro-speckle dust/filament grain
  for (let i = 0; i < 1600; i++) {
    const x = Math.random() * size;
    const y = Math.random() * size;
    const a = 0.04 + Math.random() * 0.06;
    bCtx.fillStyle = Math.random() > 0.5 ? `rgba(255,255,255,${a})` : `rgba(0,0,0,${a})`;
    bCtx.fillRect(x, y, 1.5, 1.5);
  }

  const bumpMap = new THREE.CanvasTexture(bumpCanvas);
  bumpMap.wrapS = bumpMap.wrapT = THREE.RepeatWrapping;
  bumpMap.repeat.set(6, 6);

  const roughnessMap = new THREE.CanvasTexture(roughCanvas);
  roughnessMap.wrapS = roughnessMap.wrapT = THREE.RepeatWrapping;
  roughnessMap.repeat.set(6, 6);

  return { bumpMap, roughnessMap };
}

// Diamond-knurled cylindrical aluminum side texture (matching macro photo)
function makeKnurlTextures() {
  const w = 512;
  const h = 192;
  const col = document.createElement("canvas");
  col.width = w;
  col.height = h;
  const cCtx = col.getContext("2d");

  const bump = document.createElement("canvas");
  bump.width = w;
  bump.height = h;
  const bCtx = bump.getContext("2d");

  cCtx.fillStyle = "#cfd5dd";
  cCtx.fillRect(0, 0, w, h);
  bCtx.fillStyle = "#202020";
  bCtx.fillRect(0, 0, w, h);

  const cols = 42;
  const rows = 10;
  const cw = w / cols;
  const rh = h / rows;

  for (let r = -1; r <= rows + 1; r++) {
    for (let c = -1; c <= cols + 1; c++) {
      const cx = (c + (r % 2) * 0.5) * cw;
      const cy = r * rh;

      // Raised diamond pyramid shading
      const g = bCtx.createRadialGradient(cx, cy, 0.5, cx, cy, cw * 0.65);
      g.addColorStop(0, "#ffffff");
      g.addColorStop(0.55, "#a0a0a0");
      g.addColorStop(1, "#181818");
      bCtx.fillStyle = g;
      bCtx.beginPath();
      bCtx.moveTo(cx, cy - rh * 0.5);
      bCtx.lineTo(cx + cw * 0.5, cy);
      bCtx.lineTo(cx, cy + rh * 0.5);
      bCtx.lineTo(cx - cw * 0.5, cy);
      bCtx.closePath();
      bCtx.fill();

      const cg = cCtx.createRadialGradient(cx, cy - rh * 0.1, 0.5, cx, cy, cw * 0.65);
      cg.addColorStop(0, "#edf1f5");
      cg.addColorStop(0.6, "#a8b1bc");
      cg.addColorStop(1, "#5c646e");
      cCtx.fillStyle = cg;
      cCtx.beginPath();
      cCtx.moveTo(cx, cy - rh * 0.5);
      cCtx.lineTo(cx + cw * 0.5, cy);
      cCtx.lineTo(cx, cy + rh * 0.5);
      cCtx.lineTo(cx - cw * 0.5, cy);
      cCtx.closePath();
      cCtx.fill();
    }
  }

  const map = new THREE.CanvasTexture(col);
  map.wrapS = THREE.RepeatWrapping;
  map.colorSpace = THREE.SRGBColorSpace;
  const bumpMap = new THREE.CanvasTexture(bump);
  bumpMap.wrapS = THREE.RepeatWrapping;
  return { map, bumpMap };
}

// Radial lathe-turned concentric brushed aluminum top cap texture
function makeBrushedCapTexture() {
  const size = 256;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");
  const cx = size / 2;
  const cy = size / 2;

  ctx.fillStyle = "#c8cfd8";
  ctx.fillRect(0, 0, size, size);

  // Anisotropic-like radial sheen bow-tie
  for (let a = 0; a < 360; a += 1) {
    const rad = (a * Math.PI) / 180;
    const bright = 0.5 + 0.5 * Math.cos(rad * 2 - 0.8);
    const v = Math.round(168 + bright * 68);
    ctx.strokeStyle = `rgb(${v},${v + 2},${v + 6})`;
    ctx.lineWidth = 2.5;
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + Math.cos(rad) * size * 0.55, cy + Math.sin(rad) * size * 0.55);
    ctx.stroke();
  }

  // Fine concentric lathe rings
  for (let r = 3; r < size * 0.5; r += 2.2) {
    const alpha = 0.05 + (Math.sin(r * 1.9) * 0.5 + 0.5) * 0.08;
    ctx.strokeStyle = Math.random() > 0.5 ? `rgba(255,255,255,${alpha})` : `rgba(40,48,60,${alpha})`;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.arc(cx, cy, r, 0, Math.PI * 2);
    ctx.stroke();
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// White spherical MA/XDA keycap legend textures matching the 5 real photos
function makeKeycapTexture(kind) {
  const size = 256;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");

  // Warm porcelain white PBT keycap surface with soft edge shading
  const bg = ctx.createRadialGradient(size * 0.48, size * 0.46, 20, size * 0.5, size * 0.5, size * 0.72);
  bg.addColorStop(0, "#f9fafb");
  bg.addColorStop(0.75, "#eceff2");
  bg.addColorStop(1, "#d9dee4");
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, size, size);

  ctx.textAlign = "center";
  ctx.textBaseline = "middle";

  if (kind === "flame") {
    // Red flame emblem with concentric ripple base (matching real photo top key!)
    ctx.save();
    ctx.translate(size * 0.5, size * 0.52);
    // Ripple rings
    ctx.strokeStyle = "rgba(220, 62, 74, 0.55)";
    ctx.lineWidth = 5;
    ctx.beginPath();
    ctx.ellipse(0, 50, 52, 16, 0, 0, Math.PI * 2);
    ctx.stroke();
    ctx.strokeStyle = "rgba(220, 62, 74, 0.35)";
    ctx.beginPath();
    ctx.ellipse(0, 50, 68, 22, 0, 0, Math.PI * 2);
    ctx.stroke();

    // Stylized flame silhouette
    const fg = ctx.createLinearGradient(0, -82, 0, 54);
    fg.addColorStop(0, "#e53e4e");
    fg.addColorStop(1, "#c82d3e");
    ctx.fillStyle = fg;
    ctx.beginPath();
    ctx.moveTo(0, -84);
    ctx.bezierCurveTo(22, -48, 52, -16, 46, 24);
    ctx.bezierCurveTo(42, 48, 18, 58, 0, 56);
    ctx.bezierCurveTo(-24, 54, -46, 38, -44, 12);
    ctx.bezierCurveTo(-42, -10, -24, -18, -16, -34);
    ctx.bezierCurveTo(-18, -14, -8, -6, 0, -2);
    ctx.bezierCurveTo(-10, -28, 6, -54, 0, -84);
    ctx.closePath();
    ctx.fill();

    // Inner bright teardrop
    ctx.fillStyle = "rgba(255, 225, 228, 0.65)";
    ctx.beginPath();
    ctx.moveTo(-2, 4);
    ctx.bezierCurveTo(14, 18, 18, 36, 4, 44);
    ctx.bezierCurveTo(-12, 44, -16, 26, -2, 4);
    ctx.fill();
    ctx.restore();
  } else if (kind === "ke") {
    ctx.fillStyle = "#2b7ec1";
    ctx.font = 'bold 148px "KaiTi", "STKaiti", "Songti SC", "PingFang SC", "Microsoft YaHei", serif';
    ctx.fillText("科", size * 0.5, size * 0.53);
  } else if (kind === "da") {
    ctx.fillStyle = "#e6a443";
    ctx.font = 'bold 150px "KaiTi", "STKaiti", "Songti SC", "PingFang SC", "Microsoft YaHei", serif';
    ctx.fillText("大", size * 0.5, size * 0.53);
  }

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// Photoresistor serpentine metallic trace texture (visible in pill window!)
function makeLdrTexture() {
  const c = document.createElement("canvas");
  c.width = 128;
  c.height = 160;
  const ctx = c.getContext("2d");

  ctx.fillStyle = "#d8cfc2";
  ctx.fillRect(0, 0, 128, 160);

  // Inner metallic border
  ctx.strokeStyle = "#8a8275";
  ctx.lineWidth = 8;
  ctx.strokeRect(10, 10, 108, 140);

  // CdS serpentine dark trace
  ctx.strokeStyle = "#3a2e25";
  ctx.lineWidth = 8;
  ctx.lineCap = "round";
  ctx.lineJoin = "round";
  ctx.beginPath();
  let y = 26;
  ctx.moveTo(24, y);
  for (let i = 0; i < 6; i++) {
    ctx.lineTo(i % 2 === 0 ? 104 : 24, y);
    y += 18;
    ctx.lineTo(i % 2 === 0 ? 104 : 24, y);
  }
  ctx.stroke();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// Warm walnut desk wood texture (matching user's desk in real photos)
function makeWoodDeskTexture() {
  const w = 512;
  const h = 512;
  const c = document.createElement("canvas");
  c.width = w;
  c.height = h;
  const ctx = c.getContext("2d");

  ctx.fillStyle = "#4b3526";
  ctx.fillRect(0, 0, w, h);

  for (let y = 0; y < h; y++) {
    const wave = Math.sin(y * 0.04) * 10 + Math.sin(y * 0.13) * 4 + (Math.random() - 0.5) * 3;
    const r = Math.max(45, Math.min(115, Math.round(78 + wave)));
    const g = Math.max(32, Math.min(82, Math.round(54 + wave * 0.72)));
    const b = Math.max(22, Math.min(58, Math.round(37 + wave * 0.52)));
    ctx.fillStyle = `rgb(${r},${g},${b})`;
    ctx.fillRect(0, y, w, 1);
  }

  // Subtle horizontal plank grain streaks
  for (let i = 0; i < 60; i++) {
    const y = Math.random() * h;
    ctx.fillStyle = `rgba(28, 18, 10, ${0.08 + Math.random() * 0.12})`;
    ctx.fillRect(0, y, w, 1 + Math.random() * 2);
  }

  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  tex.repeat.set(3, 2);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// Build rounded square spherical keycap geometry
function createSphericalKeycapGeometry() {
  const shape = new THREE.Shape();
  const s = 0.088; // ~17.6 mm wide
  const r = 0.022;
  shape.moveTo(-s + r, -s);
  shape.lineTo(s - r, -s);
  shape.quadraticCurveTo(s, -s, s, -s + r);
  shape.lineTo(s, s - r);
  shape.quadraticCurveTo(s, s, s - r, s);
  shape.lineTo(-s + r, s);
  shape.quadraticCurveTo(-s, s, -s, s - r);
  shape.lineTo(-s, -s + r);
  shape.quadraticCurveTo(-s, -s, -s + r, -s);

  const geo = new THREE.ExtrudeGeometry(shape, {
    depth: 0.068,
    bevelEnabled: true,
    bevelSegments: 4,
    steps: 2,
    bevelSize: 0.011,
    bevelThickness: 0.012,
  });

  // Taper top slightly for authentic MA/XDA keycap feel
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const z = pos.getZ(i);
    const t = Math.max(0, Math.min(1, z / 0.08));
    const taper = 1 - t * 0.13;
    pos.setX(i, pos.getX(i) * taper);
    pos.setY(i, pos.getY(i) * taper);
  }
  geo.computeVertexNormals();
  return geo;
}

// Build simplified K87S 87-key mechanical keyboard with glowing main keys & side lightbar
function buildK87SKeyboard() {
  const group = new THREE.Group();

  const bodyW = 2.65;
  const bodyD = 0.96;
  const bodyH = 0.115;

  // Matte obsidian anodized body
  const chassisMat = new THREE.MeshStandardMaterial({
    color: 0x1d2129,
    roughness: 0.56,
    metalness: 0.25,
  });
  const chassis = new THREE.Mesh(new THREE.BoxGeometry(bodyW, bodyH, bodyD), chassisMat);
  chassis.position.y = bodyH * 0.5 + 0.015;
  chassis.castShadow = true;
  chassis.receiveShadow = true;
  group.add(chassis);

  // Tilted rear foot wedge
  const foot = new THREE.Mesh(new THREE.BoxGeometry(bodyW * 0.92, 0.045, 0.2), chassisMat);
  foot.position.set(0, 0.022, -bodyD * 0.34);
  group.add(foot);

  // Key plate glowing base (main backlight!)
  const plateMat = new THREE.MeshStandardMaterial({
    color: 0x0f172a,
    emissive: 0x38bdf8,
    emissiveIntensity: 1.5,
    roughness: 0.4,
    metalness: 0.1,
  });
  const plate = new THREE.Mesh(new THREE.BoxGeometry(bodyW - 0.09, 0.012, bodyD - 0.09), plateMat);
  plate.position.set(0, bodyH + 0.016, 0);
  group.add(plate);

  // Side RGB accent strips (left + right, characteristic of K87S)
  const sideMat = new THREE.MeshStandardMaterial({
    color: 0x38bdf8,
    emissive: 0x22d3ee,
    emissiveIntensity: 2.2,
    roughness: 0.25,
  });
  const sideGeo = new THREE.BoxGeometry(0.018, 0.026, bodyD * 0.72);
  const leftSide = new THREE.Mesh(sideGeo, sideMat);
  leftSide.position.set(-bodyW * 0.5 - 0.002, bodyH * 0.62, 0);
  const rightSide = new THREE.Mesh(sideGeo, sideMat);
  rightSide.position.set(bodyW * 0.5 + 0.002, bodyH * 0.62, 0);
  group.add(leftSide, rightSide);

  // Front subtle lightbar logo accent
  const frontBar = new THREE.Mesh(new THREE.BoxGeometry(0.32, 0.016, 0.012), sideMat);
  frontBar.position.set(bodyW * 0.34, bodyH * 0.65, bodyD * 0.5 + 0.002);
  group.add(frontBar);

  // TKL (87-key) sculpted keycap matrix using InstancedMesh for silky performance
  const darkKeyMat = new THREE.MeshStandardMaterial({
    color: 0x2b313c,
    roughness: 0.52,
    metalness: 0.06,
  });
  const accentKeyMat = new THREE.MeshStandardMaterial({
    color: 0x2a569e,
    roughness: 0.45,
    metalness: 0.08,
  });

  const keys = [];
  const rowZ = [-0.36, -0.22, -0.1, 0.02, 0.14, 0.27];
  const pushKey = (x, z, w, isAccent = false) => {
    keys.push({ x, z, w, isAccent });
  };

  // Row 0: Function row (Esc + F1-F4 + F5-F8 + F9-F12 + Prt/Scr/Pau)
  pushKey(-1.18, rowZ[0], 0.11, true); // Esc accent
  for (let i = 0; i < 4; i++) pushKey(-0.96 + i * 0.132, rowZ[0], 0.112);
  for (let i = 0; i < 4; i++) pushKey(-0.36 + i * 0.132, rowZ[0], 0.112);
  for (let i = 0; i < 4; i++) pushKey(0.24 + i * 0.132, rowZ[0], 0.112);
  for (let i = 0; i < 3; i++) pushKey(0.89 + i * 0.132, rowZ[0], 0.112);

  // Row 1: Numbers + Nav
  for (let i = 0; i < 13; i++) pushKey(-1.18 + i * 0.132, rowZ[1], 0.112);
  pushKey(0.60, rowZ[1], 0.22); // Backspace
  for (let i = 0; i < 3; i++) pushKey(0.89 + i * 0.132, rowZ[1], 0.112);

  // Row 2: QWERTY + Nav
  pushKey(-1.15, rowZ[2], 0.17);
  for (let i = 0; i < 12; i++) pushKey(-0.97 + i * 0.132, rowZ[2], 0.112);
  pushKey(0.64, rowZ[2], 0.16);
  for (let i = 0; i < 3; i++) pushKey(0.89 + i * 0.132, rowZ[2], 0.112);

  // Row 3: Home row
  pushKey(-1.13, rowZ[3], 0.21);
  for (let i = 0; i < 11; i++) pushKey(-0.93 + i * 0.132, rowZ[3], 0.112);
  pushKey(0.58, rowZ[3], 0.26, true); // Enter accent

  // Row 4: Shift row + Up arrow
  pushKey(-1.1, rowZ[4], 0.27);
  for (let i = 0; i < 10; i++) pushKey(-0.86 + i * 0.132, rowZ[4], 0.112);
  pushKey(0.56, rowZ[4], 0.3);
  pushKey(1.022, rowZ[4], 0.112); // Up

  // Row 5: Bottom row + Space + Arrows
  pushKey(-1.16, rowZ[5], 0.15);
  pushKey(-0.99, rowZ[5], 0.15);
  pushKey(-0.82, rowZ[5], 0.15);
  pushKey(-0.31, rowZ[5], 0.8); // Spacebar
  pushKey(0.20, rowZ[5], 0.15);
  pushKey(0.37, rowZ[5], 0.15);
  pushKey(0.54, rowZ[5], 0.15);
  pushKey(0.71, rowZ[5], 0.14);
  for (let i = 0; i < 3; i++) pushKey(0.89 + i * 0.132, rowZ[5], 0.112);

  const unitGeo = new THREE.BoxGeometry(1, 0.068, 0.098);
  const darkKeys = keys.filter((k) => !k.isAccent);
  const accentKeys = keys.filter((k) => k.isAccent);

  const dummy = new THREE.Object3D();
  const makeInst = (list, mat) => {
    const mesh = new THREE.InstancedMesh(unitGeo, mat, list.length);
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    list.forEach((k, i) => {
      dummy.position.set(k.x, bodyH + 0.056, k.z);
      dummy.scale.set(k.w, 1, 1);
      dummy.rotation.set(0.03, 0, 0);
      dummy.updateMatrix();
      mesh.setMatrixAt(i, dummy.matrix);
    });
    mesh.instanceMatrix.needsUpdate = true;
    return mesh;
  };
  group.add(makeInst(darkKeys, darkKeyMat));
  group.add(makeInst(accentKeys, accentKeyMat));

  // Subtle key legend glow light spilling onto desk
  const kbdGlow = new THREE.PointLight(0x38bdf8, 0.55, 2.2, 2);
  kbdGlow.position.set(0, 0.34, 0.1);
  group.add(kbdGlow);

  return { group, plateMat, sideMat, kbdGlow };
}

export class HardwareScene3D {
  constructor({ container, canvas, loadingEl, calloutLayer, pulseEl, state }) {
    this.container = container;
    this.canvas = canvas;
    this.loadingEl = loadingEl;
    this.calloutLayer = calloutLayer;
    this.pulseEl = pulseEl;
    this.state = state;

    this.showLabels = false;
    this.interactables = []; // meshes for raycasting
    this.knobs = {}; // e1, e2, e3 state + group refs
    this.keys = {}; // b4, b5, b6 state + group refs
    this.callouts = [];
    this.calloutAnchors = [];

    this.tmRenderer = new TM1680Renderer(1024, 858);
    this.tmTexture = new THREE.CanvasTexture(this.tmRenderer.canvas);
    this.tmTexture.colorSpace = THREE.SRGBColorSpace;
    this.tmTexture.anisotropy = 4;

    this.raycaster = new THREE.Raycaster();
    this.pointer = new THREE.Vector2();
    this.dragState = null;

    this.kbdLightTarget = 1;
    this.kbdLightCurrent = 1;
    this.ledGlowTarget = 1;
    this.ledGlowCurrent = 1;

    this._initScene();
    this._buildDesk();
    this._buildKeyboard();
    this._loadHardware();
    this._bindInput();

    this.state.onPhysical = (kind, id, dir = 1) => {
      if (kind === "knob" && this.knobs[id]) {
        this.knobs[id].targetAngle -= dir * ((2 * Math.PI) / 15);
        tactileAudio.detent(dir);
      } else if (kind === "knobPress" && this.knobs[id]) {
        this.knobs[id].pressAnim = 1;
        tactileAudio.keyClick(false);
      } else if (kind === "key" && this.keys[id]) {
        this.keys[id].pressAnim = 1;
        tactileAudio.keyClick(true);
      }
    };

    this._resizeObserver = new ResizeObserver(() => this._resize());
    this._resizeObserver.observe(this.container);
    this._resize();
  }

  _initScene() {
    this.scene = new THREE.Scene();
    this.scene.fog = new THREE.Fog(0x121826, 6.5, 13.5);

    this.camera = new THREE.PerspectiveCamera(34, 1.4, 0.1, 40);
    this.defaultCamPos = new THREE.Vector3(0.58, 1.88, 3.82);
    this.defaultTarget = new THREE.Vector3(0.06, 0.72, 0.12);
    this.camera.position.copy(this.defaultCamPos);

    this.renderer = new THREE.WebGLRenderer({
      canvas: this.canvas,
      antialias: true,
      alpha: true,
      powerPreference: "high-performance",
    });
    this.renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.12;

    this.controls = new OrbitControls(this.camera, this.canvas);
    this.controls.target.copy(this.defaultTarget);
    this.controls.enableDamping = true;
    this.controls.dampingFactor = 0.08;
    this.controls.enablePan = false;
    // Restricted front-arc rotation as requested
    this.controls.minAzimuthAngle = -0.78;
    this.controls.maxAzimuthAngle = 0.78;
    this.controls.minPolarAngle = 0.56;
    this.controls.maxPolarAngle = 1.42;
    this.controls.minDistance = 2.15;
    this.controls.maxDistance = 5.2;
    this.controls.update();

    // Studio three-point lighting for realistic metal & FDM layer highlights
    const hemi = new THREE.HemisphereLight(0xdce8ff, 0x3b2a1e, 0.78);
    this.scene.add(hemi);

    const key = new THREE.DirectionalLight(0xfff4e6, 1.9);
    key.position.set(2.4, 3.8, 3.2);
    key.castShadow = true;
    key.shadow.mapSize.set(1024, 1024);
    key.shadow.camera.near = 0.5;
    key.shadow.camera.far = 11;
    key.shadow.camera.left = -2.8;
    key.shadow.camera.right = 2.8;
    key.shadow.camera.top = 2.8;
    key.shadow.camera.bottom = -2.2;
    key.shadow.bias = -0.0005;
    this.scene.add(key);

    const fill = new THREE.DirectionalLight(0x9bc0ff, 0.72);
    fill.position.set(-2.8, 1.8, 2.2);
    this.scene.add(fill);

    const rim = new THREE.DirectionalLight(0xc8dcff, 0.85);
    rim.position.set(-1.2, 2.6, -2.5);
    this.scene.add(rim);
  }

  _buildDesk() {
    // Warm walnut wood desk surface
    const woodTex = makeWoodDeskTexture();
    const desk = new THREE.Mesh(
      new THREE.PlaneGeometry(16, 10),
      new THREE.MeshStandardMaterial({
        map: woodTex,
        roughness: 0.72,
        metalness: 0.04,
      })
    );
    desk.rotation.x = -Math.PI / 2;
    desk.position.y = 0;
    desk.receiveShadow = true;
    this.scene.add(desk);

    // Subtle dark felt desk mat under the keyboard area
    const mat = new THREE.Mesh(
      new THREE.BoxGeometry(3.45, 0.012, 1.55),
      new THREE.MeshStandardMaterial({
        color: 0x1a1e26,
        roughness: 0.94,
        metalness: 0.0,
      })
    );
    mat.position.set(-0.22, 0.006, 0.72);
    mat.receiveShadow = true;
    this.scene.add(mat);
  }

  _buildKeyboard() {
    const kbd = buildK87SKeyboard();
    kbd.group.position.set(-0.22, 0.01, 0.78);
    kbd.group.rotation.y = 0.08;
    this.scene.add(kbd.group);
    this.keyboard = kbd;

    this._addCalloutAnchor("kbd", new THREE.Vector3(-0.22, 0.24, 0.78), "callout.kbd");
  }

  async _loadHardware() {
    const loader = new STLLoader();
    const loadGeo = (url) =>
      new Promise((resolve, reject) => loader.load(url, resolve, undefined, reject));

    try {
      const [upperGeo, lowerGeo, backGeo] = await Promise.all([
        loadGeo("./assets/models/front-upper.stl"),
        loadGeo("./assets/models/front-lower.stl"),
        loadGeo("./assets/models/back-plate.stl"),
      ]);

      const { bumpMap, roughnessMap } = makeFdmTextures();
      const shellMatUpper = new THREE.MeshStandardMaterial({
        color: 0x1f2228,
        roughness: 0.78,
        metalness: 0.08,
        bumpMap,
        bumpScale: 0.005,
        roughnessMap,
      });
      // Slight subtle shade difference on lower print to accentuate the real split seam
      const shellMatLower = shellMatUpper.clone();
      shellMatLower.color.setHex(0x1b1e23);
      const shellMatBack = shellMatUpper.clone();
      shellMatBack.color.setHex(0x17191e);

      // Console assembly in STL millimeter coordinate space first
      const raw = new THREE.Group();

      const backMesh = new THREE.Mesh(backGeo, shellMatBack);
      backMesh.castShadow = true;
      backMesh.receiveShadow = true;
      raw.add(backMesh);

      const lowerMesh = new THREE.Mesh(lowerGeo, shellMatLower);
      lowerMesh.position.set(LOWER_OFFSET.x, LOWER_OFFSET.y, LOWER_OFFSET.z);
      lowerMesh.castShadow = true;
      lowerMesh.receiveShadow = true;
      raw.add(lowerMesh);

      const upperMesh = new THREE.Mesh(upperGeo, shellMatUpper);
      upperMesh.position.set(UPPER_OFFSET.x, UPPER_OFFSET.y, UPPER_OFFSET.z);
      upperMesh.castShadow = true;
      upperMesh.receiveShadow = true;
      raw.add(upperMesh);

      // --- TM1680 Display Behind 6% Smoked Acrylic ---
      // Upper cutout: X=[10.5, 133.5] (123 x 103 mm), centered at (72, 97.7)
      // Use MeshStandardMaterial with matte anti-glare roughness so PointLight never creates a fake center dot!
      const dispW = 123.0;
      const dispH = 103.0;
      this.displayMat = new THREE.MeshStandardMaterial({
        color: 0x050506,
        map: this.tmTexture,
        emissive: 0xffffff,
        emissiveMap: this.tmTexture,
        emissiveIntensity: 1.5,
        roughness: 0.96,
        metalness: 0.0,
      });
      const displayPlane = new THREE.Mesh(new THREE.PlaneGeometry(dispW + 2, dispH + 2), this.displayMat);
      displayPlane.position.set(72.0 + UPPER_OFFSET.x, 97.7 + UPPER_OFFSET.y, 15.1 + UPPER_OFFSET.z);
      raw.add(displayPlane);

      // Subtle red ambient glow light placed lower & farther forward to spill warmth on the knobs/bezel
      this.ledGlowLight = new THREE.PointLight(0xff241a, 0.36, 1.9, 2);
      this.ledGlowLight.position.set(72.0 + UPPER_OFFSET.x, 58.0 + UPPER_OFFSET.y, 58.0 + UPPER_OFFSET.z);
      raw.add(this.ledGlowLight);

      // --- LDR Photoresistor pill window between B6 & B5 ---
      const ldrMat = new THREE.MeshStandardMaterial({
        map: makeLdrTexture(),
        roughness: 0.32,
        metalness: 0.35,
      });
      const ldrMesh = new THREE.Mesh(new THREE.BoxGeometry(4.4, 5.4, 1.6), ldrMat);
      ldrMesh.position.set(164.0 + UPPER_OFFSET.x, 117.17 + UPPER_OFFSET.y, 15.1 + UPPER_OFFSET.z);
      raw.add(ldrMesh);

      // --- 3 White Spherical Keycaps (B6 top -> B4 bottom) ---
      const capGeo = createSphericalKeycapGeometry();
      const switchHousingMat = new THREE.MeshPhysicalMaterial({
        color: 0xeef3f8,
        roughness: 0.25,
        transmission: 0.45,
        thickness: 0.04,
      });

      const keyDefs = [
        { id: "b6", y: 134.7, tex: "flame", label: "callout.b6", action: () => this.state.pressB6() },
        { id: "b5", y: 99.7, tex: "ke", label: "callout.b5", action: () => this.state.pressB5() },
        { id: "b4", y: 64.7, tex: "da", label: "callout.b4", action: () => this.state.pressB4() },
      ];

      keyDefs.forEach((kd) => {
        const g = new THREE.Group();
        const basePos = new THREE.Vector3(164.0 + UPPER_OFFSET.x, kd.y + UPPER_OFFSET.y, 15.0 + UPPER_OFFSET.z);
        g.position.copy(basePos);

        // Translucent switch housing visible on side (exact detail from photo 2!)
        const housing = new THREE.Mesh(new THREE.BoxGeometry(14.5, 14.5, 6.2), switchHousingMat);
        housing.position.z = 2.0;
        g.add(housing);

        const capMat = new THREE.MeshStandardMaterial({
          map: makeKeycapTexture(kd.tex),
          roughness: 0.34,
          metalness: 0.02,
        });
        // Scale capGeo (created in ~0.18 units) to ~18 mm
        const cap = new THREE.Mesh(capGeo, capMat);
        cap.scale.set(100, 100, 100);
        cap.position.z = 4.6;
        cap.castShadow = true;
        cap.receiveShadow = true;
        cap.userData = { kind: "key", id: kd.id, action: kd.action };
        g.add(cap);

        // Assign planar UVs across the top face of ExtrudeGeometry so the icon centers cleanly
        const pos = capGeo.attributes.position;
        const uv = capGeo.attributes.uv;
        for (let i = 0; i < pos.count; i++) {
          uv.setXY(i, (pos.getX(i) + 0.092) / 0.184, (pos.getY(i) + 0.092) / 0.184);
        }
        uv.needsUpdate = true;

        raw.add(g);
        this.interactables.push(cap);
        this.keys[kd.id] = { group: g, baseZ: basePos.z, pressAnim: 0, label: kd.label };
      });

      // --- 3 Diamond-Knurled Aluminum EC11 Knobs (E3 left -> E1 right) ---
      const knurl = makeKnurlTextures();
      const capTex = makeBrushedCapTexture();
      const knobSideMat = new THREE.MeshStandardMaterial({
        map: knurl.map,
        bumpMap: knurl.bumpMap,
        bumpScale: 0.028,
        metalness: 0.86,
        roughness: 0.34,
      });
      const knobTopMat = new THREE.MeshStandardMaterial({
        map: capTex,
        metalness: 0.9,
        roughness: 0.24,
      });
      const knobShaftMat = new THREE.MeshStandardMaterial({
        color: 0x353b45,
        metalness: 0.5,
        roughness: 0.5,
      });

      const knobDefs = [
        {
          id: "e3",
          x: 90.0,
          label: "callout.e3",
          onRotate: (d) => this.state.rotateE3(d),
          onPress: () => this.state.pressB3(),
        },
        {
          id: "e2",
          x: 125.0,
          label: "callout.e2",
          onRotate: (d) => this.state.rotateE2(d),
          onPress: () => this.state.pressB1(),
        },
        {
          id: "e1",
          x: 160.0,
          label: "callout.e1",
          onRotate: (d) => this.state.rotateE1(d),
          onPress: () => this.state.pressB2(),
        },
      ];

      knobDefs.forEach((kd) => {
        const mount = new THREE.Group();
        mount.position.set(kd.x + LOWER_OFFSET.x, 21.38 + LOWER_OFFSET.y, 47.24 + LOWER_OFFSET.z);
        // Align knob axis perpendicular to the 15°-tilted lower front deck
        mount.rotation.x = TILT_RAD;

        const spin = new THREE.Group();
        const cyl = new THREE.Mesh(
          new THREE.CylinderGeometry(10.75, 10.75, 17.0, 48, 1, false),
          [knobSideMat, knobTopMat, knobShaftMat]
        );
        cyl.position.y = 9.0;
        cyl.castShadow = true;
        cyl.receiveShadow = true;
        cyl.userData = { kind: "knob", id: kd.id, onRotate: kd.onRotate, onPress: kd.onPress };
        spin.add(cyl);

        // Subtle chamfered rim highlight ring on top of knob
        const ring = new THREE.Mesh(
          new THREE.TorusGeometry(10.35, 0.42, 8, 48),
          new THREE.MeshStandardMaterial({ color: 0xe2e8f0, metalness: 0.92, roughness: 0.18 })
        );
        ring.rotation.x = Math.PI / 2;
        ring.position.y = 17.45;
        spin.add(ring);

        mount.add(spin);
        raw.add(mount);

        this.interactables.push(cyl);
        this.knobs[kd.id] = {
          mount,
          spin,
          baseY: mount.position.y,
          angle: 0,
          targetAngle: 0,
          pressAnim: 0,
          label: kd.label,
        };
      });

      // Assemble, scale mm -> scene units, tilt back -15° so it sits flat on the desk!
      const consoleRoot = new THREE.Group();
      raw.scale.set(SCALE, SCALE, SCALE);
      // Center X around 96 mm
      raw.position.set(-96 * SCALE, 0, -40 * SCALE);

      const tilted = new THREE.Group();
      tilted.add(raw);
      tilted.rotation.x = -TILT_RAD;
      consoleRoot.add(tilted);

      // Compute exact bounding box after rotation and seat flush on desk (y = 0)
      consoleRoot.updateMatrixWorld(true);
      const box = new THREE.Box3().setFromObject(consoleRoot);
      consoleRoot.position.y -= box.min.y;
      // Place hero panel prominently centered-right slightly behind the K87S keyboard
      consoleRoot.position.x = 0.24;
      consoleRoot.position.z = -0.34;
      this.scene.add(consoleRoot);
      this.consoleRoot = consoleRoot;

      // Register callout anchor objects neatly outside keycaps and staggered on knobs (zero overlap)
      this._createCalloutFromObject("b6", this.keys.b6.group, "callout.b6", new THREE.Vector3(38, 2, 10));
      this._createCalloutFromObject("ldr", ldrMesh, "callout.ldr", new THREE.Vector3(38, 0, 8));
      this._createCalloutFromObject("b5", this.keys.b5.group, "callout.b5", new THREE.Vector3(38, 0, 10));
      this._createCalloutFromObject("b4", this.keys.b4.group, "callout.b4", new THREE.Vector3(38, -2, 10));
      this._createCalloutFromObject("e3", this.knobs.e3.mount, "callout.e3", new THREE.Vector3(-14, 18, 28));
      this._createCalloutFromObject("e2", this.knobs.e2.mount, "callout.e2", new THREE.Vector3(0, 32, 18));
      this._createCalloutFromObject("e1", this.knobs.e1.mount, "callout.e1", new THREE.Vector3(24, 18, 28));

      // Initial render of TM1680 texture
      this.syncState(this.state);
      this.loadingEl.classList.add("is-hidden");
    } catch (err) {
      console.error("Failed to load STL assets:", err);
      this.loadingEl.innerHTML = `<span>Failed to load STL models: ${err.message}</span>`;
    }
  }

  _addCalloutAnchor(id, worldPos, i18nKey) {
    const obj = new THREE.Object3D();
    obj.position.copy(worldPos);
    this.scene.add(obj);
    const el = document.createElement("div");
    el.className = "callout-tag";
    el.textContent = t(i18nKey);
    this.calloutLayer.appendChild(el);
    this.callouts.push({ id, obj, el, i18nKey });
  }

  _createCalloutFromObject(id, parentObj, i18nKey, localOffset) {
    const anchor = new THREE.Object3D();
    anchor.position.copy(localOffset);
    parentObj.add(anchor);
    const el = document.createElement("div");
    el.className = "callout-tag";
    el.textContent = t(i18nKey);
    this.calloutLayer.appendChild(el);
    this.callouts.push({ id, obj: anchor, el, i18nKey });
  }

  refreshLang() {
    this.callouts.forEach((c) => {
      c.el.textContent = t(c.i18nKey);
    });
  }

  setLabelsVisible(visible) {
    this.showLabels = Boolean(visible);
    this.calloutLayer.classList.toggle("is-hidden", !this.showLabels);
  }

  resetView() {
    this.camera.position.copy(this.defaultCamPos);
    this.controls.target.copy(this.defaultTarget);
    this.controls.update();
  }

  _setPointerFromEvent(e) {
    const rect = this.canvas.getBoundingClientRect();
    this.pointer.x = ((e.clientX - rect.left) / rect.width) * 2 - 1;
    this.pointer.y = -((e.clientY - rect.top) / rect.height) * 2 + 1;
  }

  _hitInteractable() {
    this.raycaster.setFromCamera(this.pointer, this.camera);
    const hits = this.raycaster.intersectObjects(this.interactables, false);
    return hits.length > 0 ? hits[0].object : null;
  }

  _bindInput() {
    this.canvas.addEventListener("pointermove", (e) => {
      this._setPointerFromEvent(e);
      if (this.dragState) {
        if (this.dragState.kind === "knob") {
          const dy = this.dragState.lastY - e.clientY;
          const dx = e.clientX - this.dragState.lastX;
          const delta = dy + dx * 0.5;
          this.dragState.accum += delta;
          this.dragState.totalMove += Math.abs(delta);
          this.dragState.lastY = e.clientY;
          this.dragState.lastX = e.clientX;
          const stepPx = 14;
          while (Math.abs(this.dragState.accum) >= stepPx) {
            const dir = this.dragState.accum > 0 ? 1 : -1;
            this.dragState.accum -= dir * stepPx;
            this.dragState.obj.userData.onRotate(dir);
          }
        }
        return;
      }

      const hit = this._hitInteractable();
      if (!hit) {
        this.canvas.style.cursor = "grab";
      } else if (hit.userData.kind === "knob") {
        this.canvas.style.cursor = "ns-resize";
      } else {
        this.canvas.style.cursor = "pointer";
      }
    });

    this.canvas.addEventListener("pointerdown", (e) => {
      this._setPointerFromEvent(e);
      const hit = this._hitInteractable();
      if (!hit) return;

      this.controls.enabled = false;
      this.canvas.setPointerCapture(e.pointerId);
      this.dragState = {
        kind: hit.userData.kind,
        obj: hit,
        pointerId: e.pointerId,
        lastX: e.clientX,
        lastY: e.clientY,
        accum: 0,
        totalMove: 0,
      };
    });

    const endDrag = (e) => {
      if (!this.dragState) return;
      const ds = this.dragState;
      this.dragState = null;
      this.controls.enabled = true;
      try {
        this.canvas.releasePointerCapture(ds.pointerId);
      } catch {
        // ignore if already released
      }

      // Click without dragging triggers press action
      if (ds.totalMove < 6) {
        if (ds.kind === "key") {
          ds.obj.userData.action();
        } else if (ds.kind === "knob") {
          ds.obj.userData.onPress();
        }
      }
      void e;
    };

    this.canvas.addEventListener("pointerup", endDrag);
    this.canvas.addEventListener("pointercancel", endDrag);

    // Mouse wheel directly over a knob rotates it one detent at a time!
    this.canvas.addEventListener(
      "wheel",
      (e) => {
        this._setPointerFromEvent(e);
        const hit = this._hitInteractable();
        if (hit && hit.userData.kind === "knob") {
          e.preventDefault();
          e.stopPropagation();
          hit.userData.onRotate(e.deltaY < 0 ? 1 : -1);
        }
      },
      { passive: false }
    );
  }

  syncState(s) {
    const now = performance.now();
    this.tmRenderer.render({
      rows: s.getDisplayRows(now),
      brightness: s.brightness,
      dp: s.dpMask,
    });
    this.tmTexture.needsUpdate = true;

    const normBri = (s.brightness - 1) / 9;
    this.ledGlowTarget = s.screenOff ? 0.04 : 0.22 + normBri * 0.55;
    this.kbdLightTarget = s.screenOff ? 0.0 : 1.0;

    if (this.displayMat) {
      this.displayMat.emissiveIntensity = s.screenOff ? 1.0 : 1.15 + normBri * 0.72;
    }

    // Link pulse pill inside 3D stage
    if (s.pulseText && s.pulseUntil > now) {
      this.pulseEl.textContent = s.pulseText;
      this.pulseEl.classList.add("is-show");
    } else {
      this.pulseEl.classList.remove("is-show");
    }
  }

  _resize() {
    const w = this.container.clientWidth;
    const h = this.container.clientHeight;
    if (w === 0 || h === 0) return;
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.renderer.setSize(w, h, false);
  }

  _updateCallouts() {
    if (!this.showLabels) return;
    const w = this.container.clientWidth;
    const h = this.container.clientHeight;
    const v = new THREE.Vector3();

    this.callouts.forEach((c) => {
      c.obj.getWorldPosition(v);
      v.project(this.camera);
      const visible = v.z >= -1 && v.z <= 1;
      if (!visible) {
        c.el.style.opacity = "0";
        return;
      }
      const x = (v.x * 0.5 + 0.5) * w;
      const y = (-v.y * 0.5 + 0.5) * h;
      c.el.style.opacity = "1";
      c.el.style.left = `${x.toFixed(1)}px`;
      c.el.style.top = `${y.toFixed(1)}px`;
    });
  }

  update(dt) {
    // Smooth knob spin + detent press bounce
    Object.values(this.knobs).forEach((k) => {
      k.angle += (k.targetAngle - k.angle) * Math.min(1, dt * 16);
      k.spin.rotation.y = k.angle;
      if (k.pressAnim > 0) {
        k.pressAnim = Math.max(0, k.pressAnim - dt * 6.5);
        const pressOffset = Math.sin(k.pressAnim * Math.PI) * 2.4;
        k.mount.position.y = k.baseY - pressOffset * Math.cos(TILT_RAD);
      } else {
        k.mount.position.y = k.baseY;
      }
    });

    // Smooth keycap press animation
    Object.values(this.keys).forEach((k) => {
      if (k.pressAnim > 0) {
        k.pressAnim = Math.max(0, k.pressAnim - dt * 7.5);
        k.group.position.z = k.baseZ - Math.sin(k.pressAnim * Math.PI) * 3.8;
      } else {
        k.group.position.z = k.baseZ;
      }
    });

    // Smooth LED & K87S keyboard RGB fade on sleep / wake
    this.ledGlowCurrent += (this.ledGlowTarget - this.ledGlowCurrent) * Math.min(1, dt * 7);
    if (this.ledGlowLight) {
      this.ledGlowLight.intensity = this.ledGlowCurrent;
    }

    this.kbdLightCurrent += (this.kbdLightTarget - this.kbdLightCurrent) * Math.min(1, dt * 5.5);
    if (this.keyboard) {
      // Gentle living ice-blue wave when awake
      const tSec = performance.now() * 0.001;
      const breath = 0.88 + 0.12 * Math.sin(tSec * 1.4);
      const lvl = this.kbdLightCurrent * breath;
      this.keyboard.plateMat.emissiveIntensity = lvl * 1.45;
      this.keyboard.sideMat.emissiveIntensity = lvl * 2.15;
      this.keyboard.kbdGlow.intensity = lvl * 0.65;
    }

    this.controls.update();
    this.renderer.render(this.scene, this.camera);
    this._updateCallouts();
  }
}
