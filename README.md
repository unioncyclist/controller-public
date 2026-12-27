# 桌面性能监测屏 — 在线交互演示（`gh-pages`）

本分支存放「桌面性能监测屏与人在感应联动控制器」的纯前端 GitHub Pages 演示站点，无需后端服务或连接硬件即可在浏览器中体验 3D 外壳模型、TM1680 数码管显示、EC11 旋钮/按键操作、人在感应息屏/唤醒及 K87S Panel 桌面联动模拟。

- **在线访问**：[https://unioncyclist.github.io/controller-public/](https://unioncyclist.github.io/controller-public/)
- **主仓库源码与硬件资料**：[`main` 分支](https://github.com/unioncyclist/controller-public/tree/main)（固件、C# WPF 上位机、Python 键盘服务、PCB 与外壳源文件）

## 演示内容

- **3D 硬件台面（Three.js + STL）**：加载实际的分体式外壳 STL 模型（`front-upper.stl`、`front-lower.stl`、`back-plate.stl`），支持拖动旋转视角、滚轮缩放、切换标注与重置视角；可直接在 3D 旋钮上滚动/拖动调节或按压，以及点击三个机械键帽。
- **双 TM1680 14 段数码管模拟**：模拟 CPU/GPU 温度、功耗（W）/占用率（%）切换、内存/显存占用率、右侧状态指示点（手动息屏 / 自动息屏关闭 / 熄屏），以及旋钮操作时的临时覆盖显示。
- **电脑端实时联动模拟**：模拟 `K87S Panel` 上位机窗口、声音面板浮层（输出设备切换、音量与静音、麦克风闭麦）、K87S 键盘背光同步、显示器熄灭与 USB HID 鼠标微动唤醒提示，以及近期联动事件日志。
- **环境与输入模拟**：支持切换「有人在座 / 离开座位（10 秒超时息屏）」模拟 LD2410D 人在感应，拖动室内环境光线滑块模拟光敏自动调光（含 ADC 采样、EMA 平滑与 3 秒防抖流程）。
- **界面与体验**：支持中英文切换（`ZH / EN`）、深色/浅色主题切换（`localStorage` 记忆），以及 Web Audio 旋钮棘轮与按键触感音效。

## 目录结构

| 路径 | 说明 |
|---|---|
| `index.html` | 站点主页面与 Fluent 2 风格布局（无构建工具，直接使用 ES Modules 与 import map） |
| `styles.css` | 深色/浅色主题变量与响应式样式 |
| `js/app.js` | 页面初始化、主题/语言切换与控件事件绑定 |
| `js/state.js` | 控制器、音频、亮度滤波、人在感应与息屏状态机 |
| `js/scene3d.js` | Three.js 场景、STL 外壳加载、旋钮/按键交互与 3D 标注投影 |
| `js/tm1680.js` | 双 TM1680 14 段红光数码管渲染 |
| `js/desktop-ui.js` | 模拟 `K87S Panel` 窗口、声音浮层与联动事件日志 UI |
| `js/audio.js` | Web Audio 触感音效（带限速与动态压缩防削波） |
| `js/i18n.js` | 中英文文案字典与翻译切换 |
| `assets/models/` | 外壳 3D 模型（`front-upper.stl`、`front-lower.stl`、`back-plate.stl`） |
| `assets/images/` | 实物与上位机对照图片（`hardware-demo.jpg`、`software-interface.png`） |
| `vendor/three/` | 本地内置的 Three.js、`OrbitControls` 与 `STLLoader` |
| `.nojekyll` | 禁用 GitHub Pages 的 Jekyll 处理，按静态文件原样发布 |

## 本地预览

站点使用了 ES Modules 和 `fetch` 加载本地 `.stl` 模型，请通过本地 HTTP 服务器打开（不要直接用 `file://` 双击 `index.html`）：

```bash
python -m http.server 8000
```

然后在浏览器访问 `http://localhost:8000/`。

## 说明与许可

- 本页为纯前端交互演示，性能数据、串口状态、人在感应与键盘联动均为浏览器端模拟，不代表真实硬件连接。
- 本分支的 3D 外壳模型（`assets/models/*.stl`）与自研代码/文档沿用仓库对应分区许可，详见 [`main` 分支的许可说明](https://github.com/unioncyclist/controller-public/tree/main#%E8%AE%B8%E5%8F%AFlicense)；`vendor/three/` 为 Three.js 第三方库，适用其原许可。
- 本项目为非官方个人开源项目，与任何品牌方无关联。
