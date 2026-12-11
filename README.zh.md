# UniXNU pudding

[English](README.md) | 简体中文

小米 17（代号 `pudding`，p11u 系列）的设备支持，SoC 为高通 SM8850（第五代骁龙 8
至尊版）。设备配置使用 [UniXNU](https://github.com/UniXNU/UniXNU)
中的 `ipados-17.7.11-21H461` OS profile。

> **状态：多项重大实机里程碑达成（2026-12-11）。** 已在零售小米 17（`pudding`）上通过单次
> RAM-only `fastboot boot` 实机跑通 **iPadOS 17.7.11（`21H461`）简体中文桌面**，并完整打通
> **Adreno 840v2 GPU Metal 硬件加速**（毛玻璃实机可见、`1024 MiB` 缓冲池、DCVS `160–1200 MHz`）、
> **SM8850 DPU v13.0 原生 120.0 FPS 零拷贝硬件直出 + GPU→DPU Fence 同步**（零闪烁、零 CPU 拷屏、
> 零 SMMU 故障）、**真 DSI0 OLED 硬件背光亮度**、**BQ27z561 电量 + PMK8850 RTC**、
> **8 核 Oryon SMP + SCMI 调频**、**Synaptics S3910P 触屏 + 物理按键**，以及 **WCN7860 Peach v2
> Wi-Fi 全 16 阶段上线 + iOS 17 `wifid` 首次实机启动与按需扫描**。全程零刷写、零切槽、零修改 GPT。

仓库结构参考 [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) 与
[UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common)。

## 设备

| 项目 | 值 |
| --- | --- |
| 设备 | 小米 17，代号 `pudding`，p11u 系列 |
| SoC | 高通 SM8850，八核 Oryon（6 性能核 + 2 超大核） |
| 内存 | 16 GB（实测 `MemTotal` 15,447,504 kB） |
| 屏幕 | 1220x2656 OLED，DSC video mode（`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`），**120.0 Hz DPU 零拷贝直出 + DSI0 DCS `0x51` 硬件亮度** |
| 存储 | UFS（只读 668-extent 固定文件根 + 尾部持久日志环） |
| 触摸 | Synaptics S3910P（`S3910VA0A0-15.20`），QUP4 SE0 SPI/GPI DMA（量产多供应商） |
| 按键 | PMK8850 SPMI v8 PON（电源键、音量−）+ TLMM GPIO 101（音量+） |
| 电源 / 时钟 | BQ27z561（`QUP1 I2C @ 0x0a94000`）+ `IOPMPowerSource`，PMK8850 SPMI RTC（`0x6100`） |
| GPU | Adreno 840v2（`0x44050a31`，Gen8.2.1，UBWC 6.0，GMU + HFI + ZAP PAS 13 + Metal/Turnip） |
| Wi-Fi | Qualcomm WCN7860 Peach v2（`PCIe0 17cb:110e`，SMMU `SID 0x1401`） |
| OS profile | `ipados-17.7.11-21H461` |

## 实机里程碑（2026-12-06 — 2026-12-11）

以下均为单次 RAM-only `fastboot boot` 实机验证，结束后安全返回 Android `_a` 槽且日志零回绕（完整日志指标与 SHA-256 见 [docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)）：

| 里程碑 | 候选标识 | 实机验证结果 |
| --- | --- | --- |
| 1. 首次 0 崩溃进入「Hello」 | `e572dbba` | 全系统 0 崩溃（`[PUCRASH-*]=0`），`94` 帧显示 swap 全过（`rej=0`），实机目视确认「Hello」界面 |
| 2. Batch 1+2 外设全通 | `eec46e74` | 8 核 Oryon SMP（`online=8`、`fail=0`、SGI 1 IPI `4746/4744`）、SCMI PDP0/PDP1 调频 + 85°C 温控（稳态 `54.0°C`）、Synaptics S3910P 触屏 + `FromEdgeTip` 边缘手势 + PMK8850/TLMM 物理按键 |
| 3. Skip Setup + `@3x` 直进桌面 | `a0ad1296` | `pudding_skip_setup=1` 直进 `SpringBoard[27]`（`Setup.app` 0 次启动），`4129` 次触控上报（`0` 错误） |
| 4. Adreno 840v2 Metal 硬件加速点亮 | `640cf11d` | 晚阶段 `AGXAccelerator`（21H461 `IOAcceleratorES`）+ `NGPUADD2` Turnip/Metal 插件 + ZAP PAS 13（`44050a31`）；`backboardd` 实机渲染出毛玻璃效果，0 GPU 挂死/故障 |
| 5. 击破 5 秒/帧墙 + WCN7860 16 阶段扫描 | `d9f36b8a` | 零冲突 `PuddingBacklight <-> AppleARMBacklight` 桥接认领 `com.apple.libEDR`（终结 5.000 s/帧阻塞）；WCN7860 跑通冷校准与全部 16 阶段，扫出 18 个周边热点并发布 `en0` |
| 6. 原生 120.0 FPS DPU 零拷贝 + DSI0 硬件背光 | `de36a16e` | SM8850 DPU v13.0（`MDSS 0xd0000000`、`ctl0 -> intf1`、`vig0+vig1`、`apps_smmu` bank 2）：`3,851` swaps / `0` CPU 拷屏 / `0` 故障 / 锁死 `+8 ms`（120.0 FPS），真 DSI0 DCS `0x51` 亮度，`1024 MiB` GPU 池（`0 ENOMEM`） |
| 7. 消除顶部闪烁 + 默认简体中文 | `ebd231e6` | GPU→DPU Fence 同步（`pandora_gpu_wait(pandora_gpu_issued())`）命中 `6,680 / 6,900` 帧（`gmax=11.6 ms`、`gto=0`），彻底消灭运动时屏幕顶部闪烁（`7,153` swaps，0 故障）；默认简体中文实机确认 OK |
| 8. iOS 17 `wifid` 首次拉起 + 19 次按需真扫描 | `4e735228` | ADT `/arm-io/wlan` + `/chosen/mac-address-wifi0` + `IO80211Interface` + iOS 17 `Apple80211` ioctl 首次拉起 `wifid`（`pid=43`）与 `wifip2pd`（`pid=207`）且 8.3 分钟 `0` 崩溃；系统按需触发 19 次 WCN7860 扫描（每次 20–32 个热点）并通过 `SIOCGA80211` 读取结果；累计 `15,000+` 零拷贝帧 / `19,344` GPU fence |

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| `board.toml` | 设备配置与组件选择 |
| `porting.toml` | 各子系统的输入、发现、证据与完成标准 |
| `feeds.toml` | 固定版本的 SoC 源 |
| `configs/pudding_defconfig` | 设备内核配置 |
| `dts/pudding.dts` | 内存、CPU 选择与外设配置 |
| `patches/xnu/series` | 板级 XNU 补丁（`0001`–`0005`） |
| `proprietary-files.txt` | 固件输入路径与 SHA-256（仓库不含任何闭源固件） |
| `package/` | 设备策略、显示、输入与诊断 |
| `drivers/` | 板级驱动（`PuddingWatchdog`、`PuddingAksCallbacks`） |
| `device-dump/` | 验证抓取与测试记录 |
| `scripts/` | UFS/APFS、`/private/var` 叠加层与中文/Skip Setup、SM8850 DPU v13.0 零拷贝直出、Adreno 840v2 GPU + Metal `AGXAccelerator`、WCN7860 Peach v2 Wi-Fi + `IO80211Interface`、DSI0 背光 + BQ27z561 电量 + PMK8850 RTC、DWC3 USB、8 核 SCMI 调频、Synaptics 触屏、物理按键与 21H461 HID 工具 |
| `docs/` | 持续移植台账（[BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)）、[Adreno 840v2 移植计划](docs/ADRENO840_PORTING_PLAN.md)、存储与 Caches/tmpfs 笔记 |
| `unixnu.lock` | 已解析的源码版本 |
| `AGENTS.md` | 维护者与 agent 指引 |
| `local.toml.example` | 本地路径覆盖模板 |

## 当前状态与路线图

- **已实机验证（RAM-only）**：
  - **显示与背光（120.0 FPS 零拷贝）**：`scripts/pudding_dpu.c`（SM8850 DPU v13.0 `MDSS 0xd0000000`、`apps_smmu SMR 2 -> bank 2`、零 CPU 拷屏、GPU→DPU Fence 同步防闪烁）+ `scripts/pudding_power_services.cpp`（真 DSI0 DCS `0x51` 硬件背光 + `PuddingBacklight <-> AppleARMBacklight` 桥接）+ `scripts/pudding_legacy_display_probe.cpp`。
  - **GPU / Metal**：`scripts/pudding_gpu.c`（Adreno 840v2 Gen8.2.1 Levels 1–15、GMU/HFI/GX/SQE/AQE/ZAP PAS 13、`1024 MiB` 池、`4096` extents、DCVS `160–1200 MHz`）、`scripts/pudding_adreno_uc.cpp`、`scripts/pudding_adreno_accel.cpp`（晚阶段 `AGXAccelerator : IOAcceleratorES`）以及 MIT 许可的 `scripts/vendor/adreno/`（`ArmSmmu4K` + `NativeAdrenoABI.h`）。
  - **Wi-Fi（`wifid` + WCN7860 Peach v2）**：`scripts/pudding_wifi.c`、`scripts/pudding_wlan.cpp`（`IO80211Interface`、`IO80211Controller`、`IONetworkStack`）及 `scripts/vendor/wcn7860/`（移植自 [u0er/unixnu-wcn7860-wifidriver](https://github.com/u0er/unixnu-wcn7860-wifidriver) rev 0452 并补齐 iOS 17 `Apple80211` ioctl）；`wifid` 已实机稳定启动并驱动 `en0` 实时扫描。
  - **电源 / 时钟 / USB**：`scripts/pudding_battery.c`（`BQ27z561@55` 电量计 + PMK8850 SPMI RTC `0x6100` + `PuddingBattery` `IOPMPowerSource`）、`scripts/pudding_gpi.{c,h}`、`scripts/pudding_usb.c` + `scripts/vendor/qcomusb/`。
  - **存储与 `/private/var`**：只读 BSD UFS 固定文件根（`bsd/dev/pudding_ufs.c`）、零回绕持久日志环、可写 tmpfs `/private/var` 叠加层（`scripts/pudding_var_overlay_mount.c`，含默认简体中文 `zh-Hans-CN`、精简 `disabled.plist` 与 `pudding_skip_setup=1`）。
  - **CPU / SMP / 温控**：8 核 Oryon SMP（`scripts/vendor/ArmCpu/ArmCpu.cpp`）+ `scripts/pudding_cpu.c` / `scripts/pudding_cpu_idle.c`（SM8850 SCMI PDP0/PDP1 Method 2 + TSENS 温控 + 600ms 输入升频）。
  - **输入与 KeyStore**：`scripts/pudding_hid_input.cpp` + `scripts/pudding_touch.c`（Synaptics S3910P）+ `scripts/pudding_keys.c`（PMK8850 PON + GPIO 101）+ `drivers/PuddingAksCallbacks.cpp` + `scripts/vendor/AppleKeyStoreState/`。
- **进行中 / 下一步**：
  - 完善 Wi-Fi 设置列表展示（核对 21H461 1228 字节 `AppleScanResult` 布局）、WPA2 关联与 DHCP 上网。
  - 双 `CS35L43`（`0x40`/`0x42`）ADSP 扬声器音频与持久化配对 APFS Data 卷。
- **打包与闭源说明**：
  - 高通闭源 GPU / WCN7860 固件（及生成的 `scripts/pudding_adreno840_*_fw.h` 头文件）均已排除并加入 `.gitignore`，提取路径与哈希见 [proprietary-files.txt](proprietary-files.txt)。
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
