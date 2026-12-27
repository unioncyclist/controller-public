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

// --- Restrained Natural Indoor Desk Environment Map (realistic brushed metal without studio-flash glare) ---

function createStudioEnvironment(renderer) {
  const pmrem = new THREE.PMREMGenerator(renderer);
  pmrem.compileEquirectangularShader();

  const envScene = new THREE.Scene();
  envScene.background = new THREE.Color(0x141820);

  const addPanel = (color, intensity, w, h, pos, rot) => {
    const mat = new THREE.MeshBasicMaterial({
      color: new THREE.Color(color).multiplyScalar(intensity),
      side: THREE.DoubleSide,
    });
    const mesh = new THREE.Mesh(new THREE.PlaneGeometry(w, h), mat);
    mesh.position.set(...pos);
    mesh.rotation.set(...rot);
    envScene.add(mesh);
  };

  // Natural indoor desk lamp / window overhead soft illumination
  addPanel(0xfff6ea, 1.95, 8.5, 5.0, [0.8, 6.2, 1.8], [Math.PI / 2, 0, 0]);
  // Right warm key window reflection (defines machined knurl facets gently)
  addPanel(0xffeed8, 1.85, 3.6, 5.0, [6.4, 2.7, 3.2], [0, -Math.PI * 0.34, 0]);
  // Left cool ambient room wall fill
  addPanel(0xbcd2f2, 1.15, 4.8, 4.5, [-6.4, 2.5, 2.4], [0, Math.PI * 0.36, 0]);
  // Soft front bounce so top CNC lathe rings stay subtly visible
  addPanel(0xdce6f2, 1.15, 5.5, 1.8, [0.2, 3.0, 6.8], [0.25, Math.PI, 0]);
  // Dark room contrast panels so aluminum retains authentic silver-grey depth
  addPanel(0x080a0f, 1.0, 4.2, 6.0, [3.2, 1.8, 6.2], [0, -Math.PI * 0.85, 0]);
  addPanel(0x080a0f, 1.0, 4.2, 6.0, [-3.4, 1.8, 6.0], [0, Math.PI * 0.85, 0]);
  // Warm walnut desk bounce floor
  addPanel(0x4c3320, 0.55, 14, 14, [0, -3.5, 0], [-Math.PI / 2, 0, 0]);

  const rt = pmrem.fromScene(envScene, 0.03);
  pmrem.dispose();
  return rt.texture;
}

// --- Generate Box-Projected UVs on STL BufferGeometries ---

function applyFdmTriplanarUVs(geometry, diagonalFront = false) {
  const pos = geometry.attributes.position;
  let norm = geometry.attributes.normal;
  if (!norm) {
    geometry.computeVertexNormals();
    norm = geometry.attributes.normal;
  }
  const uvs = new Float32Array(pos.count * 2);

  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i);
    const y = pos.getY(i);
    const z = pos.getZ(i);
    const nx = Math.abs(norm.getX(i));
    const ny = Math.abs(norm.getY(i));
    const nz = Math.abs(norm.getZ(i));

    let u = 0;
    let v = 0;
    if (nz >= nx && nz >= ny) {
      if (diagonalFront) {
        u = (x + y) * 0.045;
        v = (x - y) * 0.045;
      } else {
        u = x * 0.04;
        v = y * 0.065;
      }
    } else if (ny >= nx && ny >= nz) {
      u = x * 0.04;
      v = z * 0.05;
    } else {
      u = z * 0.04;
      v = y * 0.068;
    }
    uvs[i * 2] = u;
    uvs[i * 2 + 1] = v;
  }
  geometry.setAttribute("uv", new THREE.BufferAttribute(uvs, 2));
}

// --- Soft Contact AO Shadow Plane ---

function makeContactShadowTexture() {
  const w = 256;
  const h = 128;
  const c = document.createElement("canvas");
  c.width = w;
  c.height = h;
  const ctx = c.getContext("2d");

  ctx.clearRect(0, 0, w, h);

  const padX = 28;
  const padY = 22;
  ctx.save();
  ctx.filter = "blur(14px)";
  ctx.fillStyle = "rgba(0, 0, 0, 0.72)";
  ctx.beginPath();
  ctx.roundRect(padX, padY, w - padX * 2, h - padY * 2, 14);
  ctx.fill();
  ctx.restore();

  ctx.save();
  ctx.filter = "blur(5px)";
  ctx.fillStyle = "rgba(0, 0, 0, 0.88)";
  ctx.beginPath();
  ctx.roundRect(padX + 8, padY + 6, w - (padX + 8) * 2, h - (padY + 6) * 2, 8);
  ctx.fill();
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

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
    const ridge = Math.sin((y / 8) * Math.PI * 2);
    const fine = Math.sin((y / 3.2) * Math.PI * 2) * 0.28;
    const base = Math.max(0, Math.min(255, Math.round(128 + (ridge + fine) * 38)));
    bCtx.fillStyle = `rgb(${base},${base},${base})`;
    bCtx.fillRect(0, y, size, 1);

    const rv = Math.max(166, Math.min(216, Math.round(190 - ridge * 16)));
    rCtx.fillStyle = `rgb(${rv},${rv},${rv})`;
    rCtx.fillRect(0, y, size, 1);
  }

  for (let i = 0; i < 2200; i++) {
    const x = Math.random() * size;
    const y = Math.random() * size;
    const a = 0.04 + Math.random() * 0.07;
    bCtx.fillStyle = Math.random() > 0.5 ? `rgba(255,255,255,${a})` : `rgba(0,0,0,${a})`;
    bCtx.fillRect(x, y, 1.5, 1.5);
  }

  const bumpMap = new THREE.CanvasTexture(bumpCanvas);
  bumpMap.wrapS = bumpMap.wrapT = THREE.RepeatWrapping;

  const roughnessMap = new THREE.CanvasTexture(roughCanvas);
  roughnessMap.wrapS = roughnessMap.wrapT = THREE.RepeatWrapping;

  return { bumpMap, roughnessMap };
}

// --- True 3D Diamond-Knurled CNC Aluminum Knob Geometry & Anisotropic Top Cap ---

function createDiamondKnurlWallGeometry({
  rValley = 10.08,
  rPeak = 10.78,
  yBottom = 0.4,
  yTop = 16.05,
  nCols = 88,
  nRows = 22,
} = {}) {
  const positions = [];
  const colors = [];

  // Slightly oxidized anodized silver-grey aluminum shading
  const peakCol = [0.76, 0.78, 0.80];
  const valleyCol = [0.23, 0.25, 0.28];
  const rimCol = [0.54, 0.56, 0.59];

  const getVert = (i, j) => {
    const ii = ((i % nCols) + nCols) % nCols;
    const theta = (ii / nCols) * Math.PI * 2;
    const vNorm = j / nRows;
    const y = yBottom + vNorm * (yTop - yBottom);
    const isPeak = (ii + j) % 2 === 0;

    let r = isPeak ? rPeak : rValley;
    let col = isPeak ? peakCol : valleyCol;
    if (j === 0 || j === nRows) {
      r = isPeak ? rPeak - 0.14 : rValley + 0.16;
      col = isPeak ? [0.74, 0.77, 0.80] : rimCol;
    }

    return {
      x: r * Math.sin(theta),
      y,
      z: r * Math.cos(theta),
      col,
    };
  };

  const pushTri = (a, b, c) => {
    positions.push(a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z);
    colors.push(...a.col, ...b.col, ...c.col);
  };

  for (let j = 0; j < nRows; j++) {
    for (let i = 0; i < nCols; i++) {
      const a = getVert(i, j);
      const b = getVert(i + 1, j);
      const c = getVert(i + 1, j + 1);
      const d = getVert(i, j + 1);

      if ((i + j) % 2 === 0) {
        pushTri(a, b, d);
        pushTri(c, d, b);
      } else {
        pushTri(a, b, c);
        pushTri(a, c, d);
      }
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
  geo.computeVertexNormals();
  return geo;
}

function makeLatheCapTextures() {
  const size = 512;
  const cx = size * 0.5;
  const cy = size * 0.5;
  const maxR = size * 0.5;

  const anisoData = new Uint8Array(size * size * 4);
  const normData = new Uint8Array(size * size * 4);
  const roughData = new Uint8Array(size * size * 4);

  const grooveFreq = 46;

  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const dx = (x + 0.5 - cx) / maxR;
      const dy = (y + 0.5 - cy) / maxR;
      const r = Math.hypot(dx, dy);
      const idx = (y * size + x) * 4;

      if (r < 0.002) {
        anisoData[idx] = 128;
        anisoData[idx + 1] = 128;
        anisoData[idx + 2] = 0;
        anisoData[idx + 3] = 255;

        normData[idx] = 128;
        normData[idx + 1] = 128;
        normData[idx + 2] = 255;
        normData[idx + 3] = 255;

        roughData[idx] = roughData[idx + 1] = roughData[idx + 2] = 86;
        roughData[idx + 3] = 255;
        continue;
      }

      const rx = dx / r;
      const ry = dy / r;
      const tx = -ry;
      const ty = rx;
      const centerFade = Math.min(1, r / 0.045);

      anisoData[idx] = Math.round((tx * 0.5 + 0.5) * 255);
      anisoData[idx + 1] = Math.round((ty * 0.5 + 0.5) * 255);
      anisoData[idx + 2] = Math.round(centerFade * 255);
      anisoData[idx + 3] = 255;

      const phase = r * grooveFreq * Math.PI * 2;
      const slope = (Math.cos(phase) * 0.3 + Math.cos(phase * 2.0 + 0.4) * 0.08) * centerFade;
      let nx = -rx * slope;
      let ny = ry * slope;
      let nz = Math.sqrt(Math.max(0.05, 1 - nx * nx - ny * ny));
      const invLen = 1 / Math.hypot(nx, ny, nz);
      nx *= invLen;
      ny *= invLen;
      nz *= invLen;

      normData[idx] = Math.round((nx * 0.5 + 0.5) * 255);
      normData[idx + 1] = Math.round((ny * 0.5 + 0.5) * 255);
      normData[idx + 2] = Math.round((nz * 0.5 + 0.5) * 255);
      normData[idx + 3] = 255;

      // Slightly oxidized satin anodized aluminum roughness (0.37..0.49)
      const ringNoise = Math.sin(r * 190) * 9 + Math.sin(r * 430) * 5;
      const microNoise = ((Math.sin(x * 12.9898 + y * 78.233) * 43758.5453) % 1) * 10;
      const rv = Math.max(94, Math.min(128, Math.round(110 + ringNoise + microNoise)));
      roughData[idx] = roughData[idx + 1] = roughData[idx + 2] = rv;
      roughData[idx + 3] = 255;
    }
  }

  const colC = document.createElement("canvas");
  colC.width = size;
  colC.height = size;
  const colCtx = colC.getContext("2d");
  colCtx.fillStyle = "#aeb4ba";
  colCtx.fillRect(0, 0, size, size);
  for (let r = 2; r < maxR; r += 2.6) {
    const shade = Math.sin(r * 1.6) > 0 ? "rgba(255,255,255,0.075)" : "rgba(42,48,56,0.11)";
    colCtx.strokeStyle = shade;
    colCtx.lineWidth = 1.2;
    colCtx.beginPath();
    colCtx.arc(cx, cy, r, 0, Math.PI * 2);
    colCtx.stroke();
  }
  const colorMap = new THREE.CanvasTexture(colC);
  colorMap.colorSpace = THREE.SRGBColorSpace;
  colorMap.anisotropy = 4;

  const anisotropyMap = new THREE.DataTexture(anisoData, size, size, THREE.RGBAFormat);
  anisotropyMap.colorSpace = THREE.NoColorSpace;
  anisotropyMap.needsUpdate = true;

  const normalMap = new THREE.DataTexture(normData, size, size, THREE.RGBAFormat);
  normalMap.colorSpace = THREE.NoColorSpace;
  normalMap.needsUpdate = true;

  const roughnessMap = new THREE.DataTexture(roughData, size, size, THREE.RGBAFormat);
  roughnessMap.colorSpace = THREE.NoColorSpace;
  roughnessMap.needsUpdate = true;

  return { colorMap, anisotropyMap, normalMap, roughnessMap };
}

// --- Sculpted Matte PBT Spherical Keycap Geometry (Monitoring Panel Side Keys) ---

function createSculptedKeycapGeometry() {
  const nAngle = 64;
  const sideStacks = 10;
  const shoulderStacks = 5;
  const dishRings = 5;

  const evalSuperellipse = (angle, hw, power) => {
    const ca = Math.cos(angle);
    const sa = Math.sin(angle);
    const sx = Math.sign(ca) * Math.pow(Math.abs(ca), 2 / power);
    const sy = Math.sign(sa) * Math.pow(Math.abs(sa), 2 / power);
    return [sx * hw, sy * hw];
  };

  const rings = [];

  for (let s = 0; s <= sideStacks; s++) {
    const t = s / sideStacks;
    const z = t * 7.8;
    const hw = 9.05 - 1.35 * Math.pow(t, 1.25);
    const power = 4.2 - 0.7 * t;
    rings.push({ z, hw, power });
  }

  for (let s = 1; s <= shoulderStacks; s++) {
    const u = s / shoulderStacks;
    const a = u * (Math.PI * 0.5);
    const z = 7.8 + Math.sin(a) * 1.55;
    const hw = 7.7 - (1 - Math.cos(a)) * 1.05;
    const power = 3.5 - 0.55 * u;
    rings.push({ z, hw, power });
  }

  for (let s = 1; s <= dishRings; s++) {
    const u = s / dishRings;
    const rho = 1 - u;
    const hw = 6.65 * rho;
    const z = 9.35 - 0.52 * (1 - rho * rho);
    const power = 2.95 - 0.95 * u;
    rings.push({ z, hw, power });
  }

  const positions = [];
  const uvs = [];
  const indices = [];

  const ringCount = rings.length;
  const cols = nAngle + 1;

  for (let r = 0; r < ringCount; r++) {
    const { z, hw, power } = rings[r];
    for (let c = 0; c <= nAngle; c++) {
      const ang = (c / nAngle) * Math.PI * 2;
      const [x, y] = hw < 0.001 ? [0, 0] : evalSuperellipse(ang, hw, power);
      positions.push(x, y, z);
      uvs.push(0.5 + x / 16.0, 0.5 + y / 16.0);
    }
  }

  for (let r = 0; r < ringCount - 1; r++) {
    for (let c = 0; c < nAngle; c++) {
      const a = r * cols + c;
      const b = r * cols + (c + 1);
      const d = (r + 1) * cols + c;
      const e = (r + 1) * cols + (c + 1);
      indices.push(a, b, e);
      indices.push(a, e, d);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
  geo.setAttribute("uv", new THREE.Float32BufferAttribute(uvs, 2));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

function makeMattePbtMicroTextures() {
  const size = 256;
  const roughC = document.createElement("canvas");
  roughC.width = size;
  roughC.height = size;
  const rCtx = roughC.getContext("2d");

  const bumpC = document.createElement("canvas");
  bumpC.width = size;
  bumpC.height = size;
  const bCtx = bumpC.getContext("2d");

  const rImg = rCtx.createImageData(size, size);
  const bImg = bCtx.createImageData(size, size);

  for (let i = 0; i < size * size; i++) {
    const n = Math.random();
    const rv = Math.round(234 + n * 18); // 0.92 .. 0.99 ultra-matte PBT
    const bv = Math.round(108 + n * 40);
    const k = i * 4;
    rImg.data[k] = rImg.data[k + 1] = rImg.data[k + 2] = rv;
    rImg.data[k + 3] = 255;
    bImg.data[k] = bImg.data[k + 1] = bImg.data[k + 2] = bv;
    bImg.data[k + 3] = 255;
  }
  rCtx.putImageData(rImg, 0, 0);
  bCtx.putImageData(bImg, 0, 0);

  const roughnessMap = new THREE.CanvasTexture(roughC);
  roughnessMap.wrapS = roughnessMap.wrapT = THREE.RepeatWrapping;
  roughnessMap.repeat.set(3, 3);

  const bumpMap = new THREE.CanvasTexture(bumpC);
  bumpMap.wrapS = bumpMap.wrapT = THREE.RepeatWrapping;
  bumpMap.repeat.set(3, 3);

  return { roughnessMap, bumpMap };
}

// Matte white PBT keycap texture with crisp minimalist geometric icon matching the Fluent control deck
function makeKeycapIconTexture(kind) {
  const size = 512;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");

  // Clean brighter matte off-white PBT base
  const bg = ctx.createRadialGradient(size * 0.5, size * 0.48, 24, size * 0.5, size * 0.5, size * 0.62);
  bg.addColorStop(0, "#d4dadb");
  bg.addColorStop(0.6, "#cad2d3");
  bg.addColorStop(1, "#b4bec0");
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, size, size);

  // Subtle matte PBT sandblasted micro-grain
  ctx.fillStyle = "rgba(60, 70, 74, 0.032)";
  for (let i = 0; i < 3000; i++) {
    ctx.fillRect(Math.random() * size, Math.random() * size, 2, 2);
  }

  // Draw crisp centered vector icon matching the 24x24 Fluent SVG icons in the UI
  ctx.save();
  ctx.translate(size * 0.5, size * 0.5);
  const scale = 12.0; // crisp, readable icon proportions even on compact windows
  ctx.scale(scale, scale);
  ctx.translate(-12, -12);
  ctx.lineCap = "round";
  ctx.lineJoin = "round";
  ctx.lineWidth = 2.45;

  if (kind === "power") {
    // Power icon (matching Top Key: 立即息屏)
    ctx.strokeStyle = "#bf3d48";
    ctx.beginPath();
    ctx.arc(12, 13, 8.2, -Math.PI * 0.28, Math.PI * 1.28, false);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(12, 2.8);
    ctx.lineTo(12, 12.2);
    ctx.stroke();
  } else if (kind === "radar") {
    // Presence radar waves icon (matching Mid Key: 无人自动息屏)
    ctx.strokeStyle = "#1d63a8";
    ctx.fillStyle = "#1d63a8";
    ctx.beginPath();
    ctx.arc(12, 12, 9.4, -Math.PI * 0.5, 0, false);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(12, 12, 5.6, -Math.PI * 0.5, 0, false);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(12, 12, 9.4, Math.PI * 0.5, Math.PI, false);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(12, 12, 2.1, 0, Math.PI * 2);
    ctx.fill();
  } else if (kind === "swap") {
    // Bidirectional swap/cycle icon (matching Bot Key: 功耗 / 占用率)
    ctx.strokeStyle = "#c47a16";
    // Top right-pointing cycle arrow
    ctx.beginPath();
    ctx.moveTo(3.5, 10.8);
    ctx.lineTo(3.5, 9.2);
    ctx.arcTo(3.5, 5.2, 7.5, 5.2, 4.0);
    ctx.lineTo(20.2, 5.2);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(16.6, 1.8);
    ctx.lineTo(20.4, 5.2);
    ctx.lineTo(16.6, 8.6);
    ctx.stroke();
    // Bottom left-pointing cycle arrow
    ctx.beginPath();
    ctx.moveTo(20.5, 13.2);
    ctx.lineTo(20.5, 14.8);
    ctx.arcTo(20.5, 18.8, 16.5, 18.8, 4.0);
    ctx.lineTo(3.8, 18.8);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(7.4, 15.4);
    ctx.lineTo(3.6, 18.8);
    ctx.lineTo(7.4, 22.2);
    ctx.stroke();
  }
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}

// Single bold pure-white 3D curved-arrow projection texture hovering above a rotating knob (CW default; scale.x=-1 for CCW)
function makeKnobRotateArrowTexture() {
  const size = 512;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");
  const cx = size * 0.5;
  const cy = size * 0.5;
  const rad = size * 0.34;

  ctx.clearRect(0, 0, size, size);

  // Single sweeping ~235 deg clockwise arc arrow in crisp pure white (no blue)
  const startAng = -Math.PI * 1.08;
  const endAng = Math.PI * 0.22;

  ctx.save();
  // Subtle neutral dark shadow halo so pure white stands out crisply against both dark casing & silver metal
  ctx.shadowColor = "rgba(0, 0, 0, 0.55)";
  ctx.shadowBlur = 18;
  ctx.strokeStyle = "#ffffff";
  ctx.lineWidth = 44;
  ctx.lineCap = "round";
  ctx.beginPath();
  ctx.arc(cx, cy, rad, startAng, endAng, false);
  ctx.stroke();

  // Bold pure-white arrowhead aligned cleanly tangent to the arc tip in clockwise direction
  const tipX = cx + Math.cos(endAng + 0.08) * rad;
  const tipY = cy + Math.sin(endAng + 0.08) * rad;
  const tangent = endAng + Math.PI * 0.5;
  ctx.translate(tipX, tipY);
  ctx.rotate(tangent);

  ctx.fillStyle = "#ffffff";
  ctx.beginPath();
  ctx.moveTo(58, 0);
  ctx.lineTo(-34, -48);
  ctx.lineTo(-14, 0);
  ctx.lineTo(-34, 48);
  ctx.closePath();
  ctx.fill();
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  return tex;
}

// Bold pure-white circular press ripple texture for knobs
function makeKnobPressRingTexture() {
  const size = 256;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");
  const cx = size * 0.5;
  const cy = size * 0.5;

  ctx.clearRect(0, 0, size, size);
  ctx.save();
  ctx.shadowColor = "rgba(0, 0, 0, 0.52)";
  ctx.shadowBlur = 14;
  ctx.strokeStyle = "#ffffff";
  ctx.lineWidth = 22;
  ctx.beginPath();
  ctx.arc(cx, cy, size * 0.35, 0, Math.PI * 2);
  ctx.stroke();
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// Bold pure-white rounded-square press ripple texture matching the 3 white sculpted keycaps
function makeKeyPressRingTexture() {
  const size = 256;
  const c = document.createElement("canvas");
  c.width = size;
  c.height = size;
  const ctx = c.getContext("2d");

  ctx.clearRect(0, 0, size, size);
  ctx.save();
  ctx.shadowColor = "rgba(0, 0, 0, 0.52)";
  ctx.shadowBlur = 14;
  ctx.strokeStyle = "#ffffff";
  ctx.lineWidth = 22;
  const pad = 38;
  ctx.beginPath();
  ctx.roundRect(pad, pad, size - pad * 2, size - pad * 2, 46);
  ctx.stroke();
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// --- Rounded Pill/Stadium Shape Helper for LDR Photoresistor & Aperture (Photo 4!) ---

function createRoundedPillShape(w, h, r) {
  const hw = w * 0.5;
  const hh = h * 0.5;
  const rad = Math.min(r, hw, hh);
  const shape = new THREE.Shape();
  shape.moveTo(-hw + rad, -hh);
  shape.lineTo(hw - rad, -hh);
  shape.absarc(hw - rad, -hh + rad, rad, -Math.PI * 0.5, 0, false);
  shape.lineTo(hw, hh - rad);
  shape.absarc(hw - rad, hh - rad, rad, 0, Math.PI * 0.5, false);
  shape.lineTo(-hw + rad, hh);
  shape.absarc(-hw + rad, hh - rad, rad, Math.PI * 0.5, Math.PI, false);
  shape.lineTo(-hw, -hh + rad);
  shape.absarc(-hw + rad, -hh + rad, rad, Math.PI, Math.PI * 1.5, false);
  shape.closePath();
  return shape;
}

function createLdrAssembly() {
  const group = new THREE.Group();

  // Dark rounded-pill aperture collar sitting cleanly inside the STL cutout
  const collarShape = createRoundedPillShape(4.8, 6.2, 2.35);
  const collarGeo = new THREE.ExtrudeGeometry(collarShape, {
    depth: 1.2,
    bevelEnabled: true,
    bevelSegments: 3,
    bevelSize: 0.18,
    bevelThickness: 0.18,
  });
  const collarMat = new THREE.MeshStandardMaterial({
    color: 0x111317,
    roughness: 0.82,
    metalness: 0.08,
  });
  const collar = new THREE.Mesh(collarGeo, collarMat);
  collar.position.z = -0.35;
  group.add(collar);

  // Inner rounded stadium-shaped CdS photoresistor body (5528 LDR) with curved epoxy lens bevel
  const bodyW = 3.85;
  const bodyH = 4.95;
  const ldrShape = createRoundedPillShape(bodyW, bodyH, 1.85);
  const ldrGeo = new THREE.ExtrudeGeometry(ldrShape, {
    depth: 1.0,
    bevelEnabled: true,
    bevelSegments: 4,
    bevelSize: 0.28,
    bevelThickness: 0.32,
  });
  // Map planar UVs cleanly over the rounded pill face
  const pos = ldrGeo.attributes.position;
  const uv = ldrGeo.attributes.uv;
  for (let i = 0; i < pos.count; i++) {
    uv.setXY(i, 0.5 + pos.getX(i) / (bodyW + 0.56), 0.5 + pos.getY(i) / (bodyH + 0.56));
  }
  uv.needsUpdate = true;

  const ldrMat = new THREE.MeshStandardMaterial({
    map: makeLdrTexture(),
    roughness: 0.26,
    metalness: 0.18,
    envMapIntensity: 0.55,
  });
  const ldrBody = new THREE.Mesh(ldrGeo, ldrMat);
  ldrBody.position.z = 0.05;
  group.add(ldrBody);

  return { group, hitMesh: ldrBody };
}

function makeLdrTexture() {
  const w = 160;
  const h = 200;
  const c = document.createElement("canvas");
  c.width = w;
  c.height = h;
  const ctx = c.getContext("2d");

  ctx.fillStyle = "#524c44";
  ctx.fillRect(0, 0, w, h);

  // Rounded pill ceramic face with subtle metallic rim matching Photo 4
  const pad = 12;
  const pillR = (w - pad * 2) * 0.48;
  ctx.save();
  ctx.beginPath();
  ctx.roundRect(pad, pad, w - pad * 2, h - pad * 2, pillR);
  ctx.fillStyle = "#ded8cc";
  ctx.fill();
  ctx.lineWidth = 7;
  ctx.strokeStyle = "#91897d";
  ctx.stroke();
  ctx.clip();

  // Crisp CdS reddish-brown serpentine track inside the rounded pill
  ctx.strokeStyle = "#583926";
  ctx.lineWidth = 6.5;
  ctx.lineCap = "round";
  ctx.lineJoin = "round";
  ctx.beginPath();
  let y = 38;
  ctx.moveTo(34, y);
  for (let i = 0; i < 6; i++) {
    ctx.lineTo(i % 2 === 0 ? w - 34 : 34, y);
    y += 20;
    ctx.lineTo(i % 2 === 0 ? w - 34 : 34, y);
  }
  ctx.stroke();
  ctx.restore();

  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// Warm honey-walnut desk wood texture matching hardware-demo.jpg
function makeWoodDeskTexture() {
  const w = 512;
  const h = 512;
  const c = document.createElement("canvas");
  c.width = w;
  c.height = h;
  const ctx = c.getContext("2d");

  ctx.fillStyle = "#62432c";
  ctx.fillRect(0, 0, w, h);

  for (let y = 0; y < h; y++) {
    const wave =
      Math.sin(y * 0.036) * 12 +
      Math.sin(y * 0.11) * 5 +
      Math.sin(y * 0.28) * 2.5 +
      (Math.random() - 0.5) * 3;
    const r = Math.max(58, Math.min(148, Math.round(102 + wave)));
    const g = Math.max(40, Math.min(104, Math.round(69 + wave * 0.72)));
    const b = Math.max(25, Math.min(68, Math.round(44 + wave * 0.48)));
    ctx.fillStyle = `rgb(${r},${g},${b})`;
    ctx.fillRect(0, y, w, 1);
  }

  for (let i = 0; i < 85; i++) {
    const y = Math.random() * h;
    ctx.fillStyle = `rgba(32, 19, 10, ${0.07 + Math.random() * 0.13})`;
    ctx.fillRect(0, y, w, 1 + Math.random() * 2.2);
  }

  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  tex.repeat.set(3.5, 2.2);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

// =========================================================================
// Realistic Sculpted 87-Key ANSI TKL MCHOSE K87S Mechanical Keyboard
// =========================================================================

/**
 * Exact analytical rounded-rectangle perimeter sampling (constant corner radius on both 1u and 6.25u Spacebar!).
 */
function sampleRoundedRect(nPerCorner, hw, hd, rad) {
  const r = Math.min(rad, hw * 0.48, hd * 0.48);
  const cx = hw - r;
  const cz = hd - r;
  const pts = [];
  // 4 corners in CCW order looking from +Y down (angle in XZ: +X right, +Z front)
  const corners = [
    { ox: cx, oz: cz, a0: 0, a1: Math.PI * 0.5 },
    { ox: -cx, oz: cz, a0: Math.PI * 0.5, a1: Math.PI },
    { ox: -cx, oz: -cz, a0: Math.PI, a1: Math.PI * 1.5 },
    { ox: cx, oz: -cz, a0: Math.PI * 1.5, a1: Math.PI * 2 },
  ];
  for (const c of corners) {
    for (let i = 0; i <= nPerCorner; i++) {
      const a = c.a0 + (c.a1 - c.a0) * (i / nPerCorner);
      pts.push([c.ox + Math.cos(a) * r, c.oz + Math.sin(a) * r]);
    }
  }
  return pts;
}

/**
 * Realistic sculpted Cherry/OEM tapered keycap mesh with exact aspect-preserving rounded corners,
 * wide skirt filling ~93% of 1u pitch, smooth shoulder bevel, and concave dish (convex on Spacebar).
 */
function createCherryKeycapGeometry(wBase, dBase, height, topTiltRad, isSpacebar = false) {
  const nPerCorner = 4; // 20 perimeter points cleanly distributed around the 4 rounded corners
  const wTop = Math.max(0.05, wBase - 0.042);
  const dTop = Math.max(0.05, dBase - 0.044);

  const stacks = [
    { hw: wBase * 0.5, hd: dBase * 0.5, y: 0.0, r: 0.015 },
    { hw: (wBase * 0.62 + wTop * 0.38) * 0.5, hd: (dBase * 0.62 + dTop * 0.38) * 0.5, y: height * 0.48, r: 0.017 },
    { hw: (wBase * 0.12 + wTop * 0.88) * 0.5, hd: (dBase * 0.12 + dTop * 0.88) * 0.5, y: height * 0.89, r: 0.02 },
    { hw: wTop * 0.5, hd: dTop * 0.5, y: height, r: 0.022 },
    { hw: wTop * 0.24, hd: dTop * 0.24, y: height + (isSpacebar ? 0.01 : -0.008), r: 0.012 },
    { hw: 0.0005, hd: 0.0005, y: height + (isSpacebar ? 0.013 : -0.011), r: 0.0002 },
  ];

  const rings = stacks.map((st) => sampleRoundedRect(nPerCorner, st.hw, st.hd, st.r));
  const ringLen = rings[0].length;
  const positions = [];
  const indices = [];

  for (let s = 0; s < stacks.length; s++) {
    const st = stacks[s];
    const tiltWeight = Math.min(1, st.y / Math.max(0.001, height));
    const ring = rings[s];
    for (let c = 0; c < ringLen; c++) {
      const [x, z] = ring[c];
      const y = st.y + z * Math.sin(topTiltRad) * tiltWeight;
      const zOff = z - tiltWeight * 0.007;
      positions.push(x, y, zOff);
    }
  }

  for (let s = 0; s < stacks.length - 1; s++) {
    for (let c = 0; c < ringLen; c++) {
      const cNext = (c + 1) % ringLen;
      const a = s * ringLen + c;
      const b = s * ringLen + cNext;
      const d = (s + 1) * ringLen + c;
      const e = (s + 1) * ringLen + cNext;
      indices.push(a, d, e);
      indices.push(a, e, b);
    }
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

/**
 * Builds a single continuous CNC-style sloped keyboard outer housing with:
 * - 4 smooth rounded vertical corners perpendicular to the horizontal desk (radius = cornerR)
 * - Crisp 45 deg top-to-side chamfer bevel wrapping seamlessly around the entire upper perimeter
 * - Subtle bottom desk micro-bevel + flat base resting squarely at y = 0
 * Each band uses split edge rings so the chamfer creases stay razor-sharp while vertical corners stay silky smooth!
 */
function createRoundedChamferedCaseGeometry({
  caseW,
  caseD,
  frontBaseH,
  backBaseH,
  rimH,
  cornerR = 0.088,
  chamfer = 0.024,
  bottomBevel = 0.014,
}) {
  const nPerCorner = 8; // 36 smooth vertices per perimeter loop
  const slopeAngle = Math.atan2(backBaseH - frontBaseH, caseD);
  const cosS = Math.cos(slopeAngle);
  const sinS = Math.sin(slopeAngle);
  const yMid = (frontBaseH + backBaseH) * 0.5;
  const zShift = rimH * sinS; // aligns vertical wall directly below the tilted top-bezel crest

  const botPts = sampleRoundedRect(nPerCorner, caseW * 0.5 - bottomBevel, caseD * 0.5 - bottomBevel, cornerR - bottomBevel);
  const outerPts = sampleRoundedRect(nPerCorner, caseW * 0.5, caseD * 0.5, cornerR);
  const crestPts = sampleRoundedRect(nPerCorner, caseW * 0.5 - chamfer, caseD * 0.5 - chamfer, cornerR - chamfer);
  const N = outerPts.length;

  const ring0 = botPts.map(([x, z]) => [x, 0.0, z + zShift]);
  const ring1 = outerPts.map(([x, z]) => [x, bottomBevel, z + zShift]);
  const ring2 = outerPts.map(([x, z]) => [x, yMid + (rimH - chamfer) * cosS - z * sinS, z + zShift]);
  const ring3 = crestPts.map(([x, z]) => [x, yMid + rimH * cosS - z * sinS, z * cosS + zShift]);

  const positions = [];
  const indices = [];

  // Helper: add one smooth-around / sharp-creased loft band between lower ring A and upper ring B
  const addBand = (ringA, ringB) => {
    const baseIdx = positions.length / 3;
    for (let i = 0; i < N; i++) {
      positions.push(ringA[i][0], ringA[i][1], ringA[i][2]);
    }
    for (let i = 0; i < N; i++) {
      positions.push(ringB[i][0], ringB[i][1], ringB[i][2]);
    }
    for (let i = 0; i < N; i++) {
      const iNext = (i + 1) % N;
      const a = baseIdx + i;
      const b = baseIdx + iNext;
      const d = baseIdx + N + i;
      const e = baseIdx + N + iNext;
      indices.push(a, d, e);
      indices.push(a, e, b);
    }
  };

  addBand(ring0, ring1); // bottom micro-bevel
  addBand(ring1, ring2); // strictly vertical outer side walls + 4 smooth rounded vertical corners
  addBand(ring2, ring3); // crisp 45 deg top-to-side chamfer all around the perimeter!

  // Flat underside cap at y = 0
  const botCenterIdx = positions.length / 3;
  positions.push(0, 0, zShift);
  const botRingBase = positions.length / 3;
  for (let i = 0; i < N; i++) {
    positions.push(ring0[i][0], 0, ring0[i][2]);
  }
  for (let i = 0; i < N; i++) {
    const iNext = (i + 1) % N;
    indices.push(botCenterIdx, botRingBase + i, botRingBase + iNext);
  }

  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
  geo.setIndex(indices);
  geo.computeVertexNormals();
  return geo;
}

function buildK87SKeyboard(shadowTex) {
  const group = new THREE.Group();

  // True-to-life 1:1 ANSI 87-Key TKL Scale (U = 0.184 -> 18.4 mm switch pitch matching panel's 18 mm keycaps!)
  const U = 0.184;
  const navGap = 0.34;
  const fRowGap = 0.32;
  const gridW = (15.0 + navGap + 3.0) * U; // 18.34u = 3.375
  const gridD = (6.0 + fRowGap) * U; // 6.32u = 1.163
  const wallX = 0.092;
  const wallZ = 0.092;
  const caseW = gridW + wallX * 2; // ~3.56
  const caseD = gridD + wallZ * 2; // ~1.35
  const frontBaseH = 0.098;
  const backBaseH = 0.188;
  const rimH = 0.042;
  const cornerR = 0.088; // smooth rounded vertical corners on all 4 corners!
  const chamfer = 0.024; // crisp 45 deg top-to-side chamfer all around upper rim!
  const slopeAngle = Math.atan2(backBaseH - frontBaseH, caseD);

  // Grounded contact shadow on desk mat
  const kbdAo = new THREE.Mesh(
    new THREE.PlaneGeometry(caseW + 0.24, caseD + 0.22),
    new THREE.MeshBasicMaterial({
      map: shadowTex,
      transparent: true,
      opacity: 0.72,
      depthWrite: false,
    })
  );
  kbdAo.rotation.x = -Math.PI / 2;
  kbdAo.position.y = 0.001;
  group.add(kbdAo);

  const caseMat = new THREE.MeshStandardMaterial({
    color: 0x1d2129,
    roughness: 0.54,
    metalness: 0.26,
    envMapIntensity: 0.62,
  });
  const bezelMat = new THREE.MeshStandardMaterial({
    color: 0x20252e,
    roughness: 0.52,
    metalness: 0.26,
    envMapIntensity: 0.6,
  });

  // 1. Unified sloped outer shell with 4 rounded vertical corners + continuous 45 deg top chamfer
  const outerShellGeo = createRoundedChamferedCaseGeometry({
    caseW,
    caseD,
    frontBaseH,
    backBaseH,
    rimH,
    cornerR,
    chamfer,
  });
  const chassis = new THREE.Mesh(outerShellGeo, caseMat);
  chassis.castShadow = true;
  chassis.receiveShadow = true;
  group.add(chassis);

  // 2. Tilted keycap & top-bezel deck aligned precisely to the sloped housing
  const deck = new THREE.Group();
  deck.position.set(0, (frontBaseH + backBaseH) * 0.5, 0);
  deck.rotation.x = slopeAngle;
  group.add(deck);

  // Flat top bezel frame spanning seamlessly from the chamfer crest inward to the exact key-well opening
  const topFrameShape = createRoundedPillShape(caseW - chamfer * 2, caseD - chamfer * 2, cornerR - chamfer);
  const wellHole = new THREE.Path();
  const hw = gridW * 0.5;
  const hd = gridD * 0.5;
  wellHole.moveTo(-hw, -hd);
  wellHole.lineTo(hw, -hd);
  wellHole.lineTo(hw, hd);
  wellHole.lineTo(-hw, hd);
  wellHole.closePath();
  topFrameShape.holes.push(wellHole);

  const topFrameGeo = new THREE.ShapeGeometry(topFrameShape, 12);
  topFrameGeo.rotateX(-Math.PI / 2);
  const topFrameMesh = new THREE.Mesh(topFrameGeo, bezelMat);
  topFrameMesh.position.y = rimH;
  topFrameMesh.receiveShadow = true;
  deck.add(topFrameMesh);

  // Solid dark inner recess floor & 4 inner well vertical walls (prevents any light leak inside the case)
  const wellFloor = new THREE.Mesh(new THREE.BoxGeometry(gridW + 0.04, 0.012, gridD + 0.04), caseMat);
  wellFloor.position.y = 0.002;
  deck.add(wellFloor);

  const innerWallMat = caseMat;
  const addInnerWall = (w, d, cx, cz) => {
    const m = new THREE.Mesh(new THREE.BoxGeometry(w, rimH, d), innerWallMat);
    m.position.set(cx, rimH * 0.5, cz);
    deck.add(m);
  };
  addInnerWall(gridW + 0.016, 0.012, 0, -hd - 0.006);
  addInnerWall(gridW + 0.016, 0.012, 0, hd + 0.006);
  addInnerWall(0.012, gridD + 0.016, -hw - 0.006, 0);
  addInnerWall(0.012, gridD + 0.016, hw + 0.006, 0);

  // Luminous ice-blue switch-plate wells (visible cleanly through key gaps from elevated angles; hidden naturally behind the bezel at low grazing angles!)
  const plateMat = new THREE.MeshStandardMaterial({
    color: 0x0b1522,
    emissive: 0x2ecfff,
    emissiveIntensity: 3.1,
    roughness: 0.35,
    metalness: 0.05,
  });

  const x0 = -gridW * 0.5;
  const z0 = -gridD * 0.5;
  const uCenter = (uStart, uSpan) => x0 + (uStart + uSpan * 0.5) * U;
  const rCenter = (rStart, rSpan) => z0 + (rStart + rSpan * 0.5) * U;

  const addGlowWell = (uStart, uSpan, rStart, rSpan) => {
    const m = new THREE.Mesh(
      new THREE.BoxGeometry(uSpan * U - 0.006, 0.008, rSpan * U - 0.006),
      plateMat
    );
    m.position.set(uCenter(uStart, uSpan), 0.014, rCenter(rStart, rSpan));
    deck.add(m);
  };
  // F-row wells
  addGlowWell(0, 1.0, 0, 1.0);
  addGlowWell(2.0, 4.0, 0, 1.0);
  addGlowWell(6.5, 4.0, 0, 1.0);
  addGlowWell(11.0, 4.0, 0, 1.0);
  addGlowWell(15.0 + navGap, 3.0, 0, 1.0);
  // Main 15u x 5-row well
  addGlowWell(0, 15.0, 1.0 + fRowGap, 5.0);
  // 3x2 Nav well
  addGlowWell(15.0 + navGap, 3.0, 1.0 + fRowGap, 2.0);
  // Inverted-T Arrow wells
  addGlowWell(15.0 + navGap + 1.0, 1.0, 4.0 + fRowGap, 1.0);
  addGlowWell(15.0 + navGap, 3.0, 5.0 + fRowGap, 1.0);

  // Internal cluster dividers & blockers flush with top bezel height (rimH)
  const addBezelBox = (w, d, cx, cz, h = rimH) => {
    const m = new THREE.Mesh(new THREE.BoxGeometry(w, h, d), bezelMat);
    m.position.set(cx, h * 0.5, cz);
    m.castShadow = true;
    m.receiveShadow = true;
    deck.add(m);
    return m;
  };
  // F-row blockers (Esc|F1, F4|F5, F8|F9)
  addBezelBox(1.0 * U - 0.008, 1.0 * U, uCenter(1.0, 1.0), rCenter(0, 1.0));
  addBezelBox(0.5 * U - 0.008, 1.0 * U, uCenter(6.0, 0.5), rCenter(0, 1.0));
  addBezelBox(0.5 * U - 0.008, 1.0 * U, uCenter(10.5, 0.5), rCenter(0, 1.0));
  // Horizontal F-row divider & vertical Main/Nav divider
  addBezelBox(gridW, fRowGap * U - 0.008, 0, rCenter(1.0, fRowGap));
  addBezelBox(navGap * U - 0.008, gridD, uCenter(15.0, navGap), 0);
  // Row 3 solid bezel panel above Arrow keys + Row 4 blockers flanking Up Arrow
  addBezelBox(3.0 * U, 1.0 * U - 0.006, uCenter(15.0 + navGap, 3.0), rCenter(3.0 + fRowGap, 1.0));
  addBezelBox(1.0 * U - 0.008, 1.0 * U - 0.006, uCenter(15.0 + navGap, 1.0), rCenter(4.0 + fRowGap, 1.0));
  addBezelBox(1.0 * U - 0.008, 1.0 * U - 0.006, uCenter(15.0 + navGap + 2.0, 1.0), rCenter(4.0 + fRowGap, 1.0));

  // K87S Signature Ice-Blue RGB Lightbars (above arrows + sleek left/right side flank diffusers)
  const sideMat = new THREE.MeshStandardMaterial({
    color: 0x1a2634,
    emissive: 0x26d8ff,
    emissiveIntensity: 2.1,
    roughness: 0.25,
  });
  const arrowBar = new THREE.Mesh(new THREE.BoxGeometry(1.75 * U, 0.008, 0.024), sideMat);
  arrowBar.position.set(uCenter(15.0 + navGap, 3.0), rimH + 0.003, rCenter(3.0 + fRowGap, 1.0));
  deck.add(arrowBar);

  const sideStripGeo = new THREE.BoxGeometry(0.012, 0.022, caseD * 0.62);
  const leftStrip = new THREE.Mesh(sideStripGeo, sideMat);
  leftStrip.position.set(-caseW * 0.5 - 0.002, (frontBaseH + backBaseH) * 0.42, 0.04);
  leftStrip.rotation.x = slopeAngle * 0.5;
  const rightStrip = new THREE.Mesh(sideStripGeo, sideMat);
  rightStrip.position.set(caseW * 0.5 + 0.002, (frontBaseH + backBaseH) * 0.42, 0.04);
  rightStrip.rotation.x = slopeAngle * 0.5;
  group.add(leftStrip, rightStrip);

  // Pure matte PBT Keycap Materials (zero painted blue rim on keycap skirts!)
  const alphaMat = new THREE.MeshStandardMaterial({
    color: 0x343a46,
    roughness: 0.88,
    metalness: 0.0,
    envMapIntensity: 0.14,
  });
  const modMat = new THREE.MeshStandardMaterial({
    color: 0x242934,
    roughness: 0.9,
    metalness: 0.0,
    envMapIntensity: 0.12,
  });
  const accentMat = new THREE.MeshStandardMaterial({
    color: 0x1d5b9e,
    roughness: 0.86,
    metalness: 0.0,
    envMapIntensity: 0.16,
  });

  // Cherry/OEM Row Heights rising cleanly above the 0.042 top bezel
  const rowProfiles = [
    { z: rCenter(0, 1.0), h: 0.098, tilt: 0.09 },
    { z: rCenter(1.0 + fRowGap, 1.0), h: 0.094, tilt: 0.08 },
    { z: rCenter(2.0 + fRowGap, 1.0), h: 0.084, tilt: 0.02 },
    { z: rCenter(3.0 + fRowGap, 1.0), h: 0.080, tilt: -0.02 },
    { z: rCenter(4.0 + fRowGap, 1.0), h: 0.086, tilt: -0.06 },
    { z: rCenter(5.0 + fRowGap, 1.0), h: 0.088, tilt: -0.05 },
  ];

  const capGeoCache = new Map();
  const getCapGeo = (widthU, rowIdx, isSpacebar = false) => {
    const key = `${widthU.toFixed(2)}_${rowIdx}_${isSpacebar ? 1 : 0}`;
    if (!capGeoCache.has(key)) {
      const rp = rowProfiles[rowIdx];
      capGeoCache.set(
        key,
        createCherryKeycapGeometry(widthU * U - 0.022, U - 0.022, rp.h, rp.tilt, isSpacebar)
      );
    }
    return capGeoCache.get(key);
  };

  const addRowKeys = (rowIdx, specs) => {
    const rp = rowProfiles[rowIdx];
    let cursorU = 0;
    for (const sp of specs) {
      if (sp.gap) {
        cursorU += sp.gap;
        continue;
      }
      const wU = sp.w || 1.0;
      const cx = uCenter(cursorU, wU);
      const mat = sp.kind === "accent" ? accentMat : sp.kind === "mod" ? modMat : alphaMat;
      const mesh = new THREE.Mesh(getCapGeo(wU, rowIdx, Boolean(sp.space)), mat);
      // Keycap skirt sits flush inside the well (y = 0.018, just above the 0.018 switch plate top)
      // -> from low angles, the 0.042 front bezel cleanly conceals the plate so ZERO blue band shows on the keycap rim!
      // -> from higher/normal angles, the bright ice-blue switch plate shines cleanly through every 2.2 mm gap!
      mesh.position.set(cx, 0.018, rp.z);
      mesh.castShadow = true;
      mesh.receiveShadow = true;
      deck.add(mesh);
      cursorU += wU;
    }
  };

  // Row 0: Esc + F1-F4 + F5-F8 + F9-F12 + PrtSc/ScrLk/Pause
  addRowKeys(0, [
    { w: 1, kind: "accent" },
    { gap: 1.0 },
    { w: 1 }, { w: 1 }, { w: 1 }, { w: 1 },
    { gap: 0.5 },
    { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" },
    { gap: 0.5 },
    { w: 1 }, { w: 1 }, { w: 1 }, { w: 1 },
    { gap: navGap },
    { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" },
  ]);

  // Row 1: ` 1..0 - = Backspace(2u) + Ins/Home/PgUp
  addRowKeys(1, [
    { w: 1, kind: "mod" },
    ...Array.from({ length: 12 }, () => ({ w: 1 })),
    { w: 2.0, kind: "mod" },
    { gap: navGap },
    { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" },
  ]);

  // Row 2: Tab(1.5u) + 12 keys + \(1.5u) + Del/End/PgDn
  addRowKeys(2, [
    { w: 1.5, kind: "mod" },
    ...Array.from({ length: 12 }, () => ({ w: 1 })),
    { w: 1.5, kind: "mod" },
    { gap: navGap },
    { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" },
  ]);

  // Row 3: Caps(1.75u) + 11 keys + Enter(2.25u)
  addRowKeys(3, [
    { w: 1.75, kind: "mod" },
    ...Array.from({ length: 11 }, () => ({ w: 1 })),
    { w: 2.25, kind: "accent" },
  ]);

  // Row 4: L-Shift(2.25u) + 10 keys + R-Shift(2.75u) + Up Arrow
  addRowKeys(4, [
    { w: 2.25, kind: "mod" },
    ...Array.from({ length: 10 }, () => ({ w: 1 })),
    { w: 2.75, kind: "mod" },
    { gap: navGap + 1.0 },
    { w: 1, kind: "mod" },
  ]);

  // Row 5: 3×1.25u + Space(6.25u) + 4×1.25u + Left/Down/Right Arrows
  addRowKeys(5, [
    { w: 1.25, kind: "mod" },
    { w: 1.25, kind: "mod" },
    { w: 1.25, kind: "mod" },
    { w: 6.25, space: true },
    { w: 1.25, kind: "mod" },
    { w: 1.25, kind: "mod" },
    { w: 1.25, kind: "mod" },
    { w: 1.25, kind: "mod" },
    { gap: navGap },
    { w: 1, kind: "mod" }, { w: 1, kind: "mod" }, { w: 1, kind: "mod" },
  ]);

  return { group, plateMat, sideMat };
}

export class HardwareScene3D {
  constructor({ container, canvas, loadingEl, calloutLayer, pulseEl, tooltipEl, hoverStatusEl, state }) {
    this.container = container;
    this.canvas = canvas;
    this.loadingEl = loadingEl;
    this.calloutLayer = calloutLayer;
    this.pulseEl = pulseEl;
    this.tooltipEl = tooltipEl;
    this.hoverStatusEl = hoverStatusEl;
    this.state = state;

    this.showLabels = false;
    this.interactables = [];
    this.knobs = {};
    this.keys = {};
    this.callouts = [];
    this.hoveredObj = null;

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
    this.roomLightTarget = 0.72;
    this.roomLightCurrent = 0.72;
    this._resettingCam = false;
    this._resizeRaf = 0;

    this.contactShadowTex = makeContactShadowTexture();

    this._initScene();
    this._buildDesk();
    this._buildKeyboard();
    this._loadHardware();
    this._bindInput();

    this.state.onPhysical = (kind, id, dir = 1) => {
      if (kind === "knob" && this.knobs[id]) {
        const k = this.knobs[id];
        k.targetAngle -= dir * ((2 * Math.PI) / 15);
        const nextDir = dir > 0 ? 1 : -1;
        // Snap orientation cleanly if switching direction or re-appearing from idle
        if (k.arrowLife <= 0.02 || k.arrowDir !== nextDir) {
          k.arrowDir = nextDir;
          k.arrowAngle = 0;
          k.arrowTargetAngle = -nextDir * 0.85;
        } else {
          // Each detent immediately drives target sweep -> fast turning whips arrow fast, stopping settles crisp!
          k.arrowTargetAngle -= nextDir * 0.85;
        }
        k.arrowLife = 0.52;
        tactileAudio.detent(dir);
      } else if (kind === "knobPress" && this.knobs[id]) {
        this.knobs[id].pressAnim = 1;
        this.knobs[id].pressRingLife = 1.0;
        tactileAudio.keyClick(false);
      } else if (kind === "key" && this.keys[id]) {
        this.keys[id].pressAnim = 1;
        this.keys[id].pressRingLife = 1.0;
        tactileAudio.keyClick(true);
      }
    };

    this._resizeObserver = new ResizeObserver(() => {
      if (this._resizeRaf) cancelAnimationFrame(this._resizeRaf);
      this._resizeRaf = requestAnimationFrame(() => {
        this._resizeRaf = 0;
        this._resize();
      });
    });
    this._resizeObserver.observe(this.container);
    this._resize();
  }

  _initScene() {
    this.scene = new THREE.Scene();
    this.scene.fog = new THREE.Fog(0x111620, 7.0, 14.5);

    this.camera = new THREE.PerspectiveCamera(33, 1.5, 0.1, 40);
    this.defaultCamPos = new THREE.Vector3(0.36, 2.02, 4.82);
    this.defaultTarget = new THREE.Vector3(0.0, 0.52, 0.22);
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
    this.renderer.toneMappingExposure = 0.96;

    this.scene.environment = createStudioEnvironment(this.renderer);

    this.controls = new OrbitControls(this.camera, this.canvas);
    this.controls.target.copy(this.defaultTarget);
    this.controls.enableDamping = true;
    this.controls.dampingFactor = 0.08;
    this.controls.enablePan = false;
    // Keep RIGHT button free for knob dragging (no pan conflict)
    this.controls.mouseButtons = {
      LEFT: THREE.MOUSE.ROTATE,
      MIDDLE: THREE.MOUSE.DOLLY,
      RIGHT: null,
    };
    this.controls.minAzimuthAngle = -0.85;
    this.controls.maxAzimuthAngle = 0.85;
    this.controls.minPolarAngle = 0.42;
    this.controls.maxPolarAngle = 1.44;
    this.controls.minDistance = 1.55;
    this.controls.maxDistance = 6.2;
    this.controls.addEventListener("start", () => {
      this._resettingCam = false;
    });
    this.controls.update();

    // Natural indoor desk lighting (restrained so matte keycaps & aluminum knobs match real photos)
    this.hemiLight = new THREE.HemisphereLight(0xd4e2f7, 0x453020, 0.48);
    this.scene.add(this.hemiLight);

    this.keyLight = new THREE.DirectionalLight(0xfff1de, 1.42);
    this.keyLight.position.set(2.5, 4.1, 3.2);
    this.keyLight.castShadow = true;
    this.keyLight.shadow.mapSize.set(2048, 2048);
    this.keyLight.shadow.camera.near = 0.5;
    this.keyLight.shadow.camera.far = 12;
    this.keyLight.shadow.camera.left = -3.0;
    this.keyLight.shadow.camera.right = 3.0;
    this.keyLight.shadow.camera.top = 3.0;
    this.keyLight.shadow.camera.bottom = -2.2;
    this.keyLight.shadow.bias = -0.0002;
    this.keyLight.shadow.normalBias = 0.012;
    this.scene.add(this.keyLight);

    this.fillLight = new THREE.DirectionalLight(0x98bde8, 0.50);
    this.fillLight.position.set(-2.9, 1.9, 2.3);
    this.scene.add(this.fillLight);

    this.rimLight = new THREE.DirectionalLight(0xc8dcf5, 0.62);
    this.rimLight.position.set(-1.1, 2.7, -2.6);
    this.scene.add(this.rimLight);
  }

  _buildDesk() {
    const woodTex = makeWoodDeskTexture();
    const desk = new THREE.Mesh(
      new THREE.PlaneGeometry(18, 12),
      new THREE.MeshStandardMaterial({
        map: woodTex,
        roughness: 0.68,
        metalness: 0.04,
        envMapIntensity: 0.36,
      })
    );
    desk.rotation.x = -Math.PI / 2;
    desk.position.y = 0;
    desk.receiveShadow = true;
    this.scene.add(desk);

    // Large generously rounded-corner dark felt desk mat (keeps camera FOV unchanged, sits cleanly in front of panel)
    const matShape = createRoundedPillShape(5.5, 2.35, 0.24);
    const matGeo = new THREE.ExtrudeGeometry(matShape, {
      depth: 0.008,
      bevelEnabled: true,
      bevelSegments: 3,
      bevelSize: 0.004,
      bevelThickness: 0.004,
    });
    matGeo.rotateX(-Math.PI / 2);
    const mat = new THREE.Mesh(
      matGeo,
      new THREE.MeshStandardMaterial({
        color: 0x171b22,
        roughness: 0.94,
        metalness: 0.0,
      })
    );
    // Top face sits at y = 0.008 + 0.004 = 0.012, bottom at y = 0.004 -> shift y = 0.004 so bottom touches y = 0!
    mat.position.set(0.18, 0.004, 1.06);
    mat.receiveShadow = true;
    this.scene.add(mat);
  }

  _buildKeyboard() {
    const kbd = buildK87SKeyboard(this.contactShadowTex);
    kbd.group.position.set(-0.04, 0.016, 0.92);
    kbd.group.rotation.y = 0.03;
    this.scene.add(kbd.group);
    this.keyboard = kbd;

    this._addCalloutAnchor("kbd", new THREE.Vector3(-0.04, 0.28, 0.92), "callout.kbd");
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

      applyFdmTriplanarUVs(upperGeo, true);
      applyFdmTriplanarUVs(lowerGeo, false);
      applyFdmTriplanarUVs(backGeo, false);

      const { bumpMap, roughnessMap } = makeFdmTextures();
      const shellMatUpper = new THREE.MeshStandardMaterial({
        color: 0x262a31,
        roughness: 1.0,
        metalness: 0.06,
        bumpMap,
        bumpScale: 0.14,
        roughnessMap,
        envMapIntensity: 0.36,
      });
      const shellMatLower = shellMatUpper.clone();
      shellMatLower.color.setHex(0x21252c);
      const shellMatBack = shellMatUpper.clone();
      shellMatBack.color.setHex(0x1c1f25);

      const raw = new THREE.Group();
      const shellGroup = new THREE.Group();

      const backMesh = new THREE.Mesh(backGeo, shellMatBack);
      backMesh.castShadow = true;
      backMesh.receiveShadow = true;
      shellGroup.add(backMesh);

      const lowerMesh = new THREE.Mesh(lowerGeo, shellMatLower);
      lowerMesh.position.set(LOWER_OFFSET.x, LOWER_OFFSET.y, LOWER_OFFSET.z);
      lowerMesh.castShadow = true;
      lowerMesh.receiveShadow = true;
      shellGroup.add(lowerMesh);

      const upperMesh = new THREE.Mesh(upperGeo, shellMatUpper);
      upperMesh.position.set(UPPER_OFFSET.x, UPPER_OFFSET.y, UPPER_OFFSET.z);
      upperMesh.castShadow = true;
      upperMesh.receiveShadow = true;
      shellGroup.add(upperMesh);

      raw.add(shellGroup);

      // --- TM1680 Display Behind Recessed 6% Smoked Matte Acrylic ---
      const dispW = 123.0;
      const dispH = 103.0;
      this.displayMat = new THREE.MeshStandardMaterial({
        color: 0x0b0c0e,
        map: this.tmTexture,
        emissive: 0xffffff,
        emissiveMap: this.tmTexture,
        emissiveIntensity: 1.7,
        roughness: 0.88,
        metalness: 0.0,
        envMapIntensity: 0.14,
      });
      const displayPlane = new THREE.Mesh(new THREE.PlaneGeometry(dispW + 2, dispH + 2), this.displayMat);
      displayPlane.position.set(72.0 + UPPER_OFFSET.x, 97.7 + UPPER_OFFSET.y, 14.4 + UPPER_OFFSET.z);
      raw.add(displayPlane);

      this.ledGlowLight = new THREE.PointLight(0xff241a, 0.34, 2.0, 2);
      this.ledGlowLight.position.set(72.0 + UPPER_OFFSET.x, 58.0 + UPPER_OFFSET.y, 58.0 + UPPER_OFFSET.z);
      raw.add(this.ledGlowLight);

      // --- Rounded Pill LDR Photoresistor & Rounded Cutout Collar (Photo 4!) ---
      const ldr = createLdrAssembly();
      ldr.group.position.set(164.0 + UPPER_OFFSET.x, 117.17 + UPPER_OFFSET.y, 14.6 + UPPER_OFFSET.z);
      ldr.hitMesh.userData = { kind: "info", id: "ldr", hoverKey: "hover.ldr" };
      raw.add(ldr.group);
      this.interactables.push(ldr.hitMesh);

      // --- 3 Matte White PBT Spherical Keycaps with matched minimalist vector icons + press ripples ---
      const capGeo = createSculptedKeycapGeometry();
      const pbtMicro = makeMattePbtMicroTextures();
      const keyPressRingTex = makeKeyPressRingTexture();
      const keyPressPlaneGeo = new THREE.PlaneGeometry(25.0, 25.0);

      const switchFlangeMat = new THREE.MeshStandardMaterial({
        color: 0xc8cfd4,
        roughness: 0.84,
        metalness: 0.0,
        envMapIntensity: 0.1,
      });
      const switchHousingMat = new THREE.MeshStandardMaterial({
        color: 0xd4dbe0,
        roughness: 0.56,
        metalness: 0.0,
        transparent: true,
        opacity: 0.84,
        envMapIntensity: 0.2,
      });

      const keyDefs = [
        { id: "b6", y: 134.7, icon: "power", label: "callout.b6", hoverKey: "hover.b6", action: () => this.state.pressB6() },
        { id: "b5", y: 99.7, icon: "radar", label: "callout.b5", hoverKey: "hover.b5", action: () => this.state.pressB5() },
        { id: "b4", y: 64.7, icon: "swap", label: "callout.b4", hoverKey: "hover.b4", action: () => this.state.pressB4() },
      ];

      keyDefs.forEach((kd) => {
        const g = new THREE.Group();
        const basePos = new THREE.Vector3(164.0 + UPPER_OFFSET.x, kd.y + UPPER_OFFSET.y, 15.0 + UPPER_OFFSET.z);
        g.position.copy(basePos);

        const flange = new THREE.Mesh(new THREE.BoxGeometry(15.4, 15.4, 1.6), switchFlangeMat);
        flange.position.z = 1.0;
        g.add(flange);

        const housing = new THREE.Mesh(new THREE.BoxGeometry(13.8, 13.8, 4.4), switchHousingMat);
        housing.position.z = 3.2;
        g.add(housing);

        const capMat = new THREE.MeshStandardMaterial({
          map: makeKeycapIconTexture(kd.icon),
          roughnessMap: pbtMicro.roughnessMap,
          bumpMap: pbtMicro.bumpMap,
          bumpScale: 0.07,
          roughness: 1.0, // multiplied by roughnessMap -> 0.92..0.99 ultra-matte PBT
          metalness: 0.0,
          emissive: new THREE.Color(0x000000),
          envMapIntensity: 0.08,
        });
        const cap = new THREE.Mesh(capGeo, capMat);
        cap.position.z = 4.2;
        cap.castShadow = true;
        cap.receiveShadow = true;
        cap.userData = {
          kind: "key",
          id: kd.id,
          hoverKey: kd.hoverKey,
          action: kd.action,
          highlightMats: [capMat],
        };
        g.add(cap);

        raw.add(g);

        // Bold white rounded-square press ripple hovering in front of the keycap when clicked
        const keyRingMat = new THREE.MeshBasicMaterial({
          map: keyPressRingTex,
          transparent: true,
          opacity: 0,
          depthWrite: false,
          side: THREE.DoubleSide,
        });
        const keyRingMesh = new THREE.Mesh(keyPressPlaneGeo, keyRingMat);
        keyRingMesh.position.set(basePos.x, basePos.y, basePos.z + 14.8);
        keyRingMesh.visible = false;
        raw.add(keyRingMesh);

        this.interactables.push(cap);
        this.keys[kd.id] = {
          group: g,
          baseZ: basePos.z,
          pressAnim: 0,
          pressRingMesh: keyRingMesh,
          pressRingMat: keyRingMat,
          pressRingLife: 0,
          label: kd.label,
        };
      });

      // --- 3 True 3D Diamond-Knurled CNC Aluminum EC11 Knobs (restrained natural indoor aluminum) ---
      const knurlWallGeo = createDiamondKnurlWallGeometry({
        rValley: 10.08,
        rPeak: 10.80,
        yBottom: 0.45,
        yTop: 16.05,
        nCols: 88,
        nRows: 22,
      });

      const chamferGeo = new THREE.LatheGeometry(
        [
          new THREE.Vector2(10.74, 15.95),
          new THREE.Vector2(10.74, 16.12),
          new THREE.Vector2(10.04, 16.95),
        ],
        64
      );
      const coreGeo = new THREE.CylinderGeometry(10.06, 10.02, 16.3, 48);
      const topCapGeo = new THREE.CircleGeometry(10.06, 64);
      topCapGeo.rotateX(-Math.PI / 2);

      const latheTex = makeLatheCapTextures();
      const rotateArrowTex = makeKnobRotateArrowTexture();
      const pressRingTex = makeKnobPressRingTexture();
      const arrowPlaneGeo = new THREE.PlaneGeometry(46.0, 46.0);
      arrowPlaneGeo.rotateX(-Math.PI / 2);
      const pressPlaneGeo = new THREE.PlaneGeometry(34.0, 34.0);
      pressPlaneGeo.rotateX(-Math.PI / 2);

      const knobCoreMat = new THREE.MeshStandardMaterial({
        color: 0x333a42,
        metalness: 0.82,
        roughness: 0.5,
      });

      const knobDefs = [
        {
          id: "e3",
          x: 90.0,
          label: "callout.e3",
          hoverKey: "hover.e3",
          onRotate: (d) => this.state.rotateE3(d),
          onPress: () => this.state.pressB3(),
        },
        {
          id: "e2",
          x: 125.0,
          label: "callout.e2",
          hoverKey: "hover.e2",
          onRotate: (d) => this.state.rotateE2(d),
          onPress: () => this.state.pressB1(),
        },
        {
          id: "e1",
          x: 160.0,
          label: "callout.e1",
          hoverKey: "hover.e1",
          onRotate: (d) => this.state.rotateE1(d),
          onPress: () => this.state.pressB2(),
        },
      ];

      knobDefs.forEach((kd) => {
        const mount = new THREE.Group();
        mount.position.set(kd.x + LOWER_OFFSET.x, 21.38 + LOWER_OFFSET.y, 47.24 + LOWER_OFFSET.z);
        mount.rotation.x = TILT_RAD;

        // Slightly oxidized satin silver-grey anodized aluminum finish
        const knurlMat = new THREE.MeshStandardMaterial({
          color: 0xaab0b6,
          vertexColors: true,
          metalness: 0.74,
          roughness: 0.44,
          envMapIntensity: 0.76,
          emissive: new THREE.Color(0x000000),
        });

        const chamferMat = new THREE.MeshStandardMaterial({
          color: 0xb6bcc2,
          metalness: 0.78,
          roughness: 0.34,
          envMapIntensity: 0.82,
          emissive: new THREE.Color(0x000000),
        });

        const topCapMat = new THREE.MeshPhysicalMaterial({
          color: 0xaeb4ba,
          map: latheTex.colorMap,
          metalness: 0.74,
          roughness: 1.0, // multiplied by roughnessMap -> 0.37..0.49 satin oxidized aluminum
          roughnessMap: latheTex.roughnessMap,
          normalMap: latheTex.normalMap,
          normalScale: new THREE.Vector2(0.20, 0.20),
          anisotropy: 0.62,
          anisotropyMap: latheTex.anisotropyMap,
          envMapIntensity: 0.78,
          emissive: new THREE.Color(0x000000),
        });

        const highlightMats = [knurlMat, chamferMat, topCapMat];
        const hitData = {
          kind: "knob",
          id: kd.id,
          hoverKey: kd.hoverKey,
          onRotate: kd.onRotate,
          onPress: kd.onPress,
          highlightMats,
        };

        const spin = new THREE.Group();

        const core = new THREE.Mesh(coreGeo, knobCoreMat);
        core.position.y = 8.45;
        spin.add(core);

        const knurlMesh = new THREE.Mesh(knurlWallGeo, knurlMat);
        knurlMesh.castShadow = true;
        knurlMesh.receiveShadow = true;
        knurlMesh.userData = hitData;
        spin.add(knurlMesh);

        const chamferMesh = new THREE.Mesh(chamferGeo, chamferMat);
        chamferMesh.castShadow = true;
        chamferMesh.userData = hitData;
        spin.add(chamferMesh);

        const topCapMesh = new THREE.Mesh(topCapGeo, topCapMat);
        topCapMesh.position.y = 16.96;
        topCapMesh.receiveShadow = true;
        topCapMesh.userData = hitData;
        spin.add(topCapMesh);

        mount.add(spin);

        // 3D projected curved-arrow ring hovering clearly above knob top cap during rotation
        // Tilted slightly forward (+20 deg) so curved arrows stay unmistakably legible even on small viewports!
        const arrowTilt = new THREE.Group();
        arrowTilt.position.y = 24.5;
        arrowTilt.rotation.x = 0.36;
        const arrowMat = new THREE.MeshBasicMaterial({
          map: rotateArrowTex,
          transparent: true,
          opacity: 0,
          depthWrite: false,
          side: THREE.DoubleSide,
        });
        const arrowMesh = new THREE.Mesh(arrowPlaneGeo, arrowMat);
        arrowMesh.visible = false;
        arrowTilt.add(arrowMesh);
        mount.add(arrowTilt);

        // 3D bold pure-white press ripple ring hovering above knob top cap (tilted slightly forward for crisp visibility)
        const pressRingMat = new THREE.MeshBasicMaterial({
          map: pressRingTex,
          transparent: true,
          opacity: 0,
          depthWrite: false,
          side: THREE.DoubleSide,
        });
        const pressRingMesh = new THREE.Mesh(pressPlaneGeo, pressRingMat);
        pressRingMesh.position.y = 22.5;
        pressRingMesh.rotation.x = 0.36;
        pressRingMesh.visible = false;
        mount.add(pressRingMesh);

        raw.add(mount);

        this.interactables.push(knurlMesh, chamferMesh, topCapMesh);
        this.knobs[kd.id] = {
          mount,
          spin,
          arrowTilt,
          arrowMesh,
          arrowMat,
          arrowAngle: 0,
          arrowTargetAngle: 0,
          arrowDir: 1,
          arrowLife: 0,
          pressRingMesh,
          pressRingMat,
          pressRingLife: 0,
          baseY: mount.position.y,
          angle: 0,
          targetAngle: 0,
          pressAnim: 0,
          label: kd.label,
        };
      });

      // Assemble, scale mm -> scene units, tilt back -15° so bottom base is strictly horizontal
      const consoleRoot = new THREE.Group();
      raw.scale.set(SCALE, SCALE, SCALE);
      raw.position.set(-96 * SCALE, 0, -40 * SCALE);

      const tilted = new THREE.Group();
      tilted.add(raw);
      tilted.rotation.x = -TILT_RAD;
      consoleRoot.add(tilted);

      // Precise vertex bounds (precise = true!) seats base flush at y = 0.000
      consoleRoot.updateMatrixWorld(true);
      const exactShellBox = new THREE.Box3().setFromObject(shellGroup, true);
      const seatOffsetY = -exactShellBox.min.y - 0.0004;
      tilted.position.y = seatOffsetY;

      const contactShadow = new THREE.Mesh(
        new THREE.PlaneGeometry(2.24, 1.04),
        new THREE.MeshBasicMaterial({
          map: this.contactShadowTex,
          transparent: true,
          opacity: 0.88,
          depthWrite: false,
        })
      );
      contactShadow.rotation.x = -Math.PI / 2;
      contactShadow.position.set(0, 0.0012, -0.064);
      consoleRoot.add(contactShadow);

      consoleRoot.position.set(0.18, 0, -0.44);
      this.scene.add(consoleRoot);
      this.consoleRoot = consoleRoot;

      // Tight callout anchors pinned directly to each physical keycap, sensor, and knob!
      this._createCalloutFromObject("b6", this.keys.b6.group, "callout.b6", new THREE.Vector3(10.5, 0, 11), "align-right");
      this._createCalloutFromObject("ldr", ldr.group, "callout.ldr", new THREE.Vector3(4.5, 0, 2), "align-right");
      this._createCalloutFromObject("b5", this.keys.b5.group, "callout.b5", new THREE.Vector3(10.5, 0, 11), "align-right");
      this._createCalloutFromObject("b4", this.keys.b4.group, "callout.b4", new THREE.Vector3(10.5, 0, 11), "align-right");
      this._createCalloutFromObject("e3", this.knobs.e3.mount, "callout.e3", new THREE.Vector3(-11, 14, 2), "align-left");
      this._createCalloutFromObject("e2", this.knobs.e2.mount, "callout.e2", new THREE.Vector3(0, 18, 0), "align-top");
      this._createCalloutFromObject("e1", this.knobs.e1.mount, "callout.e1", new THREE.Vector3(11, 14, 2), "align-right");

      this.syncState(this.state);
      this.loadingEl.classList.add("is-hidden");
    } catch (err) {
      console.error("Failed to load STL assets:", err);
      this.loadingEl.innerHTML = `<span>Failed to load STL models: ${err.message}</span>`;
    }
  }

  _addCalloutAnchor(id, worldPos, i18nKey, align = "align-top") {
    const obj = new THREE.Object3D();
    obj.position.copy(worldPos);
    this.scene.add(obj);
    const el = document.createElement("div");
    el.className = `callout-tag ${align}`;
    el.textContent = t(i18nKey);
    this.calloutLayer.appendChild(el);
    this.callouts.push({ id, obj, el, i18nKey });
  }

  _createCalloutFromObject(id, parentObj, i18nKey, localOffset, align = "align-top") {
    const anchor = new THREE.Object3D();
    anchor.position.copy(localOffset);
    parentObj.add(anchor);
    const el = document.createElement("div");
    el.className = `callout-tag ${align}`;
    el.textContent = t(i18nKey);
    this.calloutLayer.appendChild(el);
    this.callouts.push({ id, obj: anchor, el, i18nKey });
  }

  refreshLang() {
    this.callouts.forEach((c) => {
      c.el.textContent = t(c.i18nKey);
    });
    this._updateHoverUI(this.hoveredObj);
  }

  setLabelsVisible(visible) {
    this.showLabels = Boolean(visible);
    this.calloutLayer.classList.toggle("is-hidden", !this.showLabels);
  }

  resetView() {
    this._resettingCam = true;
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

  _setHovered(hit) {
    // Dynamically lock OrbitControls zoom while hovering a knob so wheel NEVER zooms!
    this.controls.enableZoom = !(hit && hit.userData.kind === "knob");

    if (this.hoveredObj?.userData?.id === hit?.userData?.id) return;

    if (this.hoveredObj?.userData?.highlightMats) {
      this.hoveredObj.userData.highlightMats.forEach((m) => m.emissive.setHex(0x000000));
    }

    this.hoveredObj = hit;

    if (hit?.userData?.highlightMats) {
      const tint = hit.userData.kind === "knob" ? 0x102844 : 0x122238;
      hit.userData.highlightMats.forEach((m) => m.emissive.setHex(tint));
    }

    this._updateHoverUI(hit);
  }

  _updateHoverUI(hit) {
    if (hit?.userData?.hoverKey) {
      const text = t(hit.userData.hoverKey);
      if (this.hoverStatusEl) {
        this.hoverStatusEl.textContent = text;
        this.hoverStatusEl.classList.add("is-hovering");
      }
      if (this.tooltipEl) {
        this.tooltipEl.textContent = text;
        this.tooltipEl.classList.add("is-show");
      }
    } else {
      if (this.hoverStatusEl) {
        this.hoverStatusEl.textContent = t("stage3d.idleHint");
        this.hoverStatusEl.classList.remove("is-hovering");
      }
      if (this.tooltipEl) {
        this.tooltipEl.classList.remove("is-show");
      }
    }
  }

  _bindInput() {
    // Prevent browser context menu on canvas so right-drag on knobs works cleanly
    this.canvas.addEventListener("contextmenu", (e) => e.preventDefault());

    this.canvas.addEventListener("pointermove", (e) => {
      this._setPointerFromEvent(e);
      if (this.dragState) {
        if (this.dragState.kind === "knob") {
          const dy = this.dragState.lastY - e.clientY;
          const dx = e.clientX - this.dragState.lastX;
          const delta = dy + dx * 0.75;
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
      this._setHovered(hit);

      if (!hit) {
        this.canvas.style.cursor = "grab";
      } else if (hit.userData.kind === "knob") {
        this.canvas.style.cursor = "ew-resize";
      } else if (hit.userData.kind === "key") {
        this.canvas.style.cursor = "pointer";
      } else {
        this.canvas.style.cursor = "help";
      }
    });

    this.canvas.addEventListener("pointerleave", () => {
      if (!this.dragState) this._setHovered(null);
    });

    // Capture phase ensures knob/key drags intercept cleanly BEFORE OrbitControls!
    this.canvas.addEventListener(
      "pointerdown",
      (e) => {
        this._setPointerFromEvent(e);
        const hit = this._hitInteractable();
        if (!hit || hit.userData.kind === "info") return;

        // Knobs accept BOTH left-drag & right-drag to rotate (left-click presses); keys accept left-click
        if (hit.userData.kind === "knob" && e.button !== 0 && e.button !== 2) return;
        if (hit.userData.kind === "key" && e.button !== 0) return;

        e.preventDefault();
        e.stopImmediatePropagation();
        this.controls.enabled = false;
        this.canvas.setPointerCapture(e.pointerId);
        this.dragState = {
          kind: hit.userData.kind,
          obj: hit,
          button: e.button,
          pointerId: e.pointerId,
          lastX: e.clientX,
          lastY: e.clientY,
          accum: 0,
          totalMove: 0,
        };
      },
      { capture: true }
    );

    const endDrag = () => {
      if (!this.dragState) return;
      const ds = this.dragState;
      this.dragState = null;
      this.controls.enabled = true;
      try {
        this.canvas.releasePointerCapture(ds.pointerId);
      } catch {
        // ignore if already released
      }

      // Only short left-click without drag triggers press action
      if (ds.button === 0 && ds.totalMove < 6) {
        if (ds.kind === "key") {
          ds.obj.userData.action();
        } else if (ds.kind === "knob") {
          ds.obj.userData.onPress();
        }
      }
    };

    this.canvas.addEventListener("pointerup", endDrag);
    this.canvas.addEventListener("pointercancel", endDrag);

    // Capture-phase wheel listener runs BEFORE OrbitControls' bubble listener -> ZERO zoom conflict on knobs!
    this.canvas.addEventListener(
      "wheel",
      (e) => {
        this._setPointerFromEvent(e);
        const hit = this._hitInteractable();
        if (hit && hit.userData.kind === "knob") {
          e.preventDefault();
          e.stopImmediatePropagation();
          e.stopPropagation();
          hit.userData.onRotate(e.deltaY < 0 ? 1 : -1);
        }
      },
      { passive: false, capture: true }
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
    this.ledGlowTarget = s.screenOff ? 0.04 : 0.24 + normBri * 0.54;
    this.kbdLightTarget = s.screenOff ? 0.0 : 1.0;

    const ambNorm = Math.max(0, Math.min(1, (2000 - s.ambientAdc) / 1500));
    this.roomLightTarget = 0.28 + ambNorm * 0.85;

    if (this.displayMat) {
      this.displayMat.emissiveIntensity = s.screenOff ? 1.0 : 1.35 + normBri * 0.82;
    }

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
    if (this._resettingCam) {
      const k = Math.min(1, dt * 8);
      this.camera.position.lerp(this.defaultCamPos, k);
      this.controls.target.lerp(this.defaultTarget, k);
      if (
        this.camera.position.distanceTo(this.defaultCamPos) < 0.01 &&
        this.controls.target.distanceTo(this.defaultTarget) < 0.01
      ) {
        this.camera.position.copy(this.defaultCamPos);
        this.controls.target.copy(this.defaultTarget);
        this._resettingCam = false;
      }
    }

    // Smooth room ambient illumination synced with ambient slider
    this.roomLightCurrent += (this.roomLightTarget - this.roomLightCurrent) * Math.min(1, dt * 6);
    if (this.keyLight) {
      this.keyLight.intensity = 1.44 * this.roomLightCurrent;
      this.fillLight.intensity = 0.52 * this.roomLightCurrent;
      this.hemiLight.intensity = 0.48 * this.roomLightCurrent;
      this.rimLight.intensity = 0.62 * (0.5 + 0.5 * this.roomLightCurrent);
    }

    // Snappy knob spin + detent press bounce + fast-tracking white 3D rotation arrow & bold white press ripple
    Object.values(this.knobs).forEach((k) => {
      k.angle += (k.targetAngle - k.angle) * Math.min(1, dt * 22);
      k.spin.rotation.y = k.angle;
      if (k.pressAnim > 0) {
        k.pressAnim = Math.max(0, k.pressAnim - dt * 8.0);
        const pressOffset = Math.sin(k.pressAnim * Math.PI) * 2.4;
        k.mount.position.y = k.baseY - pressOffset * Math.cos(TILT_RAD);
      } else {
        k.mount.position.y = k.baseY;
      }

      // Single bold pure-white 3D rotation arrow tightly tracking knob detent acceleration/deceleration
      if (k.arrowMesh) {
        if (k.arrowLife > 0) {
          k.arrowLife = Math.max(0, k.arrowLife - dt);
          const fadeIn = Math.min(1, (0.52 - k.arrowLife) / 0.035);
          const fadeOut = Math.min(1, k.arrowLife / 0.22);
          const alpha = Math.min(fadeIn, fadeOut) * 0.96;
          k.arrowMesh.visible = alpha > 0.01;
          k.arrowMat.opacity = alpha;
          k.arrowMesh.scale.set(k.arrowDir > 0 ? 1 : -1, 1, 1);
          // Crisp exponential spring directly tracks target sweep driven by each detent!
          k.arrowAngle += (k.arrowTargetAngle - k.arrowAngle) * Math.min(1, dt * 24);
          k.arrowMesh.rotation.y = k.arrowAngle;
          k.arrowTilt.position.y = 23.6 + fadeOut * 1.8;
        } else {
          k.arrowMesh.visible = false;
          k.arrowMat.opacity = 0;
        }
      }

      // Bold white press ripple pulse above knob on click
      if (k.pressRingMesh) {
        if (k.pressRingLife > 0) {
          k.pressRingLife = Math.max(0, k.pressRingLife - dt * 3.1);
          const prog = 1 - k.pressRingLife;
          const ease = 1 - Math.pow(1 - prog, 2);
          const s = 0.72 + ease * 0.68;
          k.pressRingMesh.visible = true;
          k.pressRingMesh.scale.set(s, 1, s);
          k.pressRingMesh.position.y = 21.5 + ease * 3.2;
          k.pressRingMat.opacity = Math.pow(k.pressRingLife, 0.75) * 0.96;
        } else {
          k.pressRingMesh.visible = false;
          k.pressRingMat.opacity = 0;
        }
      }
    });

    // Smooth keycap press animation + bold white rounded-square press ripple on the 3 white buttons
    Object.values(this.keys).forEach((k) => {
      if (k.pressAnim > 0) {
        k.pressAnim = Math.max(0, k.pressAnim - dt * 8.5);
        k.group.position.z = k.baseZ - Math.sin(k.pressAnim * Math.PI) * 3.8;
      } else {
        k.group.position.z = k.baseZ;
      }

      if (k.pressRingMesh) {
        if (k.pressRingLife > 0) {
          k.pressRingLife = Math.max(0, k.pressRingLife - dt * 3.1);
          const prog = 1 - k.pressRingLife;
          const ease = 1 - Math.pow(1 - prog, 2);
          const s = 0.82 + ease * 0.62;
          k.pressRingMesh.visible = true;
          k.pressRingMesh.scale.set(s, s, 1);
          k.pressRingMesh.position.z = k.baseZ + 14.8 + ease * 2.8;
          k.pressRingMat.opacity = Math.pow(k.pressRingLife, 0.75) * 0.96;
        } else {
          k.pressRingMesh.visible = false;
          k.pressRingMat.opacity = 0;
        }
      }
    });

    this.ledGlowCurrent += (this.ledGlowTarget - this.ledGlowCurrent) * Math.min(1, dt * 7);
    if (this.ledGlowLight) {
      this.ledGlowLight.intensity = this.ledGlowCurrent;
    }

    this.kbdLightCurrent += (this.kbdLightTarget - this.kbdLightCurrent) * Math.min(1, dt * 5.5);
    if (this.keyboard) {
      const tSec = performance.now() * 0.001;
      const breath = 0.90 + 0.10 * Math.sin(tSec * 1.4);
      const lvl = this.kbdLightCurrent * breath;
      this.keyboard.plateMat.emissiveIntensity = lvl * 3.1;
      this.keyboard.sideMat.emissiveIntensity = lvl * 2.1;
    }

    this.controls.update();
    this.renderer.render(this.scene, this.camera);
    this._updateCallouts();
  }
}
