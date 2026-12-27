export const MESSAGES = {
  zh: {
    "nav.project": "桌面性能监测屏",
    "nav.demo": "交互演示",
    "nav.photos": "实物对照",
    "nav.specs": "规格与开源",

    "hero.title": "桌面性能监测屏 & 人在联动控制器",
    "hero.ctaRepo": "GitHub",
    "hero.ctaHome": "个人主页",

    "stage3d.label": "3D 硬件台面",
    "stage3d.idleHint": "背景左键旋转/滚轮缩放 · 旋钮滚轮或左/右键拖动调节、左键按压 · 点击键帽",
    "stage3d.labels": "显示标注",
    "stage3d.resetView": "重置视角",
    "stage3d.loading": "加载 3D 外壳模型中…",

    "ctrl.device": "音频输出",
    "ctrl.micToggle": "闭麦",
    "ctrl.micMuted": "已闭麦",
    "ctrl.volume": "系统音量",
    "ctrl.muteToggle": "静音",
    "ctrl.muted": "已静音",
    "ctrl.brightness": "面板亮度",
    "ctrl.autoBriToggle": "自动",
    "ctrl.autoBriOn": "自动中",
    "ctrl.autoBriManual": "切回自动",
    "ctrl.briAutoVal": (n) => `自动 ${n}`,
    "ctrl.briManVal": (n) => `手动 ${n}`,
    "ctrl.manualSleep": "立即息屏",
    "ctrl.autoSleep": "无人自动息屏",
    "ctrl.dataMode": "功耗 / 占用率",
    "ctrl.stateAwake": "亮屏中",
    "ctrl.stateSleeping": "已息屏",
    "ctrl.stateOn": "已开启",
    "ctrl.stateOff": "已关闭",
    "ctrl.modePower": "当前: 功耗 W",
    "ctrl.modeLoad": "当前: 占用 %",
    "ctrl.modePreview": "切换预览中…",

    "hover.e3": "左旋钮 · 音频输出 — 滚轮或拖动切设备（不缩放），左键点击闭麦",
    "hover.e2": "中旋钮 · 系统音量 — 滚轮或拖动调音量（不缩放），左键点击静音",
    "hover.e1": "右旋钮 · 面板亮度 — 滚轮或拖动调亮度（不缩放），左键点击切自动",
    "hover.b6": "上键 · 立即息屏 — 点击手动熄灭或唤醒屏幕与键盘灯",
    "hover.b5": "中键 · 自动息屏 — 点击开关无人离开自动息屏",
    "hover.b4": "下键 · 功耗/占用 — 点击切换功耗 (W) 与占用率 (%)",
    "hover.ldr": "环境光传感器 — 自动感应室内明暗调节亮度",

    "callout.e3": "音频输出 / 闭麦",
    "callout.e2": "系统音量 / 静音",
    "callout.e1": "面板亮度 / 自动",
    "callout.b6": "上键 · 立即息屏",
    "callout.b5": "中键 · 自动息屏",
    "callout.b4": "下键 · 功耗/占用",
    "callout.ldr": "光敏调光",
    "callout.kbd": "键盘背光联动",

    "stage2d.label": "电脑实时联动",
    "stage2d.audioBtn": "声音面板",
    "stage2d.statusOn": "显示器亮起",
    "stage2d.statusOff": "显示器已熄灭",

    "win.idle": "空闲",
    "win.preview": "标签预览",
    "win.sleeping": "已息屏",
    "win.kbd": "K87S 键盘灯",
    "win.kbdOn": "亮 · 冰蓝联动",
    "win.kbdOff": "灭 · 随屏熄灭",
    "win.display": "显示器联动",
    "win.displayOnAuto": "亮 · 自动息屏开",
    "win.displayOnNoAuto": "亮 · 自动息屏关",
    "win.displayOffManual": "灭 · 手动息屏",
    "win.displayOffAuto": "灭 · 无人超时",
    "win.presence": "人在雷达",
    "win.brightness": "数码管亮度",
    "win.briVal": (auto, n) => `${auto ? "自动" : "手动"} · ${n}/10`,
    "win.recentEvents": "最近联动事件",
    "win.sleepManual": "显示器已熄灭（手动息屏）",
    "win.sleepAuto": "显示器已熄灭（无人离开超时）",
    "win.sleepSub": "返回座位或再次点击上键即可唤醒",
    "win.hidWake": "USB HID 鼠标微动唤醒显示",

    "audio.title": "声音输出与音量",
    "audio.micOn": "麦克风已开启",
    "audio.micMuted": "麦克风已闭麦",

    "env.presence": "桌面人在感应",
    "env.present": "有人在座",
    "env.absent": "离开座位（10s 后息屏）",
    "env.ambient": "室内环境光线",
    "env.dark": "昏暗",
    "env.bright": "明亮",
    "env.dp": "数码管右侧状态点",
    "env.dpNone": "全灭",
    "env.dpManual": "行1 手动息屏",
    "env.dpAuto": "行2 自动关",
    "env.dpOff": "行3 熄屏",

    "ref.title": "实物与上位机对照",
    "ref.capHw": "硬件成品：分体式 3D 打印外壳、6% 透光黑亚克力前窗、滚花铝旋钮与机械键帽",
    "ref.capSw": "C# WPF 上位机：设备状态监控、串口重连与人在熄屏事件日志",

    "spec.title": "按键映射与开源资料",
    "spec.mappingTitle": "旋钮与按键功能表",
    "spec.mappingSub": "旋转 / 点击完整对照",
    "spec.k1Name": "左旋钮 · 音频输出",
    "spec.k1Desc": "旋转切设备 / 按下闭麦",
    "spec.k2Name": "中旋钮 · 系统音量",
    "spec.k2Desc": "旋转调音量 ±2% / 按下静音",
    "spec.k3Name": "右旋钮 · 面板亮度",
    "spec.k3Desc": "旋转调亮度 1–10 / 按下切自动",
    "spec.k4Name": "上键 · 立即息屏",
    "spec.k4Desc": "手动熄灭或唤醒屏幕与键盘灯",
    "spec.k5Name": "中键 · 自动息屏",
    "spec.k5Desc": "开关无人离开 10s 自动息屏",
    "spec.k6Name": "下键 · 功耗/占用",
    "spec.k6Desc": "2 秒整屏预览后切换 W / %",

    "spec.archTitle": "系统联动架构",
    "arch.wpf": "Core Audio · DPMS",

    "spec.repoTitle": "开源仓库目录",
    "spec.linkPcb": "PCB/ — 原理图、Gerber、BOM、CPL ↗",
    "spec.linkCase": "外壳/ — 分体与一体式 STEP / STL ↗",
    "spec.linkFw": "Program/ — STM32F103 固件源码 ↗",
    "spec.linkApp": "K87SPanel/ — C# WPF 上位机 ↗",
    "spec.linkDocs": "docs/ — 协议与控制服务文档 ↗",

    "spec.hwTitle": "核心硬件参数",
    "spec.hw1": "外壳：分体式前面板上下半 + 背板（3D 打印 STL/STEP）",
    "spec.hw2": "显示窗：双 TM1680 红光米字管 + 6% 透光黑亚克力哑光膜",
    "spec.hw3": "主控供电：STM32F103C8T6 + TLV62568 降压（5V → 3.3V）",
    "spec.hw4": "旋钮：Ø21.5 × 17 mm 滚花铝合金 EC11 编码器 × 3",
    "spec.hw5": "传感：HLK-LD2410D 毫米波雷达 + 光敏电阻自动调光",

    "footer.copy": "© 2026 Wu Haoyang · 个人独立开源项目，与任何品牌方无关联，当前页面为纯前端交互演示",
    "footer.home": "个人主页 ↗",

    "amb.veryDark": "昏暗",
    "amb.dim": "柔和",
    "amb.normal": "明亮",
    "amb.bright": "强光",
    "amb.readout": (label, bri) => `${label} · 亮度 ${bri}/10`,
    "amb.settling": (label, cur, dst, sec) => `${label} · ${cur}→${dst}/10 (${sec}s 防抖)`,
    "countdown.present": "有人在座",
    "countdown.paused": "离开（自动已关）",
    "countdown.manual": "手动息屏中",
    "countdown.off": "离开 · 已熄屏",
    "countdown.sec": (s) => `离开 · ${s}s 后息屏`,
  },

  en: {
    "nav.project": "Desktop Telemetry Panel",
    "nav.demo": "Interactive Demo",
    "nav.photos": "Build & App",
    "nav.specs": "Specs & Files",

    "hero.title": "Desktop Telemetry Panel & Presence Controller",
    "hero.ctaRepo": "GitHub",
    "hero.ctaHome": "Homepage",

    "stage3d.label": "3D Hardware Desk",
    "stage3d.idleHint": "Drag scene to orbit · Scroll or drag knobs · Click keycaps",
    "stage3d.labels": "Labels",
    "stage3d.resetView": "Reset View",
    "stage3d.loading": "Loading 3D enclosure STL…",

    "ctrl.device": "Audio Output",
    "ctrl.micToggle": "Mic Mute",
    "ctrl.micMuted": "Mic Muted",
    "ctrl.volume": "System Volume",
    "ctrl.muteToggle": "Mute",
    "ctrl.muted": "Muted",
    "ctrl.brightness": "LED Brightness",
    "ctrl.autoBriToggle": "Auto",
    "ctrl.autoBriOn": "Auto On",
    "ctrl.autoBriManual": "Set Auto",
    "ctrl.briAutoVal": (n) => `Auto ${n}`,
    "ctrl.briManVal": (n) => `Man ${n}`,
    "ctrl.manualSleep": "Sleep Now",
    "ctrl.autoSleep": "Auto-Sleep",
    "ctrl.dataMode": "Power / Load",
    "ctrl.stateAwake": "Awake",
    "ctrl.stateSleeping": "Sleeping",
    "ctrl.stateOn": "Enabled",
    "ctrl.stateOff": "Disabled",
    "ctrl.modePower": "Mode: Power W",
    "ctrl.modeLoad": "Mode: Load %",
    "ctrl.modePreview": "Previewing…",

    "hover.e3": "Left Knob · Audio Output — Scroll or drag to switch device, click to mute mic",
    "hover.e2": "Center Knob · Volume — Scroll or drag for volume, click to mute speaker",
    "hover.e1": "Right Knob · Brightness — Scroll or drag to dim LEDs, click to toggle Auto",
    "hover.b6": "Top Key · Sleep Now — Click to sleep or wake monitor & keyboard lights",
    "hover.b5": "Mid Key · Auto-Sleep — Click to toggle away-timeout sleep",
    "hover.b4": "Bot Key · Power / Load — Click to switch between Power (W) and Load (%)",
    "hover.ldr": "Ambient Light Sensor — Automatically adjusts LED brightness",

    "callout.e3": "Output / Mic",
    "callout.e2": "Volume / Mute",
    "callout.e1": "Brightness / Auto",
    "callout.b6": "Top · Sleep Now",
    "callout.b5": "Mid · Auto-Sleep",
    "callout.b4": "Bot · Power / Load",
    "callout.ldr": "Light Sensor",
    "callout.kbd": "Keyboard Backlight Sync",

    "stage2d.label": "PC Live Sync",
    "stage2d.audioBtn": "Audio Panel",
    "stage2d.statusOn": "Display On",
    "stage2d.statusOff": "Display Off",

    "win.idle": "Idle",
    "win.preview": "Label Preview",
    "win.sleeping": "Sleeping",
    "win.kbd": "K87S Lighting",
    "win.kbdOn": "ON · Ice Blue Sync",
    "win.kbdOff": "OFF · Synced",
    "win.display": "Display Power",
    "win.displayOnAuto": "ON · Auto-sleep On",
    "win.displayOnNoAuto": "ON · Auto-sleep Off",
    "win.displayOffManual": "OFF · Manual",
    "win.displayOffAuto": "OFF · Away Timeout",
    "win.presence": "Presence Radar",
    "win.brightness": "LED Brightness",
    "win.briVal": (auto, n) => `${auto ? "Auto" : "Manual"} · ${n}/10`,
    "win.recentEvents": "Recent Events",
    "win.sleepManual": "Display Off (Manual Sleep)",
    "win.sleepAuto": "Display Off (Away Timeout)",
    "win.sleepSub": "Return to desk or press the top key to wake",
    "win.hidWake": "USB HID mouse wake pulse sent",

    "audio.title": "Output Device & Volume",
    "audio.micOn": "Microphone active",
    "audio.micMuted": "Microphone muted",

    "env.presence": "Desk Presence Radar",
    "env.present": "At Desk",
    "env.absent": "Away (10s to sleep)",
    "env.ambient": "Room Ambient Light",
    "env.dark": "Dark",
    "env.bright": "Bright",
    "env.dp": "Right-Column Status Dots",
    "env.dpNone": "All off",
    "env.dpManual": "R1 Manual Off",
    "env.dpAuto": "R2 Auto Off",
    "env.dpOff": "R3 Blanked",

    "ref.title": "Physical Build & Host App",
    "ref.capHw": "Physical build: split 3D-printed shell, 6% smoked acrylic, knurled aluminum knobs, mechanical keys",
    "ref.capSw": "C# WPF host app: live hardware status, COM reconnect, presence & display sleep logs",

    "spec.title": "Control Mapping & Open Source",
    "spec.mappingTitle": "Knob & Key Reference",
    "spec.mappingSub": "Rotate & click mapping",
    "spec.k1Name": "Left Knob · Audio Output",
    "spec.k1Desc": "Turn: switch device / Click: mute mic",
    "spec.k2Name": "Center Knob · Volume",
    "spec.k2Desc": "Turn: volume ±2% / Click: mute speaker",
    "spec.k3Name": "Right Knob · Brightness",
    "spec.k3Desc": "Turn: level 1–10 / Click: toggle Auto",
    "spec.k4Name": "Top Key · Sleep Now",
    "spec.k4Desc": "Toggle display & keyboard sleep manually",
    "spec.k5Name": "Mid Key · Auto-Sleep",
    "spec.k5Desc": "Enable or disable 10s away sleep",
    "spec.k6Name": "Bot Key · Power / Load",
    "spec.k6Desc": "Switch W / % after 2s label preview",

    "spec.archTitle": "System Architecture",
    "arch.wpf": "Core Audio · DPMS",

    "spec.repoTitle": "Repository Directories",
    "spec.linkPcb": "PCB/ — Schematics, Gerber, BOM, CPL ↗",
    "spec.linkCase": "外壳/ — Split & unibody STEP / STL ↗",
    "spec.linkFw": "Program/ — STM32F103 firmware ↗",
    "spec.linkApp": "K87SPanel/ — C# WPF host app ↗",
    "spec.linkDocs": "docs/ — Protocol & service docs ↗",

    "spec.hwTitle": "Hardware Highlights",
    "spec.hw1": "Shell: split upper/lower front + backplate (3D-printed STL/STEP)",
    "spec.hw2": "Display: dual TM1680 red 14-segment LEDs behind 6% matte acrylic",
    "spec.hw3": "MCU & Power: STM32F103C8T6 + TLV62568 buck (5V → 3.3V)",
    "spec.hw4": "Knobs: 3 × Ø21.5 × 17 mm knurled aluminum EC11 encoders",
    "spec.hw5": "Sensors: HLK-LD2410D presence radar + LDR auto-dimming",

    "footer.copy": "© 2026 Wu Haoyang · Independent personal open-source project, not affiliated with any brand. Browser-side interactive demo.",
    "footer.home": "Homepage ↗",

    "amb.veryDark": "Dark",
    "amb.dim": "Dim",
    "amb.normal": "Normal",
    "amb.bright": "Bright",
    "amb.readout": (label, bri) => `${label} · Level ${bri}/10`,
    "amb.settling": (label, cur, dst, sec) => `${label} · ${cur}→${dst}/10 (${sec}s settle)`,
    "countdown.present": "At Desk",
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
      el.textContent = val;
    }
  });
  const langBtn = document.getElementById("lang-toggle");
  if (langBtn) {
    langBtn.textContent = currentLang === "zh" ? "EN" : "中";
  }
}
