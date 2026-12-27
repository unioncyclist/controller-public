// Realistic 14-segment (starburst) LED renderer mimicking dual TM1680 modules
// behind 6% smoked matte black acrylic.

// Segments:
// A: top, B: top-right, C: bot-right, D: bottom, E: bot-left, F: top-left
// G1: mid-left, G2: mid-right
// H: diag top-left -> center, I: top-center vertical, J: diag top-right -> center
// K: diag bot-left -> center, L: bot-center vertical, M: diag bot-right -> center
const GLYPHS = {
  " ": "",
  "0": "ABCDEF",
  "1": "BC",
  "2": "ABG1G2ED",
  "3": "ABG1G2CD",
  "4": "FG1G2BC",
  "5": "AFG1G2CD",
  "6": "AFEDCG1G2",
  "7": "ABC",
  "8": "ABCDEFG1G2",
  "9": "ABCDFG1G2",
  "-": "G1G2",
  "A": "ABCEFG1G2",
  "B": "ABCDILG2",
  "C": "AFED",
  "D": "ABCDIL",
  "E": "AFEDG1",
  "F": "AFEG1",
  "G": "AFEDCG2",
  "H": "BCEFG1G2",
  "I": "ADIL",
  "J": "BCDE",
  "K": "EFG1JM",
  "L": "FED",
  "M": "BCEFHJ",
  "N": "BCEFHM",
  "O": "ABCDEF",
  "P": "ABEFG1G2",
  "Q": "ABCDEF M",
  "R": "ABEFG1G2M",
  "S": "AFG1G2CD",
  "T": "AIL",
  "U": "BCDEF",
  "V": "EFKJ",
  "W": "BCEFKM",
  "X": "HJKM",
  "Y": "HJL",
  "Z": "ADJK",
  "%": "FG1G2JKC", // starburst LED approximation matching real photo
};
// Normalize spaces inside glyph definitions
GLYPHS.Q = "ABCDEFM";
// Authentic % shape in real photo: angled slash J+K plus corner strokes
GLYPHS["%"] = "FJCK";

export class TM1680Renderer {
  constructor(width = 1024, height = 858) {
    this.canvas = document.createElement("canvas");
    this.canvas.width = width;
    this.canvas.height = height;
    this.ctx = this.canvas.getContext("2d");
  }

  _drawSegment(ctx, seg, x, y, w, h, t) {
    const pad = t * 0.42;
    const mx = x + w * 0.5;
    const my = y + h * 0.5;
    const slant = 0.06 * w; // subtle real LED slant

    const pt = (nx, ny) => [
      x + nx * w + (0.5 - ny) * slant,
      y + ny * h,
    ];

    const line = (x0, y0, x1, y1, width = t) => {
      const [px0, py0] = pt(x0, y0);
      const [px1, py1] = pt(x1, y1);
      ctx.beginPath();
      ctx.moveTo(px0, py0);
      ctx.lineTo(px1, py1);
      ctx.lineWidth = width;
      ctx.lineCap = "round";
      ctx.stroke();
    };

    switch (seg) {
      case "A": line(0.16, 0.06, 0.84, 0.06); break;
      case "D": line(0.16, 0.94, 0.84, 0.94); break;
      case "F": line(0.08, 0.13, 0.08, 0.44); break;
      case "E": line(0.08, 0.56, 0.08, 0.87); break;
      case "B": line(0.92, 0.13, 0.92, 0.44); break;
      case "C": line(0.92, 0.56, 0.92, 0.87); break;
      case "G1": line(0.16, 0.5, 0.43, 0.5); break;
      case "G2": line(0.57, 0.5, 0.84, 0.5); break;
      case "I": line(0.5, 0.13, 0.5, 0.43); break;
      case "L": line(0.5, 0.57, 0.5, 0.87); break;
      case "H": line(0.2, 0.15, 0.43, 0.42, t * 0.86); break;
      case "J": line(0.8, 0.15, 0.57, 0.42, t * 0.86); break;
      case "K": line(0.2, 0.85, 0.43, 0.58, t * 0.86); break;
      case "M": line(0.8, 0.85, 0.57, 0.58, t * 0.86); break;
      case "DP": {
        const [dx, dy] = pt(1.12, 0.91);
        ctx.beginPath();
        ctx.arc(dx, dy, Math.max(t * 0.92, pad), 0, Math.PI * 2);
        ctx.fill();
        break;
      }
      default:
        break;
    }
    void mx;
    void my;
  }

  _drawChar(ctx, ch, x, y, w, h, t, litColor, dimColor, glowBlur, dp) {
    const upper = (ch || " ").toUpperCase();
    const active = GLYPHS[upper] || "";
    const allSegs = ["A", "B", "C", "D", "E", "F", "G1", "G2", "I", "L", "H", "J", "K", "M"];

    // Very faint ghost segments behind smoked acrylic (adds realism up close)
    ctx.save();
    ctx.shadowBlur = 0;
    ctx.strokeStyle = dimColor;
    ctx.fillStyle = dimColor;
    for (const seg of allSegs) {
      this._drawSegment(ctx, seg, x, y, w, h, t);
    }
    if (dp === false) {
      this._drawSegment(ctx, "DP", x, y, w, h, t);
    }
    ctx.restore();

    // Lit starburst segments
    if (active.length > 0 || dp) {
      ctx.save();
      ctx.strokeStyle = litColor;
      ctx.fillStyle = litColor;
      ctx.shadowColor = "rgba(255, 28, 18, 0.95)";
      ctx.shadowBlur = glowBlur;
      for (const seg of allSegs) {
        if (active.includes(seg)) {
          this._drawSegment(ctx, seg, x, y, w, h, t);
        }
      }
      if (upper === "%") {
        // Draw two tiny crisp dots at top-left & bottom-right corners for authentic readability
        const r = t * 0.56;
        ctx.beginPath();
        ctx.arc(x + w * 0.22 + 0.025 * w, y + h * 0.24, r, 0, Math.PI * 2);
        ctx.arc(x + w * 0.78 - 0.025 * w, y + h * 0.76, r, 0, Math.PI * 2);
        ctx.fill();
      }
      if (dp) {
        this._drawSegment(ctx, "DP", x, y, w, h, t);
      }
      ctx.restore();
    }
  }

  /**
   * Render 6 cells (3 rows x 2 cols, each cell 4 chars).
   * @param {object} frame
   * @param {string[][]} frame.rows - 3 rows of [left4, right4]
   * @param {number} frame.brightness - 1..10 PWM level
   * @param {boolean[]} frame.dp - [manualOff, autoOffDisabled, screenOff] on right col
   */
  render({ rows, brightness = 5, dp = [false, false, false] }) {
    const { ctx, canvas } = this;
    const W = canvas.width;
    const H = canvas.height;

    // Deep smoked matte acrylic interior base
    const bg = ctx.createLinearGradient(0, 0, 0, H);
    bg.addColorStop(0, "#0b0b0c");
    bg.addColorStop(0.5, "#080809");
    bg.addColorStop(1, "#0b0a0a");
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    // Subtle acrylic diagonal soft sheen
    const sheen = ctx.createLinearGradient(0, 0, W * 0.9, H * 0.75);
    sheen.addColorStop(0, "rgba(255,255,255,0.045)");
    sheen.addColorStop(0.35, "rgba(255,255,255,0.012)");
    sheen.addColorStop(0.7, "rgba(255,255,255,0.0)");
    sheen.addColorStop(1, "rgba(255,255,255,0.025)");
    ctx.fillStyle = sheen;
    ctx.fillRect(0, 0, W, H);

    // PWM brightness curve (1..10 mapped perceptually)
    const norm = Math.max(0, Math.min(1, (brightness - 1) / 9));
    const intensity = 0.28 + 0.72 * Math.pow(norm, 0.75);
    const r = Math.round(165 + 90 * intensity);
    const g = Math.round(12 + 34 * intensity);
    const b = Math.round(10 + 18 * intensity);
    const litColor = `rgb(${r},${g},${b})`;
    const coreColor = `rgba(255, ${Math.round(90 + 90 * intensity)}, ${Math.round(50 + 50 * intensity)}, ${0.22 + 0.35 * intensity})`;
    const dimColor = "rgba(48, 12, 12, 0.17)";
    const glowBlur = 6 + 18 * intensity;

    // Physical layout proportions matching the 5 close-up photos
    const padX = W * 0.068;
    const padY = H * 0.105;
    const colGap = W * 0.105;
    const rowGap = H * 0.165;
    const cellW = (W - padX * 2 - colGap) / 2;
    const cellH = (H - padY * 2 - rowGap * 2) / 3;
    const charGap = cellW * 0.075;
    const charW = (cellW - charGap * 3) / 4;
    const charT = charW * 0.145;

    for (let row = 0; row < 3; row++) {
      for (let col = 0; col < 2; col++) {
        const text = (rows[row]?.[col] || "    ").padEnd(4, " ").slice(0, 4);
        const cx = padX + col * (cellW + colGap);
        const cy = padY + row * (cellH + rowGap);

        for (let i = 0; i < 4; i++) {
          const isDpPos = col === 1 && i === 3;
          const dpState = isDpPos ? Boolean(dp[row]) : null;
          const dx = cx + i * (charW + charGap);
          // Pass 1: outer red bloom
          this._drawChar(ctx, text[i], dx, cy, charW, cellH, charT, litColor, dimColor, glowBlur, dpState);
          // Pass 2: hot filament center pass for crisp photo-realistic LED glow
          if (text[i] !== " " || dpState === true) {
            this._drawChar(ctx, text[i], dx, cy, charW, cellH, charT * 0.56, coreColor, "rgba(0,0,0,0)", glowBlur * 0.2, dpState === true ? true : null);
          }
        }
      }
    }

    // Fine smoked-acrylic anti-glare grain lines
    ctx.fillStyle = "rgba(0,0,0,0.06)";
    for (let y = 0; y < H; y += 4) {
      ctx.fillRect(0, y, W, 1);
    }
  }
}
