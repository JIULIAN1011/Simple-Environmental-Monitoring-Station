# 简易环境监测站V1.0 / Simple Environmental Monitoring Station V1.0

[中文](#中文) | [English](#english)

## 中文

基于 STM32F103C8T6 的桌面环境监测站，使用 Keil MDK、ST-LINK 和外部 SPI Flash。最终双阈值固件已完成实物和串口快速验收。

## 功能
- 温度估算、相对光照采集：16 次 ADC 平均，每 250 ms 更新；OLED 中文双列显示。
- 独立按键切换高温、低光阈值；旋钮调节；高温默认 32 ℃（21–36 ℃），低光默认 25%（1–95%）。停转约 2 s 自动保存。
- 超温和低光分别报警，共用蜂鸣器；回差分别为 1 ℃、5 个百分点。
- 外部 W25Q64 保存原始采样与阈值，启动时记录一次，此后每分钟一条；支持掉电恢复和 CSV 导出。
- NTC 温度仅为单点估算（28 ℃/ADC 1864，假设 Beta=3950 K），显示范围约 20–36 ℃；不是精密温度计或安全保护装置。光照为相对百分比（ADC 2200→0%，900→100%），不是 lux。

## 接线（3.3 V 逻辑，共地）
| 模块 | STM32 引脚 |
| --- | --- |
| 热敏 AO / 光敏 AO | PA2 / PA1 |
| SSD1306 OLED SCL / SDA | PB8 / PB9 |
| EC11 A / B | PB0 / PB1，公共端接地按实物确认 |
| 阈值切换按键 | PB10 与 GND，内部上拉 |
| 有源蜂鸣器 | PB12，低电平有效 |
| W25Q64 CS / CLK / DO / DI | PA4 / PA5 / PA6 / PA7 |
| CH340 TXD / RXD / GND | PA10 / PA9 / GND |
| ST-LINK SWDIO / SWCLK | PA13 / PA14，共地 |

先断电接线；确认模块供电、电平及 ST-LINK 是参考输入还是实际电源输出，不并联多路电源；CH340 的 5 V、3.3 V 电源输出不接目标板，只接 TXD、RXD、GND。OLED I²C 若没有板载上拉，SCL/SDA 各用 4.7 kΩ 上拉到 3.3 V。

## 构建与烧录
1. 安装 Keil MDK（验证使用 Arm Compiler 6.24）、Keil STM32F1xx DFP 2.4.1、ARM CMSIS 5.9.0，ST-LINK 驱动。第三方 SDK 不随仓库上传。
2. 在项目根目录运行 `powershell -ExecutionPolicy Bypass -File .\准备Keil环境.ps1 -KeilRoot D:\keil -Build`（按实际安装路径修改）。脚本仅在本地复制依赖并构建，不烧录。生成文件位于 `固件/Build`。
3. 用 Keil 打开 `固件/EnvLogger_BringUp.uvprojx`；确认目标 STM32F103C8 与烧录算法、ST-LINK、SWD 设置。可直接使用 `正式固件/EnvLogger_V1_DualAlarm.hex`，也可用工程自行编译。正式固件的 SHA256 记录在同目录。
4. 上电观察 OLED，按键切换阈值，旋钮调整，分别触发低光与高温报警；不要擦除外部 Flash 存储区。

## 串口（UART）
CH340 串口号以设备管理器为准；115200、8N1，命令以换行结束。
- `status`：实时 ADC、光照、低光阈值、低光报警、Flash 状态及记录数。
- `temp`：估算温度、校准点、Beta 假设及 OLED 应答。
- `dump 20`：最近 20 条原始 CSV；`dump_temp 20`：附校准编号与温度估算的 CSV。数量 1–100，`END` 为结束标记。`uptime_s` 为本次开机秒数，并非实时时钟。

## 验收与说明
见 [验收记录](验收/V1验收记录.md)、[温度校准记录](验收/温度校准记录.md) 与最终实测 CSV。用户已确认实物功能及掉电保存；串口快速验收通过，未做长时间耐久、Flash 写满轮换或多点校准。

中文字模基于 Noto CJK，附原字体许可；固件生成的字模和温度表已经包含在源码中，不需再次生成即可编译。重新生成需要 Python、Pillow 和对应 Noto CJK 字体。SDK 由本地安装包提供；本项目未授予第三方素材的再分发权利。
---

## English

A desktop environmental monitoring station based on the STM32F103C8T6, developed with Keil MDK, ST-LINK and external SPI flash. The final dual-threshold firmware passed on-device functional acceptance and a quick serial verification.

### Features

- Temperature estimation and relative light measurement: 16 ADC samples averaged per channel, refreshed every 250 ms, with a two-column Chinese OLED dashboard.
- A dedicated button selects the high-temperature or low-light threshold. The rotary encoder adjusts the active threshold; settings are automatically saved after about 2 seconds of inactivity. Default limits: 32 °C (21–36 °C) and 25% (1–95%).
- Independent over-temperature and low-light alerts share a buzzer, with hysteresis of 1 °C and 5 percentage points respectively.
- W25Q64 stores thresholds and raw measurements, recording once at startup and once per minute thereafter. Supports power-cycle recovery and CSV export.
- Temperature is a single-point NTC estimate (28 °C at ADC 1864, assumed Beta = 3950 K), with an approximate display range of 20–36 °C. This is not a precision thermometer or a safety-protection device. Relative light is mapped from ADC 2200 (0%) to ADC 900 (100%), not measured in lux.

### Wiring (3.3 V logic, common ground)

| Module | STM32 pins |
| --- | --- |
| Thermistor AO / photoresistor AO | PA2 / PA1 |
| SSD1306 OLED SCL / SDA | PB8 / PB9 |
| EC11 A / B | PB0 / PB1; confirm the common terminal before grounding |
| Threshold selection button | PB10 to GND; internal pull-up |
| Active buzzer | PB12, active low |
| W25Q64 CS / CLK / DO / DI | PA4 / PA5 / PA6 / PA7 |
| CH340 TXD / RXD / GND | PA10 / PA9 / GND |
| ST-LINK SWDIO / SWCLK | PA13 / PA14; common ground |

Disconnect power before wiring. Confirm module voltages and whether the ST-LINK pin is a voltage reference input or a power output; do not connect multiple power supplies in parallel. Connect only CH340 TXD, RXD and GND, leaving its 5 V and 3.3 V supply outputs disconnected from the target board. If the OLED I²C bus has no onboard pull-ups, add a 4.7 kΩ resistor from each signal to 3.3 V.

### Build and flash

1. Install Keil MDK (tested with Arm Compiler 6.24), Keil STM32F1xx DFP 2.4.1, ARM CMSIS 5.9.0 and the ST-LINK driver. Third-party SDK files are not included.
2. From the project root, run `powershell -ExecutionPolicy Bypass -File .\准备Keil环境.ps1 -KeilRoot D:\keil -Build`, adjusting the installation path as needed. This script prepares local dependencies and builds the firmware without flashing. Outputs are written to `固件/Build`.
3. Open `固件/EnvLogger_BringUp.uvprojx` in Keil and verify the STM32F103C8 target, flash algorithm and ST-LINK/SWD settings. Flash the prebuilt `正式固件/EnvLogger_V1_DualAlarm.hex` or build your own firmware. Its SHA256 checksum is provided next to the released HEX file.
4. Power on the board, check the OLED, switch threshold modes with the button, adjust with the encoder and test both alerts. Do not erase the external flash data area.

### Serial interface (UART)

Select the CH340 COM port in Device Manager. Use 115200 baud, 8N1, and terminate commands with a newline.

- `status`: real-time ADC readings, relative light level, low-light threshold and alarm, flash status, and record count.
- `temp`: estimated temperature, calibration point, assumed Beta and OLED acknowledgement.
- `dump 20`: 20 most recent raw CSV records; `dump_temp 20`: CSV with calibration ID and estimated temperature. Valid counts are 1–100. `END` marks completion. `uptime_s` is seconds since the corresponding boot, not wall-clock time.

### Verification and notes

See the [acceptance report](验收/V1验收记录.md), [temperature calibration notes](验收/温度校准记录.md) and recorded CSV files. On-device functionality and power-loss retention were user-confirmed, and the quick UART check passed. Long-duration endurance, full-flash sector rollover and multipoint calibration have not been tested.

The Chinese bitmap glyphs are derived from Noto CJK; the original font license is included. Generated glyphs and the temperature table are already included in the source and do not need to be regenerated for a normal build. Regeneration requires Python, Pillow and the corresponding Noto CJK font. SDK dependencies are supplied by locally installed packs. This project does not grant redistribution rights to third-party materials.
