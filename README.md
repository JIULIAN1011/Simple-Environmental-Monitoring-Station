# 简易环境监测站V1.1 / Simple Environmental Monitoring Station V1.1

[中文](#中文) | [English](#english)

## 中文

基于 STM32F103C8T6 的桌面环境监测站，使用 Keil MDK、ST-LINK 和外部 SPI Flash。最终双阈值固件已完成实物和串口快速验收。

## V1.1 · Flash 读取优化与设计创新

**核心思路：从逐条查验转为有效性预索引，再合并连续读事务。**

- **有效记录位图（Validity bitmap）**：启动扫描时根据提交标记、记录类型和 CRC 重建 RAM 位图。每个 16 字节日志槽只需 1 bit；8 个日志扇区共占 256 字节。提交确认后设置对应位，擦除成功后清除该扇区的位图。
- **自适应批量读取（Adaptive batched reads）**：沿位图从最新记录逆向查找，将相邻的有效槽合并为最多 4 条的一次 SPI 连续读（64 字节缓存），跳过无效槽，在 RAM 中逆序输出并再次检查 CRC。
- **组合创新与取舍**：把有效性判断从每次导出前移至启动及写入维护阶段，再以有效槽的连续性决定读长，减少无效数据搬运、地址命令与片选开销。不增加 Flash 元数据写入，不改变旧版记录格式，兼顾掉电恢复、内存约束与向后兼容。

### 成本比值推导：何时合读，何时分读？

将一次读请求的固定开销记为 C_req，将读取一个 16 B 槽的增量开销记为 C_slot。若合读可以减少 ΔN 次请求，却需要额外读取 G 个无效槽，则：

- 读成本近似模型：T ≈ N × C_req + S × C_slot，其中 N 为读请求数，S 为读取槽数（含无效槽）。
- 合读条件：G × C_slot < ΔN × C_req，即 ΔN > G × (C_slot / C_req)。
- 连续记录对照中，同读 320 B，20 次请求与 5 次请求的中位差约 865.7 µs，估算 C_req ≈ 57.7 µs；由批读耗时反推 C_slot ≈ 216.9 µs，成本比值约为 3.76（≈3.8）。这些是当前软硬件配置的经验估计，不是通用 Flash 常数。

因此，额外读一个无效槽，至少要节省四次请求才可能划算；本项目每批最多四槽，即使合并四次单格读也最多节省三次请求。故用位图在运行时直接执行“连续有效则合读，遇无效则跳过”，不必引入除法或额外动态决策成本。该规则来自成本模型与板上对照，而不只是减少 SPI 调用次数的直觉。

### 性能验证（20 条记录，中位耗时）

| 场景 | 对照方案 → 优化方案 | 耗时减少 |
| --- | --- | --- |
| 连续有效记录，逐条读 → 四条批读（10 次/组） | 5.493 → 4.627 ms，SPI 读取 20 → 5 次 | 15.8% |
| 有效/无效槽交替，批读 → 位图 + 批读（10 次/组） | 9.139 → 5.380 ms，数据读取 640 → 320 B | 41.1% |
| 模拟单槽间隔，跨无效槽合读 → 跳过无效槽分读（10 次/组） | 6.913 → 5.377 ms，SPI 读取 10 → 20 次，数据 480 → 320 B | 22.2% |
| 完整 UART 导出（9 次/组，动态日志） | 80.662 → 80.483 ms | 0.2% |

底层读取对比与完整串口导出须区别看待；在连续有效记录场景，位图额外收益很小。实测表明组合方案尤其适合存在无效槽的稀疏日志场景，并非提高 SPI 物理时钟。V1.1 主机测试覆盖启动扫描、成功/失败提交、扇区擦除与读取顺序；板上已完成烧录校验和快速导出。未进行长时间耐久测试。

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
3. 用 Keil 打开 `固件/EnvLogger_BringUp.uvprojx`；确认目标 STM32F103C8 与烧录算法、ST-LINK、SWD 设置。可直接使用 `正式固件/EnvLogger_V1.1_DualAlarm.hex`，也可用工程自行编译。正式固件的 SHA256 记录在同目录。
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

### V1.1 · Flash read optimization and design contribution

**Core idea: replace record-by-record probing with a precomputed validity index and coalesced sequential reads.**

- **Validity bitmap:** Rebuild a RAM bitmap from commit markers, record types and CRC checks during startup. A 16-byte log slot requires one bit; eight log sectors use 256 bytes in total. Set the bit only after a verified commit and clear the sector bitmap after a verified erase.
- **Adaptive batched reads:** Traverse the bitmap newest-first, skip invalid slots and coalesce up to four adjacent valid records into one sequential SPI read (64-byte buffer). Return records in reverse address order and recheck their CRC.
- **Combined design contribution:** Move validity checks to startup and commit-time maintenance, then select read length based on contiguous valid slots. This reduces redundant data transfer, address commands and chip-select overhead without extra on-flash metadata writes or changing the existing record format, preserving backward compatibility and power-loss recovery.

#### Cost-ratio derivation: when to merge reads or split them?

Let C_req denote the fixed cost of a read request and C_slot the incremental cost of reading one 16-byte slot. If merging saves ΔN requests but fetches G additional invalid slots:

- Approximate read cost: T ≈ N × C_req + S × C_slot, where N is request count and S is the number of slots read (including invalid slots).
- Merge only if G × C_slot < ΔN × C_req, i.e. ΔN > G × (C_slot / C_req).
- In the contiguous-record test, reading the same 320 B with 20 versus 5 requests differed by about 865.7 µs in median latency, giving C_req ≈ 57.7 µs. The batched latency implies C_slot ≈ 216.9 µs, so the cost ratio is approximately 3.76 (≈3.8). These are empirical estimates for the current hardware and driver, not universal flash constants.

Reading one extra invalid slot would need to save at least four requests to pay off. With at most four slots per batch, merging four individual reads saves at most three requests. Thus the firmware uses the bitmap to merge consecutive valid slots and skip invalid ones, avoiding runtime division or additional dynamic decision overhead. The rule is grounded in the cost model and on-device comparison rather than merely minimizing request count.

### Measured performance (20 records, median latency)

| Scenario | Baseline → optimized | Latency reduction |
| --- | --- | --- |
| Contiguous records, one-slot → four-slot reads (10 runs/group) | 5.493 → 4.627 ms; 20 → 5 SPI reads | 15.8% |
| Alternating valid/invalid slots, batching → bitmap + batching (10 runs/group) | 9.139 → 5.380 ms; 640 → 320 B read | 41.1% |
| Simulated single-slot gap, read across invalid slots → split reads (10 runs/group) | 6.913 → 5.377 ms; 10 → 20 SPI reads; 480 → 320 B | 22.2% |
| End-to-end UART export (9 runs/group, evolving log) | 80.662 → 80.483 ms | 0.2% |

The measured gains concern the storage read path, not the SPI clock rate. The bitmap adds little benefit to fully contiguous records, while sparse logs benefit substantially. Host checks cover startup scanning, successful and failed commits, sector erase and dump ordering; on-device programming verification and a quick export check passed. Long-duration endurance is not yet tested.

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
3. Open `固件/EnvLogger_BringUp.uvprojx` in Keil and verify the STM32F103C8 target, flash algorithm and ST-LINK/SWD settings. Flash the prebuilt `正式固件/EnvLogger_V1.1_DualAlarm.hex` or build your own firmware. Its SHA256 checksum is provided next to the released HEX file.
4. Power on the board, check the OLED, switch threshold modes with the button, adjust with the encoder and test both alerts. Do not erase the external flash data area.

### Serial interface (UART)

Select the CH340 COM port in Device Manager. Use 115200 baud, 8N1, and terminate commands with a newline.

- `status`: real-time ADC readings, relative light level, low-light threshold and alarm, flash status, and record count.
- `temp`: estimated temperature, calibration point, assumed Beta and OLED acknowledgement.
- `dump 20`: 20 most recent raw CSV records; `dump_temp 20`: CSV with calibration ID and estimated temperature. Valid counts are 1–100. `END` marks completion. `uptime_s` is seconds since the corresponding boot, not wall-clock time.

### Verification and notes

See the [acceptance report](验收/V1验收记录.md), [temperature calibration notes](验收/温度校准记录.md) and recorded CSV files. On-device functionality and power-loss retention were user-confirmed, and the quick UART check passed. Long-duration endurance, full-flash sector rollover and multipoint calibration have not been tested.

The Chinese bitmap glyphs are derived from Noto CJK; the original font license is included. Generated glyphs and the temperature table are already included in the source and do not need to be regenerated for a normal build. Regeneration requires Python, Pillow and the corresponding Noto CJK font. SDK dependencies are supplied by locally installed packs. This project does not grant redistribution rights to third-party materials.
