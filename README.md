# 语音键盘鼠标：电脑语音输入、发消息、切窗口 · Bluetooth Voice Key (`v0.3.2`)

> 把 **FoloToy AI PASSPORT**（Standard 与 Motion 通用）变成电脑的蓝牙语音键盘鼠标：支持 **Mac & Windows**，按住语音输入、一键发送消息、长按切换电脑应用窗口，提供 **中文默认版 (`v0.3.2`)** 与 **英文默认版 (`v0.3.2-en`)** 双语言构建。
>
> Turn **FoloToy AI PASSPORT** (Standard & Motion) into a Bluetooth voice key & app switcher for **Mac & Windows** — dictate hands-free, send messages in one tap, and switch computer windows without installing any desktop software. Available in **Chinese (`v0.3.2`)** and **English (`v0.3.2-en`)** builds.

<p align="center">
  <img src="assets/cover-cn-3x4.png" alt="小花语音键封面" width="260" />
  <img src="assets/cover-en-3x4.png" alt="Flower Voice Key Cover" width="260" />
</p>

## 功能亮点 / Highlights

- **桌面蓝牙语音按键 · Bluetooth Voice Key**：通过标准蓝牙键盘协议连接电脑（名称 `AI Passport Voice`），**无需配网、无需安装电脑端驱动或客户端**，直接使用电脑麦克风收音。
- **3 种语音方案 · 3 Computer Voice Profiles**：
  - **系统自带 / Built-in**：Mac 听写（双击右 `Option`）/ Windows 语音输入（`Win + H`），零软件安装即可开说。
  - **微信输入法 / WeType**：Mac 右 `Shift` / Windows `Ctrl + Win`。
  - **AI 语音工具 / AI Voice**（Wispr / Typeless / 豆包输入法等）：Mac 右 `Option` / Windows `Ctrl + Win`。
- **2 种说话模式 · 2 Talk Modes**：
  - **长按说话 / Hold-to-Talk**：长按上键（≥ 260ms）开说，松开自动停（即使息屏也能直接长按无缝开说）。
  - **点按开关 / Tap-to-Toggle**：短按上键开始说话，再按一次结束说话。
- **主页 4 动作同一层级 · Unified 4-Action Quiet Flower Home**：
  - **上键（Top）**：说话（长按 / 点按切换）
  - **中键（Mid）**：一键发送消息（`Enter` / `Cmd+Enter` 或 `Ctrl+Enter` / `关闭`，说话期间锁定防误发）
  - **长按下键（Hold Bottom ≥ 360ms）**：呼出电脑应用切换栏（Mac `Cmd + Tab` 且确认时自动还原最小化窗口并切至前台 / Windows `Alt + Tab`）；上键选上一个、中键选下一个、下键确认、长按下键或 12 秒无操作自动 `Esc` 取消不卡键
  - **短按下键（Tap Bottom）**：进入「模式与省电设置」与 6 步开机引导重看
- **安静小花与三阶段省电 · Quiet Flower & Multi-Stage Power Saving**：
  - 3 档背光亮度（`20%` / `50%` / `85%`），设置自动断电保存。
  - 15 秒无操作降至 `8%` 微亮并暂停动画；45 秒无操作自动息屏（背光关闭 + 屏幕休眠），**蓝牙持续保持在线不断连**；按任意键瞬间唤醒。
  - 底层开启 ESP32-C3 BLE Modem Sleep（Mode 1, Main XTAL）、CPU DFS（40–160 MHz）、LEDC XTAL 无闪烁调光及低功耗蓝牙连接参数协商。

## 界面预览 / Screen Previews

### 中文版 (`v0.3.2`)
![CN Preview Sheet](assets/v0.3.2-preview-sheet.png)

### English Edition (`v0.3.2-en`)
![EN Preview Sheet](assets/v0.3.2-en-preview-sheet.png)

## 实体三键速查 / Button Reference

| 按键 / Button | 小花主页 / Home | 切应用模式 / App Switcher | 引导与设置 / Guide & Settings |
| --- | --- | --- | --- |
| **上键 (Top)** | 长按说话（或点按开/关）<br/>Hold to talk (or tap start/stop) | 上一个应用 (`Shift+Tab`)<br/>Previous app | 上一项 / 上一步<br/>Previous item / step |
| **中键 (Mid)** | 一键发送消息<br/>Send message | 下一个应用 (`Tab`)<br/>Next app | 下一项 / 下一步<br/>Next item / step |
| **下键 (Bottom)** | **短按**：设置<br/>**长按**：切换电脑应用<br/>**Tap**: Settings · **Hold**: Switch Apps | **短按**：确认切前台<br/>**长按**：取消 (`Esc`)<br/>**Tap**: Confirm · **Hold**: Cancel | **短按**：确认 / 切换<br/>**长按**：直接回主页<br/>**Tap**: Confirm · **Hold**: Home |

## 预编译下载 / Prebuilt Releases

前往 [GitHub Releases (`v0.3.2`)](https://github.com/arraylee/ai-passport-voice-button/releases/tag/v0.3.2) 下载已校验的二进制文件：

- **中文默认版 / Chinese Default (`v0.3.2`)**
  - `voice-button-v0.3.2-web-0x0.bin` — 网页刷机单文件（从 `0x0` 写入）
  - `voice-button-v0.3.2-partitions.zip` — 分段生产包（含 `bootloader.bin`、`partition-table.bin`、`passport_voice_button.bin`、`flasher_args.json`、`firmware-manifest.json`、`SHA256SUMS`）
- **英文默认版 / English Default (`v0.3.2-en`)**
  - `voice-button-v0.3.2-en-web-0x0.bin` — Web flasher merged binary (flash from `0x0`)
  - `voice-button-v0.3.2-en-partitions.zip` — Segmented production package with manifest and SHA-256 checksums

## 本地编译与测试 / Build & Test

需要 **ESP-IDF v5.5+**（目标芯片 `esp32c3`）。

```bash
# 1. 运行主机状态机单元测试 / Run host state-machine unit tests
cc -std=c11 -Wall -Wextra -Werror -Imain main/app_state.c host_test/test_app_state.c -o /tmp/test_app_state && /tmp/test_app_state

# 2. 编译并打包中文默认版 / Build & package Chinese default edition
idf.py set-target esp32c3
idf.py build
python3 tools/package.py --lang zh

# 3. 独立编译并打包英文默认版 / Build & package isolated English default edition
idf.py -B build-en -DVOICE_BUTTON_LANG=en build
python3 tools/package.py --lang en
```

> 如需重新生成字库（修改界面文案后），将思源黑体放到 `assets/fonts/SourceHanSansSC-Medium.otf`（或通过 `--font` 指定字体路径），运行：
> `python3 tools/make_font.py --lang zh` 或 `python3 tools/make_font.py --lang en`。

## 分区与刷写安全 / Partition & Flash Safety

- **严禁执行整片擦除 (`erase-flash`)**：设备身份分区位于 `0x356000..0x359fff`（16 KB），必须完整保留。
- 专用配置分区位于 `0x310000..0x315fff`（24 KB，`cfg_v4` CRC16 校验），升级时保留配置与蓝牙绑定。
- 合并网页固件仅覆盖 `0x0` 至 App 末尾（中文版 `1,134,960` 字节，英文版 `1,030,448` 字节），距离受保护身份区保留超过 **2.36 MB** 安全余量。
- 实测状态：中文版 `v0.3.2` 已在真机与 macOS 蓝牙环境下完成刷写、身份区前后哈希比对与真机配对联调；Windows 端使用标准 HID `Win+H` / `Ctrl+Win` / `Alt+Tab` 协议映射，待真机回归实测。

## License

[MIT License](LICENSE)
