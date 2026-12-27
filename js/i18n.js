export const MESSAGES = {
  zh: {
    "hero.eyebrow": "OPEN HARDWARE · STM32F103 · USB CDC + HID",
    "hero.title": "桌面性能监测屏<br />与人在联动控制器",
    "hero.subtitle":
      "两块 TM1680 红色米字数码管实时显示主机性能，三只滚花铝制 EC11 旋钮与机械按键联动 Windows 音频、屏幕电源与 K87S 键盘灯效。",
    "hero.ctaDemo": "开始交互体验",
    "hero.ctaRepo": "查看 GitHub 仓库",
    "hero.ctaHome": "返回个人主页",

    "sandbox.title": "三端联动交互沙盒",
    "sandbox.simNotice":
      "纯浏览器交互模拟：加载了仓库内真实分体式外壳 STL（前面板上下半 + 背板）与固件状态机逻辑，无需连接硬件即可体验。",

    "stage3d.label": "3D 硬件台面 · 监测屏 + K87S 键盘",
    "stage3d.labels": "标注",
    "stage3d.soundOff": "音效: 关",
    "stage3d.soundOn": "音效: 开",
    "stage3d.resetView": "重置视角",
    "stage3d.loading": "正在加载分体式外壳 STL 模型…",
    "stage3d.hint": "空白处拖拽微转视角 · 旋钮上拖拽/滚轮旋转、点击按压 · 直接点击白色键帽",

    "qb.knobs": "EC11 旋钮（左 → 右）",
    "qb.keys": "机械按键（上 → 下）",
    "qb.e3b3": "E3 设备 / B3 闭麦",
    "qb.e2b1": "E2 音量 / B1 静音",
    "qb.e1b2": "E1 亮度 / B2 自动",
    "qb.b6": "🔥 B6 手动息屏",
    "qb.b5": "科 B5 自动息屏",
    "qb.b4": "大 B4 功耗/占用",

    "stage2d.label": "2D 电脑屏幕 · Win11 实时联动",
    "stage2d.statusOn": "显示器亮起",
    "stage2d.statusOff": "显示器已熄灭",

    "win.idle": "空闲",
    "win.preview": "预览标签中",
    "win.sleeping": "已息屏",
    "win.kbd": "K87S 键盘灯光",
    "win.kbdOn": "亮 · 冰蓝联动",
    "win.kbdOff": "灭 · 随屏联动",
    "win.display": "显示器 / 息屏",
    "win.displayOnAuto": "亮 · 自动息屏开",
    "win.displayOnNoAuto": "亮 · 自动息屏关",
    "win.displayOffManual": "灭 · 手动息屏",
    "win.displayOffAuto": "灭 · 无人超时",
    "win.presence": "LD2410D 人在",
    "win.brightness": "TM1680 亮度",
    "win.sleepManual": "显示器已熄灭（#S,0 · 手动 B6）",
    "win.sleepAuto": "显示器已熄灭（#S,0 · 无人超时）",
    "win.sleepSub": "等待 LD2410D 有人或手动 B6 唤醒…",
    "win.hidWake": "USB HID 鼠标脉冲唤醒主机显示",

    "audio.title": "声音输出与音量",
    "audio.micOn": "麦克风已开启",
    "audio.micMuted": "麦克风已闭麦",

    "env.presence": "LD2410D 人在感应（PB1）",
    "env.present": "有人",
    "env.absent": "无人（10s 后息屏）",
    "env.ambient": "PA0 环境光模拟（ADC 500..2000）",
    "env.dark": "暗",
    "env.bright": "亮",
    "env.dp": "面板状态小数点（DP）",
    "env.dpNone": "全灭",
    "env.dpManual": "行1 手动息屏",
    "env.dpAuto": "行2 自动关",
    "env.dpOff": "行3 熄屏",

    "tour.title": "典型交互场景",
    "tour.s1Title": "旋钮调音量 & 切换输出设备",
    "tour.s1Body":
      "旋转 E2 以 2% 步进调节主音量并在显存行叠加显示 2 秒；点击 B1 静音扬声器，显存行常驻 MUTE。旋转 E3 切换输出设备并显示四位短名（如 HEAD / SPKR / HDMI），电脑屏幕同步滑出 Win11 声音设置面板。",
    "tour.s2Title": "占用率 ⇄ 功耗切换与 2 秒预览",
    "tour.s2Role": "B4（「大」键帽）· 14 段数码管",
    "tour.s2Body":
      "按下 B4 后，六格数码管先整屏显示 2 秒目标标签（如 ULT% / POW / RAM / VRAM），随后切换右列 CPU 与 GPU 的数值类型；预览期间再次按下自动忽略，叠加提示暂时让位。",
    "tour.s3Title": "人在感应息屏与 USB HID 鼠标唤醒",
    "tour.s3Body":
      "LD2410D 输出无人电平持续达到延时（默认 10 秒）后，面板写入全空白帧并发送 #S,0 熄灭电脑显示器，同时联动 K87S 键盘熄灯；重新感应到人时立刻亮起，并通过 USB HID 鼠标接口发出微动脉冲唤醒主机。",
    "tour.s4Title": "PA0 光敏电阻自动 PWM 调光",
    "tour.s4Body":
      "两颗按键之间的细小窗口直接露出光敏电阻，经 EMA 滤波将环境光映射至 1..10 档 TM1680 PWM 亮度。旋转 E1 会自动退出 AUTO 并切为手动档，点击 B2 在 AUTO（显示 AUTO）与 MANUAL 之间切换。",

    "arch.title": "系统架构与实拍对照",
    "arch.wpf": "Core Audio · DPMS · 游戏检测",
    "arch.capHw": "实物成品：分体式 3D 打印外壳、黑色亚克力前窗、滚花铝旋钮与白色球帽按键。",
    "arch.capSw": "C# WPF 上位机：状态总览、串口自动重连、人在与熄屏联动事件日志。",

    "spec.title": "按键与硬件规格",
    "spec.mappingTitle": "旋钮与按键映射",
    "spec.mappingSub": "3 × EC11 + 6 × 按键",
    "spec.e3": "输出设备 / 麦克风闭麦",
    "spec.e2": "主音量 ±2% / 扬声器静音",
    "spec.e1": "亮度 1..10 / AUTO⇄MAN",
    "spec.b6": "手动息屏开关",
    "spec.b5": "自动息屏开关（默认开）",
    "spec.b4": "占用率 ⇄ 功耗（2s 预览）",
    "spec.hwTitle": "结构与主要器件",
    "spec.hwSub": "分体式打印 + 双 TM1680",
    "spec.hw1": "外壳：分体式前面板上下半 + 背板（STEP/STL，CERN-OHL-W-2.0）",
    "spec.hw2": "透光窗：黑色亚克力（6% 透光率）+ 哑光膜",
    "spec.hw3": "主控与供电：STM32F103C8T6 + TLV62568（5V→3.3V）",
    "spec.hw4": "旋钮帽：Ø21.5 × 17 mm 滚花铝合金，6 mm D 型半轴",
    "spec.hw5": "传感器：HLK-LD2410D（OUT→PB1）与光敏电阻（PA0）",
    "spec.repoTitle": "开源资料与许可",
    "spec.linkPcb": "PCB/ — 原理图、Gerber、BOM、CPL",
    "spec.linkCase": "外壳/ — 分体与一体式 STEP/STL",
    "spec.linkFw": "Program/ — STM32F103 固件源码",
    "spec.linkApp": "K87SPanel/ — C# WPF 上位机",
    "spec.linkDocs": "docs/ — 协议与控制服务文档",

    "footer.disclaimer":
      "本项目为非官方开源个人作品，与 MCHOSE / STMicroelectronics 无官方关联。当前网页为前端交互模拟展示，不访问本机硬件或串口。",

    "callout.e3": "E3 设备",
    "callout.e2": "E2 音量",
    "callout.e1": "E1 亮度",
    "callout.b6": "B6 息屏",
    "callout.b5": "B5 自动",
    "callout.b4": "B4 功耗",
    "callout.ldr": "光敏",
    "callout.kbd": "K87S",

    "amb.veryDark": "昏暗",
    "amb.dim": "柔和",
    "amb.normal": "明亮",
    "amb.bright": "强光",
    "countdown.present": "有人",
    "countdown.paused": "无人（自动已关）",
    "countdown.manual": "手动息屏中",
    "countdown.off": "无人 · 已熄屏",
    "countdown.sec": (s) => `无人 · ${s}s 后息屏`,
  },

  en: {
    "hero.eyebrow": "OPEN HARDWARE · STM32F103 · USB CDC + HID",
    "hero.title": "Desktop Telemetry Panel<br />& Presence Controller",
    "hero.subtitle":
      "Dual TM1680 red 14-segment displays for live PC telemetry, paired with three knurled aluminum EC11 knobs and mechanical keys controlling Windows audio, display power, and K87S keyboard lighting.",
    "hero.ctaDemo": "Try Interactive Demo",
    "hero.ctaRepo": "GitHub Repository",
    "hero.ctaHome": "Personal Homepage",

    "sandbox.title": "Interactive 3-Way Linkage Sandbox",
    "sandbox.simNotice":
      "Browser-side simulation using the real split-enclosure STL files (upper/lower front + backplate) and firmware state machine. No hardware required.",

    "stage3d.label": "3D Hardware Desk · Panel + K87S Keyboard",
    "stage3d.labels": "Labels",
    "stage3d.soundOff": "Audio: Off",
    "stage3d.soundOn": "Audio: On",
    "stage3d.resetView": "Reset View",
    "stage3d.loading": "Loading split-enclosure STL meshes…",
    "stage3d.hint": "Drag background to orbit · Drag/scroll knobs & click to press · Click white keycaps",

    "qb.knobs": "EC11 Knobs (Left → Right)",
    "qb.keys": "Mechanical Keys (Top → Bottom)",
    "qb.e3b3": "E3 Device / B3 Mic",
    "qb.e2b1": "E2 Volume / B1 Mute",
    "qb.e1b2": "E1 Bright / B2 Auto",
    "qb.b6": "🔥 B6 Manual Off",
    "qb.b5": "科 B5 Auto Sleep",
    "qb.b4": "大 B4 Power / Load",

    "stage2d.label": "2D PC Monitor · Live Win11 Sync",
    "stage2d.statusOn": "Monitor On",
    "stage2d.statusOff": "Monitor Off",

    "win.idle": "Idle",
    "win.preview": "Label Preview",
    "win.sleeping": "Sleeping",
    "win.kbd": "K87S Lighting",
    "win.kbdOn": "ON · Ice Blue Sync",
    "win.kbdOff": "OFF · Synced to Sleep",
    "win.display": "Display / DPMS",
    "win.displayOnAuto": "ON · Auto-sleep On",
    "win.displayOnNoAuto": "ON · Auto-sleep Off",
    "win.displayOffManual": "OFF · Manual",
    "win.displayOffAuto": "OFF · Away Timeout",
    "win.presence": "LD2410D Presence",
    "win.brightness": "TM1680 PWM",
    "win.sleepManual": "Display Off (#S,0 · Manual B6)",
    "win.sleepAuto": "Display Off (#S,0 · Away Timeout)",
    "win.sleepSub": "Waiting for LD2410D presence or B6 press…",
    "win.hidWake": "USB HID mouse wake pulse sent",

    "audio.title": "Output Device & Volume",
    "audio.micOn": "Microphone active",
    "audio.micMuted": "Microphone muted",

    "env.presence": "LD2410D Presence (PB1)",
    "env.present": "Occupied",
    "env.absent": "Away (10s timeout)",
    "env.ambient": "PA0 Ambient Light (ADC 500..2000)",
    "env.dark": "Dark",
    "env.bright": "Bright",
    "env.dp": "Status Decimal Points (DP)",
    "env.dpNone": "All off",
    "env.dpManual": "R1 Manual Off",
    "env.dpAuto": "R2 Auto Off",
    "env.dpOff": "R3 Blanked",

    "tour.title": "Interaction Scenarios",
    "tour.s1Title": "Volume & Audio Output Switching",
    "tour.s1Body":
      "Rotate E2 for ±2% volume steps with a 2 s overlay on the VRAM row; click B1 to hold a persistent MUTE indicator. Rotate E3 to cycle audio output endpoints with 4-character short names (HEAD / SPKR / HDMI) while the Win11 audio flyout slides open.",
    "tour.s2Title": "Load ⇄ Power Toggle with 2 s Preview",
    "tour.s2Role": "B4 ('大' Keycap) · 14-Segment LED",
    "tour.s2Body":
      "Pressing B4 displays target labels across all six cells for 2 seconds (ULT% / POW / RAM / VRAM) before switching the right-hand CPU and GPU metrics. Repeat presses during preview are ignored.",
    "tour.s3Title": "Presence Sleep & USB HID Mouse Wake",
    "tour.s3Body":
      "When LD2410D reads away past the timeout (10 s default), the panel blanks, sends #S,0 to sleep the monitor, and turns off K87S lighting. Returning immediately wakes the panel and emits a gentle USB HID mouse pulse.",
    "tour.s4Title": "PA0 Photoresistor Auto PWM Dimming",
    "tour.s4Body":
      "The exposed LDR window between the top two keys drives an EMA-filtered 1..10 TM1680 brightness curve. Turning E1 drops out of AUTO into manual control; clicking B2 toggles AUTO ⇄ MANUAL.",

    "arch.title": "Architecture & Hardware Photos",
    "arch.wpf": "Core Audio · DPMS · Game Detect",
    "arch.capHw": "Physical build: split 3D-printed shell, 6% smoked acrylic, knurled aluminum knobs, and spherical keycaps.",
    "arch.capSw": "C# WPF host app: status overview, COM auto-reconnect, presence and display sleep event log.",

    "spec.title": "Controls & Hardware Specs",
    "spec.mappingTitle": "Knob & Key Mapping",
    "spec.mappingSub": "3 × EC11 + 6 × Tactile",
    "spec.e3": "Output device / Mic mute",
    "spec.e2": "Master vol ±2% / Spkr mute",
    "spec.e1": "Brightness 1..10 / AUTO⇄MAN",
    "spec.b6": "Manual screen off toggle",
    "spec.b5": "Auto-sleep toggle (on by default)",
    "spec.b4": "Load ⇄ Power (2 s preview)",
    "spec.hwTitle": "Mechanical & Electronics",
    "spec.hwSub": "Split Print + Dual TM1680",
    "spec.hw1": "Shell: Split front upper/lower + backplate (STEP/STL, CERN-OHL-W-2.0)",
    "spec.hw2": "Window: Smoked black acrylic (6% transmittance) + matte film",
    "spec.hw3": "MCU & Power: STM32F103C8T6 + TLV62568 (5V→3.3V)",
    "spec.hw4": "Knobs: Ø21.5 × 17 mm knurled aluminum, 6 mm D-shaft",
    "spec.hw5": "Sensors: HLK-LD2410D (OUT→PB1) & LDR photoresistor (PA0)",
    "spec.repoTitle": "Open Source Files & Licenses",
    "spec.linkPcb": "PCB/ — Schematics, Gerber, BOM, CPL",
    "spec.linkCase": "外壳/ — Split & unibody STEP/STL",
    "spec.linkFw": "Program/ — STM32F103 firmware",
    "spec.linkApp": "K87SPanel/ — C# WPF host app",
    "spec.linkDocs": "docs/ — Protocol & service docs",

    "footer.disclaimer":
      "Unofficial open-source project not affiliated with MCHOSE or STMicroelectronics. This page is a client-side interactive simulation and does not access local hardware or serial ports.",

    "callout.e3": "E3 Dev",
    "callout.e2": "E2 Vol",
    "callout.e1": "E1 Bri",
    "callout.b6": "B6 Sleep",
    "callout.b5": "B5 Auto",
    "callout.b4": "B4 Mode",
    "callout.ldr": "LDR",
    "callout.kbd": "K87S",

    "amb.veryDark": "Dark",
    "amb.dim": "Dim",
    "amb.normal": "Normal",
    "amb.bright": "Bright",
    "countdown.present": "Occupied",
    "countdown.paused": "Away (auto off)",
    "countdown.manual": "Manual sleep",
    "countdown.off": "Away · Off",
    "countdown.sec": (s) => `Away · ${s}s to sleep`,
  },
};

let currentLang = localStorage.getItem("k87s-lang") || "zh";

export function getLang() {
  return currentLang;
}

export function t(key, ...args) {
  const dict = MESSAGES[currentLang] || MESSAGES.zh;
  const val = dict[key] ?? MESSAGES.zh[key] ?? key;
  return typeof val === "function" ? val(...args) : val;
}

export function setLang(lang) {
  currentLang = lang === "en" ? "en" : "zh";
  localStorage.setItem("k87s-lang", currentLang);
  document.documentElement.lang = currentLang === "zh" ? "zh-CN" : "en";
  applyTranslations();
  window.dispatchEvent(new CustomEvent("langchange", { detail: currentLang }));
}

export function applyTranslations() {
  document.querySelectorAll("[data-i18n]").forEach((el) => {
    const key = el.getAttribute("data-i18n");
    const val = t(key);
    if (typeof val === "string") {
      if (val.includes("<br")) {
        el.innerHTML = val;
      } else {
        el.textContent = val;
      }
    }
  });
  const langBtn = document.getElementById("lang-toggle");
  if (langBtn) {
    langBtn.textContent = currentLang === "zh" ? "EN" : "中";
  }
}
