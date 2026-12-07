# UniXNU pudding

[English](README.md) | 简体中文

小米 17（代号 `pudding`，p11u 系列）的设备支持，SoC 为高通 SM8850（第五代骁龙 8
至尊版）。设备配置使用 [UniXNU](https://github.com/UniXNU/UniXNU)
中的 `ipados-17.7.11-21H461` OS profile。

> **状态：阶段性里程碑达成（2026-12-07）。** 已在零售小米 17（`pudding`）上通过单次
> RAM-only `fastboot boot` 实机跑通 **iPadOS 17.7.11（`21H461`）「Hello」界面与
> Skip Setup 直进 `SpringBoard` 桌面**，且 **8 核 Oryon SMP + SGI 1 IPI**、
> **SCMI PDP0/PDP1 动态调频 + 85°C TSENS 手持温控**、**Synaptics S3910P SPI/GPI
> 触屏 + 边缘手势**、**PMK8850/TLMM 物理按键** 全部实机验收通过。全程零刷写、零切槽、
> 零修改 GPT。

仓库结构参考 [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) 与
[UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common)。

## 设备

| 项目 | 值 |
| --- | --- |
| 设备 | 小米 17，代号 `pudding`，p11u 系列 |
| SoC | 高通 SM8850，八核 Oryon（6 性能核 + 2 超大核） |
| 内存 | 16 GB（实测 `MemTotal` 15,447,504 kB） |
| 屏幕 | 1220x2656，DSC video mode（`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`），60/90/120 Hz |
| 存储 | UFS（只读 668-extent 固定文件根 + 尾部持久日志环） |
| 触摸 | Synaptics S3910P（`S3910VA0A0-15.20`），QUP4 SE0 SPI/GPI DMA（量产多供应商） |
| 按键 | PMK8850 SPMI v8 PON（电源键、音量−）+ TLMM GPIO 101（音量+） |
| GPU | Adreno 840v2，chip ID `0x44050a01` |
| OS profile | `ipados-17.7.11-21H461` |

## 实机里程碑（2026-12-06 — 2026-12-07）

以下均为单次 RAM-only `fastboot boot` 实机验证，结束后安全返回 Android `_a` 槽且日志零回绕（完整日志指标与 SHA-256 见 [docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)）：

| 里程碑 | 候选标识 | 实机验证结果 |
| --- | --- | --- |
| 1. 首次 0 崩溃进入「Hello」 | `e572dbba` | 全系统 0 崩溃（`[PUCRASH-*]=0`），`94` 帧显示 swap 全过（`rej=0`），实机目视确认「Hello」界面 |
| 2. Batch 1+2 外设全通 | `eec46e74` | 8 核 Oryon SMP（`online=8`、`fail=0`、SGI 1 IPI `4746/4744`）、SCMI PDP0/PDP1 Method 2 调频 + 85°C 温控（稳态 `54.0°C`）、Synaptics S3910P 触屏 + `FromEdgeTip` 边缘手势 + PMK8850/TLMM 物理按键全部交互实测通过 |
| 3. Skip Setup + `@3x` 直进桌面 | `a0ad1296` | `pudding_skip_setup=1` 写入 UniXNU 官方 5 份 XML plist + 防息屏（`Setup.app` 0 次启动，直进 `SpringBoard[27]`）、85°C 温控稳压（高负载 `80.3–83.0°C`）、单行触控日志（`4129 reports, 0 errors`），并完成 RAM-only `iPhone11,2` ADT 边界实测 |

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| `board.toml` | 设备配置与组件选择 |
| `porting.toml` | 各子系统的输入、发现、证据与完成标准 |
| `feeds.toml` | 固定版本的 SoC 源 |
| `configs/pudding_defconfig` | 设备内核配置 |
| `dts/pudding.dts` | 内存、CPU 选择与外设配置 |
| `patches/xnu/series` | 板级 XNU 补丁（`0001`–`0005`） |
| `proprietary-files.txt` | 固件输入路径 |
| `package/` | 设备策略、显示、输入与诊断 |
| `drivers/` | 板级驱动（`PuddingWatchdog`、`PuddingAksCallbacks`） |
| `device-dump/` | 验证抓取与测试记录 |
| `scripts/` | UFS/APFS、verified-root、`/private/var` overlay 与 Skip Setup、Legacy 显示探针、8 核 SCMI 调频、Synaptics 触屏、物理按键与 21H461 HID 工具 |
| `docs/` | 持续移植台账（[BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)）、存储与 Caches/tmpfs 笔记 |
| `unixnu.lock` | 已解析的源码版本 |
| `AGENTS.md` | 维护者与 agent 指引 |
| `local.toml.example` | 本地路径覆盖模板 |

## 当前状态与路线图

- **已实机验证（RAM-only）**：
  - **存储与 `/private/var`**：只读 BSD UFS 固定文件根（`bsd/dev/pudding_ufs.c`）、零回绕持久日志环、可写 tmpfs `/private/var` 叠加层（`scripts/pudding_var_overlay_mount.c`，含 `/private/var/mobile/tmp` `501:501 01777`、32 项精简 `disabled.plist` 与可选 `pudding_skip_setup=1`）。
  - **显示**：`GopFramebuffer` + `scripts/pudding_legacy_display_probe.cpp`（`1220x2656`，支持 `@2x` / `@3x` 显示缩放与连续用户态帧提交）。
  - **CPU / SMP / 温控**：8 核 Oryon SMP（`Aff2` 掩码 `0xffffff`、PoC `dc civac`、GICv3 SGI 1 IPI）+ `scripts/pudding_cpu.c` / `scripts/pudding_cpu_idle.c`（SM8850 SCMI PDP0/PDP1 Method 2 快速通道调频 + 85/95/100°C TSENS 温控 + 600ms 输入升频）。
  - **输入**：`scripts/pudding_hid_input.cpp`（21H461 `IOHIDDevice` + `FromEdgeTip` 边缘手势）+ `scripts/pudding_touch.c`（Synaptics S3910P QUP4 SE0 GPI DMA SPI + RPMh v4.3 `L4I_E0`）+ `scripts/pudding_keys.c`（PMK8850 SPMI v8 PON + TLMM GPIO 101）。
  - **KeyStore**：`drivers/PuddingAksCallbacks.cpp`（`sheng-aks=1`、`offline-key-events=1`、`offline-keystore=0`）。
- **下一阶段 — Batch 3（待开始）**：
  - PMK8850 SPMI RTC 实时时钟（`rtc@6100`）、`BQ27z561@55` 电量计（`QUP1 I2C @ 0x0a94000`）+ `IOPMPowerSource`、`AppleARMBacklight` + DSI0 Video Mode（`p3_42_02_0a_mp_dsc_vhm`）DCS `0x51` 屏幕背光亮度、以及可选 DWC3（`0x0a600000`）USB CDC 实时日志。
- **后续阶段 — Batch 4（规划中）**：
  - Adreno 840 GPU / Metal 硬件加速、双 `CS35L43`（`0x40`/`0x42`）ADSP 扬声器音频、Wi-Fi、以及持久化配对 APFS Data 卷。
- **打包说明**：
  - `feeds.toml` 仍保留 `REQUIRED_SOC_COMMIT`，待 `UniXNU-sm8850-common` 与 pudding UEFI fork（`Platforms/Xiaomi/puddingPkg`）发布后补齐。

## 硬件要点

- TLMM 真实基址为 `0x0f100000`；vendor DT 中的 `0x0f000000` 读取会总线卡死复位。
- GIC redistributor 基址为 `0x17080000`（步长 `0x40000`）；SM8850 核间中断使用 SGI 1（`1ULL << 24`）。
- SM8850 CPU 调频采用 SCMI-over-PDP（`0x19980000` / `0x1a980000`，SRAM `0x81f08000`），而非 SM8550 的 EPSS。
- UFS 的 `sdX` 编号会在不同启动间互换；请按 GPT label 匹配分区。
- 未开时钟读取 MDSS 寄存器会导致该模块复位；实测面板为 `1220x2656` DSC video mode（`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`）。

细节与证据见 [porting.toml](porting.toml) 与 [docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)。

## 开发记录

每次子系统改动都要同步维护 [porting.toml](porting.toml)。它记录硬件、配置、
步骤、发现、证据与完成标准。设备发布后文档站会渲染这份记录。维护者与 agent
遵循[同一份指南](https://unixnu.com/porting/records)。必需的 `Porting record`
CI 检查会校验结构、组件覆盖，以及改动代码时是否更新了 findings 或 evidence。

## 构建

在 UniXNU checkout 中运行：

```sh
./unixnu defconfig pudding_defconfig --device ../UniXNU-pudding
./unixnu fetch --device ../UniXNU-pudding
./unixnu status --device ../UniXNU-pudding --json
./unixnu build kernel --device ../UniXNU-pudding --kernelcache /path/to/kernelcache
./unixnu build firmware --device ../UniXNU-pudding --uefi ../uefi-pudding
./unixnu build payload --device ../UniXNU-pudding --unique-chip-id "$UNIXNU_UNIQUE_CHIP_ID" \
  --data-ramdisk /path/to/data.dbr --trust-cache /path/to/trustcache
./unixnu bootimg --device ../UniXNU-pudding --uefi ../uefi-pudding --dtb /path/to/firmware.dtb
```

输出位于 `out/pudding/ipados-17.7.11-21H461/pudding/`。完整 release 构建仍需等待
SM8850 SoC 源与 pudding UEFI fork 发布。

## 文档

- [实时移植台账](docs/BRINGUP_STATUS.md)
- [Porting](https://unixnu.com/porting/)
- [设备仓库规范](https://unixnu.com/porting/device-repository)
- [设备树规范](https://unixnu.com/porting/device-tree)
- [组件目录](https://unixnu.com/reference/components)
- [Migration](https://unixnu.com/porting/migration)
- [Building](https://unixnu.com/building)

构建结果，以及设备的 boot、storage、display、input、GPU 观察，请分别记录，并附上
源码版本与命令。

## 许可证

[BSD-2-Clause-Patent](LICENSE)。
