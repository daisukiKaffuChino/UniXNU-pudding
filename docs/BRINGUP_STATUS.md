# Pudding / 21H461 启动移植进度

更新：2026-12-11。已实机进入桌面并跑通 Adreno 840v2 GPU Metal 硬件加速（`640cf11d` / `68299e6f` 毛玻璃实机可见，0 GPU 故障/挂死），触摸、按键、8 核 SMP/SCMI、背光、电量、DWC3 USB 串口均有实机验证。

**最新实机里程碑（2026-12-11 22:09–22:17）：`4e735228-4rspm4p6`（`--display --keystore --var-overlay --skip-setup --phone-ui --gpu-metal --wifi-mode 1`，`27,033,600` B，SHA-256 `44111729506eedff1d0431e55c4f2c2276944b9f0a8c48a10154f527f86a294a`）完成唯一一次 RAM-only `fastboot boot` 并于 `497.2 s` 安全返回 Android `_a`（`boot_id=79681bec-273c-482c-9aa8-da30743bd933`，FIEMAP 668 OK；[`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-4e735228-4rspm4p6/after.txt) `seq=3719`、`423,740` B / `10,185` 行，SHA-256 `65dbf9a8e9cb1d0c93957b66958b0a58ec4f4ecceb5e18f0ed7826643569dbc3`）—— 首次实机打通 21H461 `wifid` + `wifip2pd` 启动、绑定 `IO80211Interface en0` 并由系统按需触发 19 次真实 WCN7860 扫描：**
1. **iOS `wifid` + `wifip2pd` 首次实机拉起并零崩溃全程驻留（8.3 分钟 `0` 退出）**：ADT 注入 `/arm-io/wlan`（`qcom,wcn7860`）与 `/chosen/mac-address-wifi0=02:50:55:44:78:60` 令 `launchd` 首次放行 `com.apple.wifid`（`L6414`/`L6561` `pid=43 wifid`）和 `wifip2pd`（`pid=207`）；`pudding_wlan.cpp` 发布 `IO80211Interface en0`（`L1871`），`configd` 正常打开 `IONetworkStack`（`L6759`，`registry busy 0`），`wifip2pd` 正常探测 `IO80211Interface` 并回落 ioctl 路径（`L7971`）。
2. **`wifid` 首次通过 `SIOCGA80211` / `SIOCSA80211` 完整交互 235+ 次并实时驱动 WCN7860 扫描**：实测 `wifid` 依次成功读取 `kCardCaps`（`t=12`）、`kPower`（`t=19` ×100+ 次）、`kState`/`kPhyMode`/`kOpMode`/`kNoise`/`kPowerSave`/`kRate`（`t=5/8/13/14/15/17`）、`kCountryCode`（`t=51` `"CN"`）、`kSupportedChannels`/`kChannelsInfo`/`kHwSupportedChannels`（`t=27/207/254`），并由系统**主动发起 19 次扫描请求（`S t=10 len=5520 -> rc=0`；实锤 21H461 `AppleScanRequest` 为 `5520` B，比 iOS 16 多 64 B）**，每次真实扫回 **20–32 个周边热点**，随后发起 **`G t=11 len=1228 -> rc=0`** 读取扫描结果（同时暴露 21H461 `AppleScanResult` / `kCurrentNetwork` 缓冲区为 **`1228` B**，比 iOS 16 的 `1164` B 多 64 B，待结合用户肉眼反馈核查是否需要对齐 1228 B 结构布局；本轮未见 `S t=20` 连网请求）。
3. **120 FPS DPU 零拷贝 + GPU 持续满分稳定**：累计 **`15,000+` 零拷贝帧 / `10,151` swaps / `0` 拒绝 / `0` CPU 拷屏 / `0` SMMU 故障**，GPU fence 同步命中 `13,471 / 15,000`（`gmax=15.3 ms`、`gto=0`），Adreno 840v2 完成 **`19,344` 个 fence**（`pool 483/1024 MiB`，0 挂死/故障），`APNetworksController` 0 崩溃（仅在壁纸设置页出现 `WallpaperSettings` 断点与 `PosterBoard` 异常）。

（历史实机里程碑 `ebd231e6-0an912rv` 2026-12-11 21:25–21:33 验证 GPU→DPU fence 同步彻底消除顶部闪烁 + 默认简体中文 OK 并定位 `wifid` 未启动 4 处根因；详述见下。）
**历史实机里程碑（2026-12-11 21:25–21:33）：`ebd231e6-0an912rv`（`--display --keystore --var-overlay --skip-setup --phone-ui --gpu-metal --wifi-mode 1`，`27,029,504` B，SHA-256 `bea9723d68b032344d4fcaff5f728e4886fcbffcb99ff199dd2408d5726e0b6f`）完成唯一一次 RAM-only `fastboot boot` 并于 `440.8 s` 安全返回 Android `_a`（`boot_id=d1854714-f786-472f-b886-3b6835cb88e4`，FIEMAP 668 OK；[`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-ebd231e6-0an912rv/after.txt) `seq=3174`、`374,886` B / `9,459` 行，SHA-256 `f4d603678cb19011e4f55bc453bffea4820939a639d083bee6f63bccf5707686`）；用户实机确认“屏幕和中文ok，wifi开关依旧不可用”：**
1. **120 FPS DPU 零拷贝 + GPU→DPU Fence 同步彻底消灭顶部闪烁（实机 100% PASS）**：全流程 **`7,153 swaps / 0 拒绝 / 0 CPU 拷屏 (cpu=0) / 0 SMMU 故障`**，`[PUDPU] stats` 证实 **`6,680 / 6,900` 帧（`96.8%`）** 在 DPU 翻页前均命中了 `pandora_gpu_wait(pandora_gpu_issued(), 50 ms)`（最大等 `11.6 ms` `gmax=11646`，超时 `gto=0`），平均锁存 `4.27 ms`；`Adreno 840v2` `backboardd` 完成 **9,584 次提交 / 9,659 个 fence**（`pool 405/1024 MiB`，0 `ENOMEM` / 0 挂死），稳态温度 `43.6–52.5°C`。
2. **默认简体中文（源自 `7ce50dc8`/`e905f51f`）实机确认 OK**：`mobile`/`root` `.GlobalPreferences.plist` 生效，界面中文显示正常。
3. **“Wi-Fi 开关依旧不可用”根因已从 21H461 二进制 100% 定位到 4 处完整链路断点（纯离线反汇编实证，未触碰手机）**：
   - **断点 #1（首要直接原因：`wifid` 从未启动）**：内核侧 WCN7860 全 16 阶段正常通过（被动扫描发现 **19 个真实热点**，发布 `en0` `02:50:55:44:78:60`，`L6755` `IONetworkStack opened by configd, registry busy 0`），但全日志 486 个 `[PUEXEC]` 进程中 **`wifid` 启动次数为 `0`**。解包 `044-76040-038.dmg` 中 `/System/Library/LaunchDaemons/com.apple.wifid.plist` 实证其声明了 **`_LimitLoadToDeviceTree = ["wlan", "marconi-wifi"]`**；反汇编 `/sbin/launchd`（`0x1000043cc -> 0x100007254 -> 0x10003d9f0 -> 0x100049524`）证实其调用 XNU MIG **2887 (`io_device_tree_entry_exists_with_name`)**（`IOUserClient.cpp:6417` `IODTFindMatchingEntries(root, kIODTRecursive, "wlan")`）。检查 `ebd231e6` 实机 ADT（`14,384 B`）证实其中**根本没有 `wlan` 节点**，导致 `launchd` 直接跳过加载 `com.apple.wifid`，`com.apple.wifi-xpc` / `com.apple.private.corewifi-xpc` 不存在，设置里 Wi-Fi 开关永久置灰不可用。
   - **断点 #2（MobileGestalt `WifiAddressData` 缺失）**：反汇编 21H461 `/usr/sbin/wifid`（`0x100066a78`、`0x1000e0738`）证实 `wifid` 通过 `_MGCopyAnswer(@"WifiAddressData", NULL)` 读取 Wi-Fi MAC（对应 `UniXNU-sheng/package/WifiProbe.cpp:919–932` 与 `UniXNU-zorn/docs/evidence/wifi-identity-reference.json`，取自 `/chosen/mac-address-wifi0` 与 `/arm-io/wlan/local-mac-address`），而当前 ADT 两者皆缺。
   - **断点 #3（IOKit 注册类名与 `IONetworkStackUserClient` 返回值）**：`pudding_wlan.cpp` 当前注册的是裸 `IONetworkInterface` 而非 **`IO80211Interface : public IONetworkInterface`**（21H461 `wifid` `0x100066bcc` 与 `SCNetworkInterfaceCopyAll` 依赖 `IO80211Interface`；`UniXNU-sheng/package/WifiNet.cpp:500–509` 已实机验证），且 `IONetworkStackUserClient::setProperties()` 返回 `kIOReturnUnsupported` 而非 `kIOReturnSuccess`（`WifiNet.cpp:524`）。
   - **断点 #4（`PeachApple80211.c` iOS 16→iPadOS 17 ioctl 兼容）**：原驱动仅针对 iOS 16.7.16，其中 `kPower`（19）不支持关 Wi-Fi 与 `kEvPowerChanged`（事件 1），且缺少 iOS 17 常用的 `kScanReqMultiple`（86）、`kScanCacheClear`（90）、`kCountryCode`（51）、`kPhyMode`（14）、`kNoise`（17）、`kRate`（8）、`kTxPower`（7）、`kPowerSave`（5）、`kLocale`（28）、`kDeauth`（29）及 ioctl 诊断日志（另注：`L9116` 记录到 `Preferences[245]` 在 `APNetworksController::` 页面出现 1 次 `CoreImage+0x1b0ac4` 空指针崩溃并自动重启，待 `wifid` 拉起后复核）。

（历史实机里程碑 `de36a16e-nk3bzego` 2026-12-11 20:06–20:11 达成 120.0 FPS 零拷贝直出 + DSI0 硬件背光 + 1024 MiB GPU 池 + 24 AP 扫描并定位顶部闪烁根因；详述见下。）
**历史实机里程碑（2026-12-11 20:06–20:11）：`de36a16e-nk3bzego`（`--display --keystore --var-overlay --skip-setup --phone-ui --gpu-metal --wifi-mode 1`，`27,029,504` B，SHA-256 `fe348adf71b47250c924eb9d875d7d89bfd634278092ea4801af02cc3c834e9b`）完成唯一一次 RAM-only `fastboot boot` 并于 290.4 s 安全返回 Android `_a`（`boot_id=2c2c4e25-9a8e-4aa1-8289-ac99200e15c4`，FIEMAP 668 OK；[`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-de36a16e-nk3bzego/after.txt) `seq=2957`、`348,649` B / `9,096` 行，SHA-256 `ac83102a...`），4 项核心升级首次实机全部 100% 一次通过，达成原生 120.0 FPS 硬件零拷贝直出：**
1. **SM8850 DPU v13.0 硬件零拷贝直出首次实机 100% PASS（原生锁死 120.0 FPS，用户确认流畅）**：`L8062–L8080` 动态识别 `MDSS hw 0xd0000000`、`ctl0 -> intf1 (120.0 Hz: f=13756->13768 in 100ms)`、`vig0+vig1`（`flush=0x00020003`）、`apps_smmu SMR 2 (0x800/0x2) -> bank 2`，100 ms 验证零故障（`st=0 fsr=0x400 f=13768->13780`），全流程 **`3,851 swaps / 0 拒绝 / 0 CPU 拷屏 (cpu=0) / 0 SMMU 故障`**，`[PUDISP-TIMELINE]` 连续帧间隔稳定锁死 **`+8 ms`（120.0 FPS）**，平均硬件 VSYNC 锁存 `4.22 ms`（`latch_us=4004`），稳态温度 `40.5°C`、CPU `0–3%`、**`[PUCRASH-PC]=0`**。
2. **真 DSI0 硬件 OLED 背光首次实机 PASS**：`L170` `boot DSI0 ctrl=0x1f7 mode=1`，`L7396` `DSI0 dcs51 level=0x604 ok` 及锁屏/唤醒 `level=0x7 ok <-> 0x604 ok` 全部成功（0 超时），`pudding_fb_dim` 恒为 `256` 全程留在零拷贝路径。
3. **Adreno 840v2 `1024 MiB` 缓冲池 + `4096` Extent 彻底消除 `ENOMEM`**：`L179` 成功预留 `1024 MiB`（`175 ms`），`backboardd` 完成 **5,485 次 GPU 提交 / 5,549 个 fence**（`pool 402/1024 MiB`，DCVS 动态调度 `222..1200 MHz`），`bo_alloc ENOMEM` / `method 2` 错误 **`0` 次**；WCN7860 Wi-Fi 同步稳定复现全 16 阶段，被动扫描发现 **24 个周边热点（0 丢弃）**并发布 `en0`。
4. **“画面动时屏幕顶部闪烁”根因已 100% 定位**：`backboardd` 在向 Adreno 提交 Metal 命令后**未等 GPU 渲染完即提交 `IOMFB` swap**（`L8734` `timestamp 4330 < issued 4331 rbbm=00ec1605`、`L8745` `4726 < 4727 rbbm=00fe5607`，且 `L8633`/`L8746` `latch_us=1.76 ms` 短于 GPU `2.5–6 ms` 渲染耗时；反汇编同时证实 `IOMobileFramebufferLegacy::completeCurrentSwap` 已原生经 `0xfffffff004bb33f0` 保护前帧 `IOSurface` 生命周期）。因 `NativeLegacyDisplay::kickOnce()` 尚未在 `pudding_scanout_show()` 前调用 `pandora_gpu_wait(pandora_gpu_issued(), ...)`（对应 `data-a-live` `0192`/`0218`），DPU 在 120 Hz VSYNC 提前扫描尚未写完的 GMEM 顶部瓦片导致顶部闪动。下一步在 `pudding_gpu.c` 导出 `pandora_gpu_issued()` 并在 `kickOnce()` 翻页前等待该 fence 即可彻底消除闪烁。

（历史实机里程碑 `d9f36b8a-btq_7kau` 2026-12-11 19:19–19:25 击破 5 秒墙并首次跑通 WCN7860 16 阶段扫描 18 AP；详述见下。）
**历史实机里程碑（2026-12-11 19:19–19:25）：`d9f36b8a-btq_7kau`（`--skip-setup --phone-ui --gpu-metal --wifi-mode 1`，SHA-256 `4f438ef9...`）完成唯一一次 RAM-only `fastboot boot` 并于 309.9 s 安全返回 Android `_a`（`boot_id=7d691c02-526b-46f2-b67d-3c54021851b6`，FIEMAP 668 OK），一举斩获三项历史性实机突破：**
1. **5.000 秒/帧（0.2 FPS）卡顿墙彻底击破，帧率实机暴涨 ~40×（`27 swaps` → `689 swaps` / ~8.5–10 FPS）且亮度滑块实机可用**：零冲突 `PuddingBacklight <-> AppleARMBacklight` 桥接 100% 生效，`CoreBrightness` 触发 **`[PUBL]` 223 次写入**（首帧 `brightness=32768 -> dim=181/256`，拖动滑块实时响应 `178→173→171→172`）并认领 `com.apple.libEDR`，5 秒 `_ipc_mqueue_full` 阻塞彻底消失（`[PUDISP-TIMELINE]` 帧间隔从 `+5004 ms` 骤降至 **`+105–150 ms`**，Adreno 840v2 `backboardd` 完成 **1,075 次 GPU 提交（平均 `24 µs`）/ 1,145 个 fence**，0 GPU 挂死/故障，0 崩溃 `[PUCRASH]=0`）。
2. **WCN7860 Peach v2 Wi-Fi 首次完整跑通全部 16 阶段、冷校准、实机扫描出 18 个真实周边热点并发布 `en0`**：`L1163` 等待 17 s 后读到 `peach/amss20.bin` → CESTA v3 + `PCIe Gen3 x2` + `SID 0x1401 -> bank 78 slot 7` → 下载全部 6 个小米 17 原厂固件（含 `bd_p3.elf`）→ `WLFW FW_INIT_DONE` → `WLFW CAL_DONE`（冷校准 `8.3 s`）→ Mission 模式 → **WMI 被动扫描真实发现 18 个 BSS（0 丢弃，如 `Chinanet-2.4G-402`、`zhangjh`、`HaoSHengYin`、`ChinaNet-301`、`ChinaNet-s9XW`）** → **`Apple80211 interface en0 published (mac 02:50:55:44:78:60)`** → `IONetworkStack opened by configd`。
3. **当前 8.5–10 FPS 与“果冻感”唯一剩余瓶颈已 100% 锁定**：`L8045` 证实 `phys=1`（`src_va` 已为真缓存 `attr=0xff`、0 缺页），但因 `CoreBrightness` 首帧即设 `dim=181 < 256`，全部 689 帧都落入了软件逐行标量调光路径（每帧 5,312 次 `copypv` + 324 万次标量像素乘法 + 2,656 次 `memcpy`），拖慢 `copy_us = 106–119 ms`（1000 / 114 ≈ 8.8 FPS，且 114 ms 慢速从上到下刷屏在 120 Hz 面板上正好表现为明显“果冻感”）；对比 `data-a-live` 同平台 SM8850 `0217-pandora-scanout.patch`（同为 `qcom,mdss_mdp@9800000` + `apps_smmu SID 0x800 mask 2` + `VIG0/VIG1`），移植 **DPU 硬件零拷贝直出（`0 ms` CPU 拷屏，彻底消灭果冻感，直冲 60–120 FPS）** 叠加 **DSI0/快速 NEON 调光** 及扩大 GPU `pool`/extent 表（修复 500 帧后 `client 0 method 2 -> 0xe00002bd`）即可迈向原生 60–120 Hz 丝滑体验。

（历史基线：`3ca9e520-04fl1730` 2026-12-11 18:13 验证 `chronod` 死锁修复/零崩溃/控温/11 文件解压并抓获 3 项根因；`4550ee77-5kw0osgo` 18:59 捕获 `AppleARMPlatform` 重复类冲突并由 `d9f36b8a` 彻底修复；完整历史见下文。）
1. **`chronod` 死锁修复 + 崩溃清零 + 控温全部实机 PASS**：顺利跳过 Setup 进入桌面（`27 swaps`、`0` 拒绝、`100` 个 GPU fence 完成、0 GPU 故障/挂死），**用户实机目视确认「壁纸有了也能进设置了」**；**`PosterBoard` 退出 `0` 次**（此前 25× 崩溃循环）、**`iconservicesagent` 退出 `0` 次**（此前 6× SIGSEGV，现正常打开 `client 1` 完成 77 个 GPU fence）、全过程 **`[PUCRASH]=0`**；稳态 CPU **`busy=2–4%`**、温度 **`35.9°C / 36.3°C`**（此前 101.1°C）；`NGPUADD2` 成功解压全部 **11 个文件（`47,296,821` B = 5 GPU + 6 小米 17 原厂 WCN7860 固件）**；`[PUDISP-ATTR]` 实锤 `dst` 为真 WC **`attr=0x44`**。
2. **5.000 秒/帧（0.2 FPS）卡顿元凶 100% 实锤到机器指令**：`[PUSTALL]` 在 `W2+2.0s`（`L7940`）与 `W4+2.0s`（`L8124`）当场抓获 `backboardd[55]` 线程死等在 **`libEDR+0xf9ec`（`mach_msg` `option=0x03000113`，`MACH_SEND_TIMEOUT = 5000 ms`）→ `_ipc_mqueue_full` on `p=1(launchd)`**（持锁阻塞 `QuartzCore` 渲染线程与 `SpringBoard[27]` 主线程；`[PUDISP-TIMELINE]` 中 `W15→W16` 未超时那帧立刻跑到 **`+97 ms` / 10+ FPS**，随后 `W17..W26` 帧帧精确卡 **`+5002..+5032 ms`**！）。反汇编 `CoreBrightness` 实证根因：`CoreBrightness` 虽通过 `IOService.cpp` 映射收到 `PuddingBacklight`，但随即在 `0x134ddc`/`0x136888`/`0x1368dc`/`0x138e94` 检查 `IOObjectConformsTo(service, "AppleARMBacklight")` 将其拒收（`[PUBL]` 全程 0 次 `setProperties`），导致从未调用 `CBEDRServerStartServer` → `EDRServerStartService()` 认领 `com.apple.libEDR` 端口。且 `nm` 实证 21H461 运行态内核有 0 个 `AppleARMBacklight` 符号（可零冲突直接注册 `class AppleARMBacklight : public IOService` + `NativeSandboxGrantProcess`）。
3. **93 ms 拷屏元凶实锤**：`scanBudget` 已为 `0`，但 `L7882` 抓到 `src=fffffff762004000 par=80f`（ARMv8 `PAR_EL1` **`F=1, FST=0x07` = Level-3 Translation Fault**）——每帧新建/销毁 `memory->map(kIOMapAnywhere|kIOMapReadOnly)` 未预填 PTE，导致每帧 `memcpy` 触发 **3,164 次内核态 L3 缺页异常 + 释放时 8 核 TLB shootdown**；改走 `memory->getPhysicalSegment()` + `phystokv(pa)` 直拷到 `wcBase` 即可绕开按帧建表/缺页/拆表开销。
4. **Wi-Fi 固件时机差 1 行**：`wifi_thread` 在 `L583`（`t=20s`）检查 `peach/amss20.bin` 时早于 `L902`（`NGPUADD2` 解压完成），导致优雅停在 Phase 4（Phase 1–4 硬件再次 100% PASS）；在 `wifi_start()` 中增加最长 90 秒轮询等待即可直通 Phase 5–16 冷校准 + 扫描 AP + `en0` 上线。待用户回复「继续」后应用上述 3 项外科手术修复并离线构建下一候选。

（历史摘要：`604026be-fr10jy0h` 2026-12-11 17:24 实机验证 WCN7860 Phase 1–4 / `announced` 修复 / 真 WC `attr=0x44` 并抓获 `SpringBoard → chronod` 死锁；完整历史见下文。）

## 2026-11-30 用户确认：保留现有 pinfile 根，继续 Data seed

- 用户说明手机上已有系统镜像；不要再次创建、覆盖或重写 `/data/local/tmp/iosroot.img`。本机保留的 `device-dump/iosroot-extents.json` 记录了该路径的 16 GiB pinfile extent；该系统根与本次独立的 Data seed 不是同一个镜像。
- 按用户“继续 Data seed”的指示，离线开发继续使用现有 3 GiB scratch APFS Data fixture：volume UUID `18AB5557-DC2D-469B-8758-855E60F5B0DF`，无 volume-group ID，作为 dense RAMDisk→mdev 的临时 Data；`persistent_data=false`。不把它称为真实配对或用户 Data。
- WSL 中原始 APFS seed 当前位于 `/tmp/pudding-data-seed-system-skeleton-3g-20261129.apfs`，逻辑容量 3 GiB，SHA-256 `c7f650924f738e7ba6d21b05093f2fa79a4211582d5a6ef038e4cf7039a3dddb`。payload 运输的是 DBR 稀疏表示：[`scratch-data.readback.dbr`](../../device-dump/pudding-data-dense-mdev-20261130/checks/payload-fixture-v3-aks-args/scratch-data.readback.dbr) 为 827,520 字节，SHA-256 `24898779bcd599bf2e390a75beb54bbffd9bdb767c214e592ec092413bc4b331`，与其 fixture round-trip 哈希一致；两种表示的哈希不同，不能混称同一文件。复用既有验证，不重复构建。本轮已另获当轮授权并执行一次 RAM-only 测试启动；不构成后续启动授权，也不允许刷写、切槽、改分区或写入该手机镜像。

## 从这里接手

- 本文是持续维护的入口；机器可读状态见[进度 JSON](../../device-dump/pudding-bringup-progress-20261129.json)。原始日志、候选镜像、审计报告在相邻的 `device-dump/`，构建主树在相邻的 `UniXNU/`。本文所在的 `unixnu-research/UniXNU-pudding` 才是本轮设备仓库，不要与 `Documents/UniXNU-pudding` 的另一份 checkout 混用。
- 历史依据：[11 月 28 日显示交接](../../docs/HANDOFF-2026-11-28-display.md)、[Caches / 临时目录实测](CACHES_TMPFS.md)、[移植策略](PORTING_STRATEGY_REVIEW.md)。历史提议不是当轮授权；以原始证据、当前构建门禁为准。
- 每次里程碑、失败定位或交接前，先更新本文和进度 JSON：记录日期、源树/构建方式、候选全 ID 和 SHA-256、实际命令及结论、日志路径、剩余阻塞和下一条可执行操作。把“主机通过”“已打包”“已上机”分开；未观察到的结果不登记为通过。用户已明确停止 QEMU，不要重新开启这条诊断线。

## 已验证与未验证

| 项目 | 证据与边界 |
| --- | --- |
| 显示实机 `8ebf1243`、`83c9992c` | 记录 `PUDISP stage=0xa` 和 `registered=1`。`83c9992c` 还记录了 SpringBoard 被拉起，但未捕获 `backboardd` 启动或首帧。见 [`8ebf1243/after.txt`](../../device-dump/pudding-display-gop-8ebf1243-iw7r1oc7/after.txt) 与 [`83c9992c/after.txt`](../../device-dump/pudding-display-gop-83c9992c-hzus7nj8/after.txt)。Data/KeyStore 是有日志支持的排查方向，不是已证实的唯一死因。 |
| Watchdog / Caches | `6ad7f551` 有 `type1` open、`MonitoringDisabled` 和 Caches 挂载回读；这不是硬件看门狗修复，也不是系统界面已启动。单独的临时目录读写、清理与权限结论以 [Caches 专项记录](CACHES_TMPFS.md) 为准。 |
| 隔离内核 v3 | 2026-11-30 provider-integrated v3 的 XNU link 与 prelink 已通过；它是独立离线构建，不是 payload/package，也没有设备启动。产物哈希和日志见下方 v3 记录。 |
| Test-only fixture payload v3 | [读回报告](../../device-dump/pudding-data-dense-mdev-20261130/checks/payload-fixture-v3-aks-args/test-only-result.json)：64 MiB FAT payload，seed 读回哈希一致，ADT 为 dense `RAMDisk`（无 `PackedRAMDisk`），platform seed 与 AKS runtime 参数均读回。它只验证 payload/配置运输；种子仍是未加密、无 volume-group 配对的 System `/private/var` 骨架，不是启动候选。 |
| Test-only Android wrapper v5 | [构建记录](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/test-only-result.json)和[独立审计](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/independent-package-audit.json)通过。Android v4 镜像 11,464,704 字节，SHA-256 `41ef91487590d20fddd632ea6ef82fc734b348f0182dea81d6c6494a8f5648b1`；仅证实 fixture FAT 进入解压后的 kernel 区，不是正式候选或实机证据。 |
| 离线候选 `0ab78799` | 冻结 `b01d4cd6` 基线加 stage-r36 对象、显示和离线 AKS 兼容件的隔离重链，不是完整 clean build。链接、预链接、原 boot wrapper 和独立包审计通过；这些门禁对应的原 wrapper 不含 Data 种子。另有单独的 64 MiB FAT payload sidecar 将 `0ab78799` 内核与新种子组合并读回成功，但尚未重新包装成 Android boot image，也没有 Data consumer 或实机启动。见 [`result.json`](../../device-dump/pudding-display-gop-aks-0ab78799-fhhmlk1t/result.json)、[`package-audit.json`](../../device-dump/pudding-display-gop-aks-0ab78799-fhhmlk1t/package-audit.json) 和 [sidecar 报告](../../device-dump/pudding-data-seed-integration-20261129/payload-sidecar-0ab-skeleton-v1/package-sidecar-report.json)。 |
| Data / RAMDisk 主机边界 | 2026-11-29 在 WSL Ubuntu 24.04 通过 AKS closed-boundary、RamBlock sparse/volatile、Data mount boundary 和 DarwinBoot packed-ramdisk parser。2026-11-30 的 [`report.json`](../../UniXNU/build/cpu-desktop/data-mount-path/report.json) 通过 30 个 C fault-injection 用例，覆盖 NativeRamBlock 与 dense mdev、3 GiB、mdev 页数上限、APFS UUID 不匹配/缺失及挂载拒绝；测试函数来自临时 XNU 源码 overlay，XNU/APFS API 为 mock，不是内核构建、真实 APFS 或设备证据。`packed-hash`、`seed-identity`、`seeddisk` 仍缺 `CommonCrypto/CommonDigest.h`，不记为通过。 |
| 空白 Data fixture | [`owner-data-empty-3g-v2.json`](../../device-dump/pudding-data-seed-integration-20261129/blank-apfs/owner-data-empty-3g-v2.json)：逻辑容量 3 GiB，块大小 4 KiB，DBRDISK1 打包 73,840 字节 / 5 extents，空白卷 `apfsck` 通过。另一个离线包 `e1d62839` 的 [FAT sidecar 回读](../../device-dump/pudding-data-seed-integration-20261129/payload-e2e-20261129/pudding-data-seed-e1d62839-package-report.json) 哈希一致，但同样没有运行时消费者，不能当启动候选。旧 `owner-data-3g-fixture.dbr` 也是合成样本，不是实机 Data。 |
| 固件来源 | [21H461 profile](../../UniXNU/profiles/os/ipados-17.7.11-21H461/profile.toml) 与本地 `UniXNU/out/ipsw/21H461/` 下 `044-76040-038.dmg`（OS）、`044-76034-038.dmg`（Cryptex）的 SHA-256 一致。OS 卷 UUID `04769D26-2CA0-4825-B443-E2E5F88300F2`，已只读列出 `/private/var`，无须重下 IPSW。 |
| System APFS volume-group metadata | [原始 info JSON](../../device-dump/pudding-data-dense-mdev-20261130/checks/payload-fixture-v3-aks-args/system-apfs-volume-group-info.json)，SHA-256 `ff78052dab970f8489dd38e1f524c42914063ede484427969a11c7524e9f6b60`。APFS superblock parser reads `apfs_volume_group_id` at bytes 1008–1023; the parsed field is zero/unset for this one-volume base System image. This does not identify the installed target System/Data pair. |
| System `/private/var` 骨架种子 | [清点与提取记录](../../device-dump/pudding-data-seed-integration-20261129/system-var-inventory.json)：排除 `staged_system_apps` 后 205 项；提取为 39 个文件、167 个目录、1 个符号链接，逐项核对 208 个 inode 的 UID/GID/mode、207 个修改时间、39 个普通文件哈希和链接目标。3 GiB、4 KiB block 的 APFS Data 卷经独立 `apfsck` 与元数据/内容读回；DBRDISK1 为 827,520 字节、6 extents。它来自 System DMG 的系统骨架，不是实机 Data、用户容器或可直接进入桌面的完整种子。卷 `volume_group_id` 为空，当前也没有与 System 卷完成 shared-volume 配对。 |
| Data payload sidecar | [sidecar 报告](../../device-dump/pudding-data-seed-integration-20261129/payload-sidecar-0ab-skeleton-v1/package-sidecar-report.json)：64 MiB FAT 中的 `kernel.macho` 与 `scratch-data.img` 从新介质读回，分别匹配 0ab 内核和 3 GiB 种子哈希；该旧 sidecar 使用 `PackedRAMDisk` 占位符，所配 0ab kernel 不含后来 v3 的 owner Data mount consumer；当前 v3 选择 dense mdev 路线，不以 NativeRamBlock ABI 为前提。2026-11-30 的源 `board.toml` 已改为 `packed_data_ramdisk=false`，正式 schema-2 payload 将发布 dense `RAMDisk` 供 DarwinBoot 展开并由 XNU mdev 注册；截至本记录仍未重新生成正式 ADT、Android wrapper 或 payload/package；v3 的 prelinked kernel 单独见下方记录。 |
| Storage ABI 观测 | `audit-storage-interface.py` 尚未通过。唯一已有 QEMU 快照在 IOKit 元类构造前因 framebuffer 映射路径 panic；它不能用于判断 `IOBlockStorageDevice` ABI 是否匹配。用户已决定不再投入 QEMU，故此项停止，不作为本轮 Data 主线的前置任务。 |
| QEMU 诊断状态 | 已停止。曾尝试的隔离构建没有最终内核哈希、快照或 storage audit；专用补丁已从 device patch series 和工作区删除。不得恢复该诊断分支或把它包装进目标镜像。 |

`0ab78799ad1f4b4591fd427549ca218c` 原 boot image SHA-256：`a950fdf12d9c29f984e3047630096ead79250c6f34bbe83d5a1b4527e3052105`；payload sidecar SHA-256：`9be254efc88b7da87f771af37a71d1af48f65b2bbc332b6b05ab3d5701ccdd78`（2026-11-29 复算；此前报告中的 `9025fb...` 已过期）。该次哈希复算仅修正记录，未重编 `0ab78799` 或生成包含该 sidecar 的 Android boot image；其后 2026-11-30 v3 另行完成隔离 kernel/prelink，仍未操作设备。

## 2026-11-29—30 续接记录

- 在 WSL Ubuntu 24.04 复跑 `python3 drivers/AppleKeyStoreState/test_closed_boundary.py`：通过。默认关闭；离线状态模式仅回答声明的 state/bookkeeping selectors，并拒绝其它 selector。
- 复算 sidecar `payload.img` 为 `9be254efc88b7da87f771af37a71d1af48f65b2bbc332b6b05ab3d5701ccdd78`，与 seed `24898779...`、内核 `a381be5f...` 的记录及已有读回结果一致。先前 `9025fb...` 是报告过期值；本轮未改 payload 字节，也未因此宣称最终包装门禁通过。
- 重新检查 storage ABI 观测：QEMU 快照标识的内核是 `0a279860...`，运行于 2 GiB `cortex-a710`、UEFI/DarwinBoot 路径；串口记录 handoff 的 video base 为 0。该测试内核的 `serial_init()` 仍无条件调用 Pudding framebuffer probe，随后对固定 `0xfc800000`、`0x02b00000` 范围执行 `ml_io_map_wcomb`；快照停在 `_pmap_map_bd_with_options <- _io_map <- _serial_init <- _arm_init`。这将首要排查点收敛到通用 QEMU 中的 Pudding framebuffer 映射/早期 KVA 映射路径，**不是** storage ABI 不匹配的实证。4 GiB 快照也曾复现，因此只加 RAM 不是修复。
- 找回并归档 `/tmp/pudding-xnu-stage-r36/xnu`：HEAD `d8b80295118ef25ac3a784134bcf95cd8e88109f`，含 95 个 tracked diff 文件及 70 个 untracked 文件。完整 Git/source 快照为 [`pudding-stage-r36-xnu-20261129.tar.gz`](../../device-dump/pudding-stage-r36-xnu-20261129.tar.gz)，33 MiB，SHA-256 `6b98582f7af85d97992bd9fc2d791b084317f76ad787982c0f6f8dcbc0501afb`；已用 `tar -tzf` 校验可读。归档避免依赖 `/tmp` 生命周期，但不代表已完成 clean build。
- 重要构建约束：当前活动 `.cache/xnu-work` 有 99 项状态变化，`OBJ` 不能被视为 stage-r36 的一致产物；e1 候选目录仅存有限替换对象，不是完整 1,030-object frozen set。**不要**把现有 `OBJ` 与归档源码盲目混链。隔离 QEMU 构建被中断，没有最终内核、快照或 storage audit 结果；QEMU 专用补丁已从设备 patch series 移除，不得进入目标 RAM boot。
- 隔离输出已建立于 [`pudding-stage-r36-clean-build`](../../device-dump/pudding-stage-r36-clean-build/)：用 `--local-module soc:sm8850=.../UniXNU-sm8850-common` 的本地 SoC snapshot `cc152111f935e9091f707308df3b72c28a454363` 绕过字面占位符，未改 release `feeds.toml` / `unixnu.lock`；复用了旧 output 的 ghproxy source cache。新 `.config`、树组装、XNU 21H461 提交与 63 项选定补丁均已准备，尚未编译内核。
- stage-r36 与当前全补丁 `xnu-work` 比较为 68 个 stage-only 文件、46 个同名内容不同文件。差异含历史诊断代码，也含 `mac_file.c` 对可执行 mmap 无条件成功、`mac_vfs.c` 跳过 AMFI/Sandbox hook 等广泛策略放松；不整体复制这些代码。`IODeviceTreeSupport.cpp` 的两个 DT 空值保护在当前准备树中仍存在。后续仅按行为和来源逐项纳入已验证修改；先用干净输出重编，避免以 stale `OBJ` 推断源码状态。
- 2026-11-30 Data 主线源码审计：`DarwinBoot` 在 ADT 为 `RAMDisk` 时将 DBRDISK1 seed 密集展开；XNU `IOKitBSDInit.cpp` 将其注册为内建 `/dev/md0`，`offline-owner-systemos-mount.patch` 的非 NativeRamBlock 分支正好通过 `mdevlookup(0)` 挂载它。因此目标 Data 路径不需要 NativeRamBlock/IOStorageFamily ABI；旧的 2 GiB guard 与 3 GiB fixture 冲突，现按 `mdevadd` 的无符号页数上限改为 `0xFFFFFFFF000` 字节（16 TiB 减一页），实际仍受 DarwinBoot 4.75 GiB owned window 和布局检查约束。APFS Data 挂载后必须通过 `vfs_getattr(f_uuid)` 与构建时预期 UUID 比较，避免仅凭 `/dev/md0`/`apfs` 接受错误卷。
- 2026-11-30 manifest / config 审计：owner manifest 由 Pudding BSD `pudding_ufs` VerifiedRoot adapter 发布，不要求 `XNU_NATIVE_UFS=1`；`XNU_PUDDING_UFS_OWNER_MANIFEST` 只与 NativeVirtio manifest provider 冲突。已移除“Data 必须 NativeRamBlock”构建 guard，并让构建脚本在任一 Data transport 下生成/校验 volume UUID header、把 UUID 加入对象 stamp。源 `pudding_defconfig` 现在启用 Pudding UFS manifest、owner boot manifest、Data mount，并把 `18AB...` 明确标成 3 GiB fixture UUID；源 `board.toml` 关闭 `packed_data_ramdisk`。原 `out/pudding/ipados-17.7.11-21H461/pudding/.config` 仍是旧配置；新隔离输出重新解析 defconfig 后，随后完成 tree assembly 与 v3 kernel/link/prelink。该输出不是正式 payload/package；详见下方独立构建记录。

- 临时 source overlay 上的 30-case WSL 主机测试通过；它们本身不是内核构建证据。之后 provider-integrated v3 的隔离 kernel link/prelink 已通过；正式 ADT、Android wrapper、package 与设备挂载仍未验证。0ab `a381be5f…` 候选不含 Data consumer；fixture 仍无 volume-group 配对，不能作为桌面启动候选。

- **2026-11-30 干净源码核对：** profile pin 为 XNU `10063.141.1` / `d8b80295118ef25ac3a784134bcf95cd8e88109f`。更新后的 `offline-owner-systemos-mount.patch` 在干净 `out/feeds/xnu-b7545ced` 上 `git apply --check` 通过；随后在隔离副本中将该补丁实际应用到 pristine `kern_exec.c`，以该源码运行 [30-case boundary test](../../device-dump/pudding-data-dense-mdev-20261130/build/cpu-desktop/data-mount-path/report.json) 通过。测试 API 为 mock，不等于 APFS 或内核构建。
- **隔离配置与 ADT：** 新输出 [pudding-data-dense-mdev-20261130](../../device-dump/pudding-data-dense-mdev-20261130/) 使用本地 SoC snapshot `cc152111f935e9091f707308df3b72c28a454363`，`status.json` 解析到 owner manifest/Data mount 配置、fixture UUID `18AB...` 和 `packed_data_ramdisk=false`。基于当前 DTS/board config 的 standalone [ADT 测试](../../device-dump/pudding-data-dense-mdev-20261130/checks/adt-test-report.json) 生成 `RAMDisk`（无 `PackedRAMDisk`）；这是 test-only ADT，不含设备 unique ID，不是 payload。
- **构建安全边界：** 已在 `device-dump/pudding-data-dense-mdev-20261130` 隔离输出完成 tree assembly；活动 UniXNU、UniXNU-pudding 与 SoC checkout 的 tracked 状态前后相同，未执行清理。首次 bootstrap 失败属于历史尝试；随后 provider-integrated v3 已通过隔离 kernel link/prelink，边界与哈希见下方记录。

## 2026-11-30 隔离内核构建尝试

- **输入固定：**
  - 隔离输出：`device-dump/pudding-data-dense-mdev-20261130`；配置 `pudding_defconfig` SHA-256 `f8cfff52e8111f0cd58e4eca7ca70a4007e80f7eb9763c079d87e89dc15ae55e`；解析状态 `status.json` SHA-256 `da8637a64a2376068c341192f36ce732d054e2756ce867f46bcc1ecfa5fbd5e6`。
  - SoC 本地 snapshot：`cc152111f935e9091f707308df3b72c28a454363`。XNU 基线：`10063.141.1` / `d8b80295118ef25ac3a784134bcf95cd8e88109f`。
  - 输入补丁 `UniXNU/patches/xnu/offline-owner-systemos-mount.patch` SHA-256 `8e47304548031a21d6dede1a30e587c0bd0781cb1d55ff2a61f7031baa6b5417`。配置启用 Pudding UFS owner manifest 和 owner Data mount，`packed_data_ramdisk=false`；UUID `18AB5557-DC2D-469B-8758-855E60F5B0DF` 仅对应 3 GiB fixture。
- **实际命令与范围：** 在上述 Linux/WSL 隔离输出执行 `unixnu build kernel`。日志显示该命令调用隔离树中的 `scripts/build-xnu-4k-baseline.sh`，目标参数为 `ARCH_CONFIGS=ARM64 MACHINE_CONFIGS=BCM2837 KERNEL_CONFIGS=DEVELOPMENT`。之前 clean-source 30-case API-mocked boundary test 与 standalone test-only ADT 仍由既有报告支持，不是本次内核构建证据。
- **首个阻塞（历史记录）：** XNU IOKit bootstrap 阶段的 make 找不到隔离树所需 `iokit/Kernel/arm/PuddingWatchdog.cpp`（目标 `PuddingWatchdog.cpo`），因此该次尝试未完成 kernel build/link。随后只对日志指向的已知路径做了只读存在性核对；当时未扩大搜索范围。archive recipe 因前置 kernel pass 未写出 `link.filelist` 而停止。之后用户明确同意扩大本地只读搜索；搜索结果及后续 provider staging/v3 构建见下节。
- **日志证据：**
  - 命令摘要：[kernel-command.log](../../device-dump/pudding-data-dense-mdev-20261130/logs/kernel-command.log)，SHA-256 `5d1355358970026aa72f78da28c4b53d1251dc04408401cd416c4d7214ce59da`。
  - 首错：[kernel-bootstrap.log](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/logs/kernel-bootstrap.log)，221,070,418 bytes，SHA-256 `8a43c0104aad1cb282cafc21f11a70b6cdf0411b2c104e8f3f60f5807c96ab30`。
  - 后续 archive 错误：[archive-01-build-corecrypto-14.log](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/logs/archive-01-build-corecrypto-14.log)，SHA-256 `455a342ce2ef43110300bbea3a985fccc4e9a95b65314013f5e8b8dd62ac795e`。
- **本地搜索边界：** 初始 manifest-only 检查没有找到候选。之后在用户明确同意后，扩大为本地非 manifest 源文件的只读内容搜索，找到历史 provider 实现；未恢复或提取任何 blob，也未编辑项目外源码。
- **该次尝试的结论：** 首次失败尝试没有 kernel、prelink、正式 payload、Android boot wrapper 或 package gate 候选；没有设备启动。此前的 30-case mock 测试、test-only ADT 或旧的 `0ab78799` 离线候选均不是该次内核构建结果。后续 v3 结果单独记录如下。

### 2026-11-30 provider-integrated v3 离线构建

- **范围与输入：** 在 WSL 隔离输出 `device-dump/pudding-data-dense-mdev-20261130` 运行 `python3 checks/run-kernel-with-staged-source-v3.py`；runner 跳过 submodule update/fetch/tree assembly。配置 SHA-256 `f8cfff52e8111f0cd58e4eca7ca70a4007e80f7eb9763c079d87e89dc15ae55e`，SoC snapshot `cc152111f935e9091f707308df3b72c28a454363`，XNU `10063.141.1 / d8b80295118ef25ac3a784134bcf95cd8e88109f`。
- **真实 provider staging：** `scripts/stage-pudding-watchdog.py` 除 watchdog 外还安装/注册 APFS、owner manifest/crypto-readiness 与 fbcon mark/log-ring provider；新增的项目源码为 `scripts/patch-pudding-owner-manifest.py`、`scripts/patch-pudding-fbcon-log-ring.py`。当前 `pudding_ufs.c.txt` 移除了本 patch series 未注册的旧 panic/SC536 flush 代码和引用；**没有**套用历史 `patch_sc536_return.py`。
- **结果：** 最终 XNU kernel link 与 prelink 均成功；link 记录包含 `libmockfs_fixture.a`。Unstripped kernel [`mach.development.bcm2837.unstripped.noctf`](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837.unstripped.noctf) SHA-256 `f6023e512dbbc8a63d9598e801a8c0e9433deca029500b6c8831ae0a7a2138e2`；prelinked [`kernel.macho`](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/kernel/kernel.macho) SHA-256 `7fbccb4e1b16bb6aa5e900bca7798396fd18557b68604e806489612aa477b798`。
- **日志：** [`runner.log`](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/logs/attempt-20261130-provider-integrated-v3/runner.log) SHA-256 `b4f9e252a4c4634664e9472d8102adc88f026135906d5b75a563d44704c32124`；[`kernel.log`](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/logs/attempt-20261130-provider-integrated-v3/kernel.log) 247,985,725 bytes，SHA-256 `bad6ace45d4352113d55aa02b2a3573f79576481624afc315cb2f22f8c7796c9`；[`prelink.log`](../../device-dump/pudding-data-dense-mdev-20261130/pudding/ipados-17.7.11-21H461/pudding/logs/attempt-20261130-provider-integrated-v3/prelink.log) SHA-256 `f095c87f5ffa43b4cf6f0da0c602830b72bd7c333bc2125919dfb3935d9ef0b6`。
- **边界：** 仅证明本次隔离源码 staging、kernel link 与 prelink。之后另行使用官方 payload builder 从既有 v3 kernel 生成并读回 test-only fixture payload；这不等于正式真实-Data payload、Android boot wrapper 或 package gate。没有设备启动、刷写、分区写入或切槽。3 GiB Data fixture 仍不是与 System 配对的真实 Data。扩大搜索仅只读；没有 blob 恢复/提取。不得据此将任一产物称为可启动候选。

## 2026-11-30 test-only fixture payload 与 Data 输入核对

- **构建方式：** 执行 `checks/run-test-only-fixture-payload-v3.py`，该脚本先固定 kernel、seed、trust-cache 的 SHA-256，再直接调用 UniXNU `scripts/unixnu/payload.py build()`；使用既有隔离树的 status `Context`，刻意跳过 CLI `prepare/fetch/tree assembly`，不改写活动 checkout。完整结果见 [`test-only-result.json`](../../device-dump/pudding-data-dense-mdev-20261130/checks/payload-fixture-v3-aks-args/test-only-result.json)。
- **读回结果：** 64 MiB `payload.img` SHA-256 `edce0dbd1c09bdef3c9547d0786e164e7c585f508a927b0215a58b5440a02c88`；`payload.json` SHA-256 `97742ff51a2761785cea15792128d290ab28c089c4c6e74db590202338cfa5cd`。seed 从 FAT 读回后仍为 827,520 字节、SHA-256 `24898779bcd599bf2e390a75beb54bbffd9bdb767c214e592ec092413bc4b331`；ADT 读回 SHA-256 `e08761517c71cc8fb2395f44d3a519709ba8df853cb9a40c1f81ce811e86576d`，只包含 dense `RAMDisk`，不含 `PackedRAMDisk`，并包含配置的平台 seed。
- **启动参数：** 读回的 `unixnu.toml` 与 ADT 对应 kernel 参数均包含 `sheng-aks=1 offline-key-events=1 offline-keystore=0`；这是 payload 配置检查，不是 AKS/keybag 的实机验证。
- **Data 输入仍阻塞：** seed 是 System DMG `/private/var` 骨架，未加密、`volume_group_id=null`，不是目标设备用户 Data。保存的 [`system-apfs-volume-group-info.json`](../../device-dump/pudding-data-dense-mdev-20261130/checks/payload-fixture-v3-aks-args/system-apfs-volume-group-info.json) 对应已校验 SHA-256 `3f99b859c9728379110b66657c7b15285bcb1925ad8b5726542e2cdcf8b1028d` 的 21H461 System DMG；`go-apfs-v2@v0.18.0` 解析出一个 role=`System` 卷（UUID `04769D26-2CA0-4825-B443-E2E5F88300F2`），其 `apfs_volume_group_id` 字段为零/未设置（该 info JSON 按实现省略零值），DMG 内也没有 Data 卷。该基础 IPSW System 镜像不能提供已安装设备的 System/Data 配对身份。
- **结论 / 下一步：** test-only payload 不是正式候选；随后用它完成了下述 fixture-only wrapper v5，未尝试硬件启动。先取得有来源证明且与 System 正确配对的 Data 输入/身份，再解析正式构建的 SoC pin/输出树并重跑正式 payload 与 package 门禁；任何设备启动仍需单独的当轮明确授权。


## 2026-11-30 UEFI isolated firmware build

- **Captured source:** UEFI base HEAD 66421cb7bb5694843aec8de1ca3d1de4c20cca38. The active checkout Windows-Git diff SHA-256 is 9af0e52bbc9599ecdd72257331598ddb516b708d442d33f28deaedb04354ec61; the isolated WSL clone reports 9360e5262e1c4961e14e93d8be17f00d1ec6e66b30eb9b70a3cbfaad2535ab9f under a different core.autocrlf config, so those Git-diff renderings are not directly comparable. An rsync checksum dry-run found no source/capture content or path differences, excluding Git metadata and the old Build output. Mu_Basecore HEAD cfb93724a06ff86ff5ba971413368a7809ee42a5; active diff SHA-256 7799ea3a4e8a2348e9a99023135949613e1cabd21f64bf84bb5980683bdd4b35; copied source content also matched. Captured working sources remain at WSL /home/chino/pudding-uefi-qualification-20261130.
- **Build:** Ran the UniXNU firmware builder from a read-only status Context, with the captured UEFI and Mu_Basecore paths, the already prepared Pudding tree, and the board preflight enabled. The builder's submodule updater was skipped in memory only after verifying the captured submodule heads and source content; the active checkouts were not updated.
- **Preflight and integration:** check-pudding passed. The FDF includes the DXE module list, and the generated firmware volume contains FFS outputs for UniXNURamDiskDxe, DiskIoDxe and FAT. The 3 MiB FV build completed at 33% used; the machine-readable gate is device-dump/pudding-data-dense-mdev-20261130/firmware-qualification-20261130/firmware-integration-audit.json.
- **Qualified offline artifact:** device-dump/pudding-data-dense-mdev-20261130/firmware-qualification-20261130/artifacts/SILICIUM_UEFI.fd, 3,145,728 bytes, SHA-256 dfb1e5251b226a1a25ce6a5514b23d67f7e6a8edaa68f28a7fb4da05ef1a5d4d. Build report: device-dump/pudding-data-dense-mdev-20261130/firmware-qualification-20261130/firmware-build-report.json; firmware log SHA-256 43b900acdbfa897887bedda1f5209992f14572d8fd1b31895fdcbbb9252e378d.
- **Preservation and scope:** This isolated firmware build did not build or modify the active UEFI checkout; its prior unqualified FD remains SHA-256 b84e8af3082fafe3b91b184f80481d29b14afdaa4e48c518bc0067e2f547ef09. ADB and Fastboot enumerated no devices. This is an offline firmware input only: the firmware build itself produced no Data-paired payload, Android wrapper, package audit, or runtime GOP/Data evidence.
- **SoC pin check:** On 2026-11-30, the read-only command git ls-remote --heads --tags https://github.com/UniXNU/UniXNU-sm8850-common returned Repository not found (exit 128). The local checkout UniXNU-sm8850-common is commit cc152111f935e9091f707308df3b72c28a454363 on local master with no remote configured. No published pin can be resolved from this environment; keep the local override explicit for development and do not replace REQUIRED_SOC_COMMIT with the local snapshot as a release pin.
- **Next action:** obtain source-proven matching System/Data metadata or a valid Data input, publish or provide an accessible pinned SoC source, then run the formal payload, Android-wrapper and independent package gates using this qualified FD. Hardware boot remains a separate explicitly authorized action.

## 2026-11-30 本地 Data 输入来源核对

- 已核对名字可能误导的本地大文件：`device-dump/userdata-root.img`（9,382,658,048 bytes；`userdata-root.json` 中 manifest SHA-256 `bc908a6cf66491055077798550660f40128bfe6dce2fdc0db56e6af96511208d`）是 `SHNGROOT` 镜像。`mk_userdata_img.py` 表明它由提取的 21H461 `OS` 与 `SystemOS` DMG 离线组装；不是目标设备 Data dump，也不能证明 System/Data 配对，因此不能解除 Data 阻塞。

## 2026-11-30 Data mount identity contract review

- APFS writer verification [`verify-system-skeleton-3g.json`](../../device-dump/pudding-data-seed-integration-20261129/apfs-writer/verify-system-skeleton-3g.json) records a 3 GiB, 4 KiB-block APFS volume with role `Data`, UUID `18AB5557-DC2D-469B-8758-855E60F5B0DF`, unencrypted/unlocked, reviewed `/private/var` inventory, and `volume_group_id=null`. The selected dense-mdev defconfig expects that same Data-volume UUID.
- Source review of `offline-owner-systemos-mount.patch`: the dense-mdev path mounts `/dev/md0` as APFS at `/private/var`, then verifies mounted device, writable APFS, and exact `f_uuid`. It does **not** compare the APFS volume-group ID. Therefore the source proves the intended UUID gate, not System/Data pairing or a successful target mount; the existing runtime evidence remains host-mocked only.

## 2026-11-30 test-only Android wrapper v5

- **修复：** `UniXNU/scripts/unixnu/bootimg.py` 将 FAT 追加到 gzip 压缩前的 kernel 区（布局：shim → UEFI FD → FAT），并把 payload 相关宏传给 `uefi-sheng/BootShim/BootShim.S`。`Resources/Configs/pudding.toml` 将 payload 搬运目的地址设为 `0xCD000000`（窗口到 `0xD1000000`，不含上界）；`rd=puddingufs0` 走 UFS，设置 `RD_SIZE=0`，shim 不执行可选 root-image 复制及对应 cache flush。CLI 加 `--payload` 并保留 `--ramdisk` 别名；报告不再读取临时目录清理后的 ramdisk。
- **构建与审计：** WSL Ubuntu 24.04，在 research 根目录运行 `python3 -B device-dump/pudding-data-dense-mdev-20261130/checks/run-test-only-fixture-bootimg-v5.py`，使用已通过固件集成审计的隔离 3 MiB FD、硬件 DTB 和上述 fixture FAT。builder 读回通过；另运行 `python3 -B device-dump/pudding-data-dense-mdev-20261130/checks/audit-test-only-fixture-bootimg-v5.py`，独立检查 Android v4 header、零字节 Android ramdisk、304-byte ARM64 shim、3 MiB FD、64 MiB FAT、gzip 后置 FDT 及 ARM64 image header。两个审计范围均只到离线 wrapper。
- **产物：** [`boot.img`](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/boot/boot.img) 11,464,704 字节，SHA-256 `41ef91487590d20fddd632ea6ef82fc734b348f0182dea81d6c6494a8f5648b1`；[`boot.json`](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/boot/boot.json) SHA-256 `6f3ac48445a1e4826faf15ad062b0cccdcc9a7cfb0d01b2db620afcc7334da62`；[独立审计 JSON](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/independent-package-audit.json) SHA-256 `c656a39a944c34a9e3b50cd246c178ad34b37e8f399305bda0a171309cc71220`。源码输入及其哈希见[构建记录](../../device-dump/pudding-data-dense-mdev-20261130/checks/bootimg-fixture-v5/test-only-result.json)。fixture v3 wrapper 的 shim 编译失败与 v4 wrapper 的报告收尾失败保留为历史；v4 已写出的镜像与 v5 同哈希。
- **未通过的门禁：** 镜像带的是未加密、未配对的 System `/private/var` 骨架，不是目标安装的 Data。未生成正式 Data payload 或正式候选，正式独立 package gate 未运行。未执行设备启动；不能由离线读回推断 shim 搬运、Data 挂载或 GOP 的实机结果。

## 2026-11-30 pinned System + scratch Data RAM boot（未启动成功）

- **路径与保护：** 沿用手机上既有 `/data/local/tmp/iosroot.img`，未重建或写入。启动前后 `pinfile_min status` 均为 pinned，`gc move failures 0`；只读 live FIEMAP 的 668 行与保存清单一致。只为此隔离内核生成 582 行的 System 镜像 extents 前缀表（System image `9,382,658,048` bytes，`2,290,688` 个 4 KiB blocks），不包含固定日志尾区；内核因此没有映射可写的日志块。原 pinfile extent 表与手机文件都未更改。
- **构建：** provider-integrated 隔离内核 XNU link/prelink 通过。内核 [`kernel.macho`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only/kernel/kernel.macho) SHA-256 `3418cf872ed7deb4ccb1f81bab52e3a43119ed9736641cdac40e6e090f947d1a`。dense RAMDisk payload 保留既有 3 GiB、未加密、无 volume-group 配对的 scratch seed，FAT 读回哈希与输入相同；payload SHA-256 `0a95022da3ef96599088934b6ace1604540cec489eb5278cebb73b5d436f423f`。Android v4 RAM 启动镜像 [`boot.img`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only/bootimg/boot/boot.img) 为 11,456,512 bytes，SHA-256 `b21c21bb70c9ddfb380e7fd4dbc5e3f76f7e89347403f38a859832d9ffbbdbf4`；builder round-trip 和独立 wrapper/FDT/payload 内容审计通过。此审计不是正式 package gate，也不把未配对 seed 变成启动候选。
- **实机结果：** 2026-11-30 19:48:28（UTC+8），serial `fb5d5292`，向 bootloader 发出**唯一一次实际** `fastboot boot`，Sending 与 Booting 均返回 OKAY。此前一次 host 调用只因传入 WSL 路径而在本机报“找不到文件”，没有传输；修正为 Windows 路径后才执行上述唯一一次设备传输。用户现场观察到屏幕滚过几行代码后黑屏。19:50:00 首次看到新的 Android boot ID，19:50:19 Android `boot_completed=1`，仍是 `_a`。这确认 Android 返回，不说明 RAM 启动停在哪个内核阶段。
- **写入核对：** 固定日志尾区 [`before.bin`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only/before.bin) 和 [`after.bin`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only/after.bin) 均为 1,052,672 bytes，SHA-256 同为 `31e7196422e84d4023ba16e44b66a860449629cf51f0fe6c022b5f73886e11b7`，逐字节相同。Android 返回后 `/sys/fs/pstore` 为空；因候选刻意不映射持久日志尾区，after 文件只是旧日志，不能据此断言 Data/APFS 是否挂载或定位黑屏原因。未刷写、切槽、改 GPT 或向手机文件/分区写入。
- **基线差异核对：** 只读解包此前更深入进入用户态的 `b01d4cd6` 镜像后，确认本次并非“只换 Data seed”：旧/新内核 SHA-256 分别为 `c4c3b409…9598e5` / `3418cf87…0f947d1a`；shim 为 384/304 bytes 且哈希不同；UEFI FD 分别为 `b84e8af3…f547ef09` / `dfb1e525…ef1a5d4d`；FAT 分别为 `a0ff06f1…bfd5568` / `0a95022d…f423f`。同时本次还裁掉日志尾区映射。因此这是多变量试验，黑屏不能归因于 Data seed，也不能据此确认 Data 挂载失败；精确停点未知。
- **边界：** 本次现场观察为失败结果；Data mount、launchd、SpringBoard、backboardd 与首帧均未验证。一次启动授权已消耗；不再发第二次 boot。下一步先针对本次隔离 kernel 与已知基线作离线差异分析、缩小变更；任何进一步实机试验均需新的当轮授权。

## 2026-11-30 pinned-file 完整日志映射诊断候选（仅离线）

- **差异定位：** 黑屏候选表有 582 行，`FILE_BLOCKS=2,290,688`；`LOG_BLOCK=2,290,688`，因此可读 System 映像末块为 2,290,687，而日志头恰好在未映射的下一块。与完整表比较时，前 581 行相同，失败候选的末行只是把同一物理 extent 截短在 System 映像末端。
- **恢复映射：** 新候选使用 668 行完整 pinned-file extent 表，`IMAGE_BLOCKS=2,290,688`、`FILE_BLOCKS=4,194,304`，源表及构建树暂存表 SHA-256 均为 `33b36d5b5bbaff1b0fdd3aec280e9a44a63e2b23d0e06fed6db99c52bc75c942`。独立核算确认日志头块 `2,290,688` 与其后最多 256 个 4 KiB 环块（末块 `2,290,944`）共 1,052,672 bytes，均落在一个完整映射 extent 内。失败候选覆盖范围止于前一块，不包含日志头/环区。
- **隔离构建：** 配置 SHA-256 `f8cfff52e8111f0cd58e4eca7ca70a4007e80f7eb9763c079d87e89dc15ae55e`、XNU 10063.141.1 / `d8b80295118ef25ac3a784134bcf95cd8e88109f` 沿用原候选；无 submodule 更新、源树重装或手机访问。新 prelinked kernel [`kernel.macho`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only-logring-v1/kernel/kernel.macho) 为 51,425,280 bytes，SHA-256 `7d69eab4f2b31132576c82f632215f5f116220cc04cc8c4329cb2aa81e08d379`。构建内核审计通过（arm64、iOS 17.0 deployment、4 KiB TG0/TG1）；prelink 报告 `source_inputs_modified=false`、`runtime_qualified=false`。审计报告见 [`kernel-audit.json`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only-logring-v1/build/xnu/kernel-audit.json)。这只验证静态产物，不验证硬件启动。
- **同一测试夹具的本地打包：** 沿用 827,520-byte scratch DBR seed（SHA-256 `24898779bcd599bf2e390a75beb54bbffd9bdb767c214e592ec092413bc4b331`）、trust cache、kernel args、FD（`dfb1e525…ef1a5d4d`）、DTB（`fa2fdb1e…d70e2854`）及 304-byte BootShim 来源。64 MiB payload SHA-256 `56169d15fc7f26ebee3b2665e960d326e3233e2ce24ccb3c0e3d57a26e1c91f6`；Android v4 wrapper [`boot.img`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only-logring-v1/bootimg/boot/boot.img) 为 11,464,704 bytes，SHA-256 `9e4775927e70d6a71521f325219ad4bcfa0f338a6930324de0a16bba707b4021`。官方 builder round-trip 与独立 [`independent-package-audit.json`](../../device-dump/pudding-data-dense-mdev-20261130/checks/pinfile-scratch-ram-only-logring-v1/bootimg/independent-package-audit.json) 均通过；正式 package gate 未运行，`boot_eligible=false`。
- **实验差异说明：** 与黑屏包相比，已读回的 UEFI 配置、seed、trust cache、FD、DTB、BootShim 输入相同。重建 ADT 时只有 64-byte `random-seed` 字段不同，其余 ADT 字节相同；payload/wrapper 哈希因新 kernel 与该随机种子而变化。因此这是用于恢复日志可观测性的 test-only 候选，不据此宣称硬件试验中唯一变量或黑屏根因。
- **写入边界：** 本轮只在电脑上生成/审计文件，**没有**操作手机、写 pinned 文件、刷写、切槽或改 GPT。若未来另获当轮明确授权并启动，内核日志路径可能更新 pinned `/data/local/tmp/iosroot.img` 中从文件偏移 `9,382,658,048` 开始的 1,052,672-byte 日志头/环区；不要把那种启动描述成“手机文件完全不变”。其余 System 映像保持只读的设计约束不等于该日志区不写。

## 不再重复的坑

- **不要把早启失败的候选当基线。** `6418f76e`、`b7528269`、`b7b29439` 不可作为越过 K1g 的实机依据。重建时不要把新 `OBJ` 混进已验证的对象集却只比少数对象。以过早启的 `b01d4cd6` 和 stage-r36 来源记录核对；`0005` 只补两处 DT 空指针检查，不代表全树已恢复。`/tmp/pudding-xnu-stage-r36/xnu` 是 WSL 临时路径，不是长期备份。
- **不要用合成卷的容量或 FAT 回读代替启动验证。** 64 MiB FAT 对应的是可打包字节数，不是 3 GiB 逻辑卷容量；两项都要测，seed、transport、consumer 和运行时挂载分别举证。
- **不要跳过门禁。** 本轮 Data 主线走 DarwinBoot dense `RAMDisk`→mdev，不依赖 NativeRamBlock ABI；若未来切回 `XNU_NATIVE_RAM_BLOCK=1`，仍须先通过 storage/AES prelink 闭包审计。`XNU_OWNER_DATA_MOUNT=1` 必须有 owner manifest、预期卷 UUID 和 Data seed。当前时区准备早于 `load_init_program()` 内的 Data 挂载，不能为过构建而删 `PUDDING_TZ_BOOT` 检查。
- **不要把 sidecar 当最终镜像。** 用全新 `--out` 运行 `unixnu build payload` 会尝试拉取设备配置里的字面占位符 `REQUIRED_SOC_COMMIT`；本轮在取源阶段停止。不要复用或覆盖旧 e1 payload；先修复 pinned SoC/输出树解析，再用正式 payload/boot-wrapper 门禁生成带 seed 的候选。
- **不要把 System 骨架称作真实 Data。** 21H461 OS DMG 只提供 standalone System 卷；目前的 Data 种子没有 volume-group ID、用户安装内容或实机密钥材料。不能臆造卷组 UUID、伪造 keybag 成功或宣称具备完整用户态。

## 2026-12-01 离线日志生命周期核查

- **RAM 采集早于显示就绪：** `pudding_fbcon_mark()` 先把字符串追加到 1 MiB RAM 环形缓冲，再检查 `pudding_fbcon_base` 是否可用。因此 framebuffer 尚未就绪时，标记仍进入 RAM 环；但这不表示屏幕能显示出来。
- **持久化有明确门槛：** `pudding_ufs_probe()` 只有在映射、VerifiedRoot 校验及设备节点完成后才置 `pudding_ufs.ready = TRUE`，随后才调用 `pudding_log_start()`。日志启动还要成功写入并同步日志头；header/sync 暂不可用时会延迟重试，未成功前不会进入 started 状态。
- **成功后不是立即刷完整缓冲：** 首次启动成功会按 `pudding_logsecs` 安排 thread-call，默认 3 秒（允许 1–60 秒）；此候选的 boot args 明确设为 `pudding_logsecs=3`、`pudding_reboot_after=600`。回调周期性尝试写 ring、同步缓存并更新 header；600 秒阈值触发时会再尝试一次 flush 后执行 PSCI reset，但代码不检查该次 flush 返回值，因此这是自动返回保护，不是持久化保证。UFS 未 ready 或日志未 started 时 flush 直接不做。
- **对黑屏定位的含义：** UFS ready 前累积的 RAM 标记，只有等到 UFS 日志 bootstrap 成功、并至少有一次 flush 成功，才会成为 pinned 文件中的运行证据。若更早停机/重启，或首次周期 flush 前就停住，RAM 中的这些标记不会持久化。因而日志映射修复提升的是 UFS ready 之后的可观测性，不能单靠离线审计判断这次黑屏发生在哪个阶段。
- **核查方式与边界：** 对 provider 与 UFS 生命周期顺序运行了 8 项源码断言，全部通过；这是静态源码顺序核查，不是运行时验证。本次没有连接或启动手机。test-only 候选仍未运行正式 package gate，`boot_eligible=false`。

## 2026-12-01 Data 输入盘点与离线挂载门禁

- **本地方案复用边界：** 只读检查 `data-a-live`（HEAD `db88a20f85faadc489ddc48f4371500c9b7871b6`）。它的 README 描述的是 iOS 16.7.16 / XNU 8796 的 HFS+ 单根镜像与 pinned-file RAM boot；可参考 pinfile extent 校验和 RAM-only 运输方式，不能把其 HFS+ 根或其中状态当成 iPadOS 17.7.11 / XNU 10063.141.1 的 APFS Data 卷。没有运行该项目脚本，也没有访问设备。
- **本地输入盘点：** `device-dump/userdata-root.img` 为 9,382,658,048-byte `SHNGROOT` 聚合镜像，清单只有 OS 与 SystemOS 两个窗口，不含 Data。找到的 Pudding DBR 候选是空 APFS fixture、从 System DMG `/private/var` 生成的 skeleton，以及它们的 payload readback；没有找到经来源证明且与目标 System volume group 配对的设备 Data。当前 3 GiB skeleton 为 827,520 bytes、SHA-256 `24898779bcd599bf2e390a75beb54bbffd9bdb767c214e592ec092413bc4b331`，role=Data、UUID `18AB5557-DC2D-469B-8758-855E60F5B0DF`、`volume_group_id=null`、未加密；空 fixture 73840 bytes、SHA-256 `496b7a3ca5f0450e9d83937aae5d057f58c7f7e095eda28feafcbb7e654858fc`。两者都只适合离线/开发验证。
- **实际 Data 消费链：** 当前选择 dense DarwinBoot `RAMDisk` → XNU mdev `/dev/md0` → APFS 挂载到 `/private/var`（可写）。挂载后核对实际设备、APFS 类型、非只读状态和配置的 Data volume UUID；内核 consumer 不核对 volume-group ID，因此 UUID/role 与系统镜像来源报告不能替代正确的 System/Data 配对证明。当前 candidate source 由隔离 kernel 的 `bsd/kern/kern_exec.c`（SHA-256 `30c9ba1c28a3d18562fc0cdc27de944984379e2d97d265556d00564554c1a0d8`）核对。
- **离线门禁与修复：** 用最新候选源码运行 Data mount boundary test，首次编译暴露测试桩未覆盖两个可选的挂载后 hook；仅在 `scripts/check-native-data-mount-path.py` 增加 no-op test mocks（不改内核行为），随后 NativeRamBlock 与 dense-mdev 两组共 30 个 fault-injection cases 通过，报告在 `device-dump/pudding-data-dense-mdev-20261130/checks/data-startup-audit-20261201/build/cpu-desktop/data-mount-path/report.json`。DarwinBoot `test-packed-ramdisk.py` 也通过：实际 C parser/copy、sparse round-trip、1 TiB 边界及 13 个 refusal cases。
- **结果边界：** 不操作手机、不写 pinfile、不刷写/改槽/GPT。日志环候选仍 `boot_eligible=false`；本次未运行正式 payload/package gate，也没有 APFS 目标内核挂载或首帧证据。下一步先补齐来源明确、与目标 System 配对的 Data 输入（或把目标限定为 scratch-fixture 机制测试）；不从 `data-a-live` 移植错误年代的 HFS+ 根来伪装成 Data。完整主机报告：`device-dump/pudding-data-dense-mdev-20261130/checks/data-startup-audit-20261201/data-startup-audit.json`。

## 下一步与验收

1. **离线候选已完成：** 完整日志映射、kernel/prelink 静态审计、test-only payload/wrapper 和独立 wrapper 内容审计均完成。它增加持久日志可观测性，但没有证明原黑屏原因，也没有证明 Data 挂载或首帧。
2. **设备测试需新授权：** 之前唯一一次 `fastboot boot` 授权已用完。本轮没有再上机。任何后续 RAM-only 启动都要先取得单独、当轮明确授权；授权说明必须指出日志可能写入 pinned `iosroot.img` 中偏移 `9,382,658,048` 起的 1,052,672 bytes。不得刷写、切槽、改分区/GPT，也不得重建或覆盖 System pinfile。
3. **Data 结论不变：** 3 GiB scratch fixture 没有 volume-group ID，不是目标安装配对的加密 Data；payload 读回成功不代表运行时挂载成功或进入 UI。

## 2026-12-01 M2 前置调查与 M2a（离线）

本节依 GUIDE 第 B/C/E 节更新当前路线，**取代上文 Data 输入盘点和旧 M2 下一步**：不再做 seed、initrd、RAMDisk、owner mount patch 或 3 GiB fixture。沿用冻结显示/AKS 基线，目标是只在 `/private/var` 增加 tmpfs `MNT_UNION`；此节中的源码结论是离线证据，不是设备运行结果。

### 三处 EROFS 的物理路径

检查对象：System DMG `UniXNU/out/ipsw/21H461/044-76040-038.dmg`，go-apfs 0.18.0，只读列目录；DMG SHA-256 `3f99b859c9728379110b66657c7b15285bcb1925ad8b5726542e2cdcf8b1028d`。根下 `/Library` 是实际目录；`/Library/Preferences` 才是指向 `../private/var/preferences` 的 symlink。

| 日志来源 | 原始路径/操作 | System DMG 中的解析 | 最终物理位置 / 基线状态 |
|---|---|---|---|
| `init_featureflags` | 创建 `/Library/Preferences/FeatureFlags` | `/Library` 为目录；`Preferences -> ../private/var/preferences` | `/private/var/preferences/FeatureFlags`；父目录存在，System DMG 中只有 `Logging`，无 `FeatureFlags` |
| `prng_seedctl` | `prng_seedctl` 字符串确认写 `/var/db/prng.seed`；根下 `/var -> private/var` | `/var` 解析到 `/private/var` | `/private/var/db/prng.seed`；`db` 存在，seed 文件不存在 |
| `softwareupdated` | 创建 `/private/var/mobile/MobileSoftwareUpdate/restore.log` | 路径中无额外 symlink；System DMG 的 `MobileSoftwareUpdate` 目录不存在 | `/private/var/mobile/MobileSoftwareUpdate/restore.log`；运行时需在只读下层建立目录/文件 |

三条 EROFS 因而都落在 `/private/var` 命名空间；`/Library` 本身虽是真目录，但出错的 `Preferences` 分量是指向该命名空间的 symlink，故该 FeatureFlags 写入也由 `/private/var` union 覆盖。

### XNU union 语义核对

- 候选对象编译记录 `bsd/DEVELOPMENT/vfs_syscalls.o.json` 含 `CONFIG_UNION_MOUNTS` 定义。源码 `bsd/vfs/vfs_syscalls.c:912–917` 仅在该配置关闭时拒绝 `MNT_UNION`。
- `bsd/vfs/vfs_lookup.c:1326–1331` 在上层 lookup 得到 `ENOENT` 时调用 `lookup_traverse_union`，实现位于约 1454 行；创建意图若在 tmpfs 上层 vnode 就返回 `EJUSTRETURN`，该上层目录中的新项可创建于 tmpfs。对下层-only 目录（例如 `/private/var/db`、`preferences`）的路径遍历会切换到 APFS vnode；XNU 没有把该父目录 copy-up 到 tmpfs 的逻辑，因此这些父目录里的新建操作仍可能命中只读 APFS 并返回 `EROFS`，而已存在下层文件的修改同样没有 copy-up。这是 M2a 的重要待实机/探针确认点，root-level 探针通过不能替代三条目标写入验收。
- `bsd/vfs/vfs_syscalls.c:10441–10447` 和 `10764–10778` 在上层目录读到 EOF 后调用 `lookup_traverse_union` 继续读取下层目录，是顺序拼接/回落，不是文件 copy-up，也不应解读为同名项去重。

### M2a 离线实现边界

- 新增 `scripts/pudding_var_union_mount.c`：384 MiB tmpfs 覆盖 `/private/var`，flags=`MNT_UNION | MNT_NOSUID | MNT_NODEV` (`0x38`)；**有意不设 `MNT_NOEXEC`**，避免把 `/private/var` 下可能执行的 app/container 路径整体禁执行。
- 钩子位于 `[M2.9b]` 的 `caches_exec_source()`，顺序为 var union → Caches → tempdirs。为维持既有 tempdirs 子挂载，union 前先在 APFS synthetic namespace 准备原有两个挂载点；tempdirs 在 union 存在时解析回下层父 vnode。此为 M2a 的挂载顺序兼容，不涉及其它启动变量。
- `[PUVAR]` 覆盖 mount rc、statfs fstype/flags、探针文件 create/write/read/delete、已知下层 `db/com.apple.xpc.launchd`、上层/下层 readdir 回落，以及 `/private/var/log` 是否仍落到 `pudding_logram`；探针出口调用 `pudding_log_pump()`。
- 候选只从 83c9992c → 72cad1df 的冻结模板/对象链重链；早启动五对象、BootShim、FD、DTB 与完整 668 extents 必须保持既有门禁。此阶段只允许离线构建和 runner dry-run；没有设备启动授权。

### 离线构建与 runner dry-run 结果

- WSL Ubuntu 24.04 执行指定构建命令 `python3 build_pudding_watchdog_compat_candidate.py --display --keystore --var-union`。候选目录：[`pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx`](../../device-dump/pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx/)。镜像 [`pudding-display-gop-aks-var-union-1fbdf1d2.img`](../../device-dump/pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx/pudding-display-gop-aks-var-union-1fbdf1d2.img) SHA-256 `85ea69a62ec3743655846c9b4053e37054b671b763b0e267f82241b72d93527b`；prelinked kernel SHA-256 `b8e03a8e13dcd9440e462a11d837a57c3bff8546be7a0791fad4377b5d77d944`。`result.json` 记载完整 668 extents、五个早启动对象均 `reused_without_recompile=true`，var-union 源 SHA-256 `1d8f0631e64fbbf86d44f2825139695812958779fc0a89f29767bc3f73482388`。
- builder/runner 静态门禁通过，输出镜像内容差异仅 `kernel.macho` 与 `unixnu.toml`（后者仅保留既定 1200 秒自动返回参数及 display/AKS 参数）；ADT trustcache 未变。runner 命令 `python3 run_pudding_watchdog_compat_once.py <candidate> --display --var-union --dry-run` 返回 `DRY-RUN PASS`。dry-run 在 `android()`/ADB、任何 fastboot 调用和 transcript/once-marker 创建之前退出；未查询或操作设备。没有执行正式发布 gate。
- **M2a 仍未经实机验证。** `[PUVAR]` 的 `VNOP_READDIR` 探针分别扫描 tmpfs 上层并通过 `lookup_traverse_union` 访问下层；真正的 `getdirentries` syscall 合并路径由静态源码核对（`vfs_syscalls.c`），不是由该内核探针直接调用。探针 root-level 新建文件成功也不自动证明既有 APFS 下层目录中的三个目标创建成功；结合上面下层-only 父目录的源码路径，须以目标用户态 EROFS 是否消失作为决定性验收。实际 usermanagerd、backboardd 只能在用户另行授权后观察。当前停在离线候选，不启动，也不预先做 M2b。

## 2026-12-01 M2a 单次 RAM-only 实机验收（覆盖前述离线状态）

- 用户当轮说“启动”后，仅经 runner 对候选 `pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx` 做了一次 `fastboot boot`；SHA-256 `85ea69a62ec3743655846c9b4053e37054b671b763b0e267f82241b72d93527b`。未刷写、切槽或改 GPT；设备于 1190.1 秒后回到 Android，仍为 `_a`。日志：[`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx/boot-transcript.txt)、[`after.txt`](../../device-dump/pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx/after.txt)。
- `[PUVAR]`：挂载 `rc=0`，statfs=`tmpfs`，flags=`0x1038`；根目录探针 create/write/read/delete 全成功；已知下层目录可见（rc=0、visible=1）。但 lower readdir fallback 标记缺失，`/private/var/log` 检查 `rc=0x50`、accessible=0，最终 `PUVAR rc=0x50`。
- 目标用户态问题**仍在**：三条只读错误分别为 `init_featureflags` 的 `/Library/Preferences/FeatureFlags`（实际落到 `/private/var/preferences`）、`prng_seedctl` 的 `/var/db/prng.seed`、`softwareupdated` 的 `/private/var/mobile/MobileSoftwareUpdate/restore.log`。`usermanagerd` 首次启动返回 0，但之后反复以 `rv=0x6 ns=2 code=0x6` 退出；日志没有 `SIGABRT` 字样，也没有 `[PUEXEC] backboardd`。验收失败：根级 tmpfs 写探针不能代表下层目录目标写入成功。
- 本轮另启动的离线 var-overlay 构建已在 package 前取消；没有 `package-audit.json`、镜像或 result，临时 171 文件目录已删除。该尝试产生的临时代码/钩子已撤销；没有保留 M2b 实现或候选。未操作设备。
- **停止点：** M2a 已实机验证但失败；本记录不启动、不继续 M2b，等待用户下一条明确指示。

## 2026-12-01 M2b 离线候选与 runner 预检（等待新一轮上机授权）

- **M2a 实机验收结论：失败。** `/private/var` 的 tmpfs `MNT_UNION` 挂载成功，root 级 create/write/read/delete 探针成功；但三个既定目标仍报 EROFS。已知下层目录可见，但 lower readdir fallback 标记缺失，`/private/var/log` 可访问探针为 `0x50`；未观察到 `[PUEXEC] backboardd`。详见上文 M2a 实机记录及 `device-dump/pudding-display-gop-aks-var-union-1fbdf1d2-j70r1vpx/after.txt`。因此按 GUIDE C 的条件路线进入 M2b。
- **M2b 离线实现：** 普通 tmpfs 覆盖 `/private/var`（不设 `MNT_UNION`），384 MiB、32768 nodes，flags 为 `MNT_NOSUID | MNT_NODEV`（未设 `MNT_NOEXEC`）。覆盖前验证系统下层目录与清单；按已核对的 205 项清单复制 165 个目录、39 个文件和 1 个符号链接，文件逻辑总量 611715 bytes；随后重新挂载 logram、Caches 与 tempdirs。此为静态构建/预检设计，尚非实机运行结论。
- **候选：** `device-dump/pudding-display-gop-aks-var-overlay-c359fd1d-km8vzdtp/`。镜像 `pudding-display-gop-aks-var-overlay-c359fd1d.img` SHA-256 `bbffc2a0dc275bb5429d163b1ff17b532fbe1974fab3e657d0b276857fda1e28`；prelinked kernel SHA-256 `4f8208e4f94f535aef3450ba0d74cad7b5d25be975fdabffb46611cfd01ca9ff`。extent 表 668 条；五个早启动对象均 `reused_without_recompile=true`。候选包差异为 `kernel.macho` 与 `unixnu.toml`（既定 1200 秒返回参数/本候选启动参数），ADT trustcache 未变；无刷写、切槽、GPT 修改。
- **预检：** 构建命令 `python3 device-dump/build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay` 完成，prelink/offline checks passed。runner 命令 `python3 device-dump/run_pudding_watchdog_compat_once.py device-dump/pudding-display-gop-aks-var-overlay-c359fd1d-km8vzdtp --display --var-overlay --dry-run` 返回 `DRY-RUN PASS`，SHA-256 与镜像一致；runner 明确未查询设备、未运行 adb/fastboot，且没有 `boot-issued-once.txt` 或 `boot-transcript.txt`。未执行正式发布 gate 或配对 Data 流程。
- **停止点：** M2b 候选仅完成离线预检，`runtime_qualified=false`。本记录后不启动设备；等待用户在候选就绪后另行明确说“启动”。
## 2026-12-03 M2b observe 离线候选（等待当轮“启动”授权）

- **沿用本次实机观测，不推断根因：** 最近照片停在 `PUVAR probe delete rc=0`，其后没有 `PULOG`。这只能把上次停点限定在 probe delete 之后、首条 logram 标记之前；不能据此区分 logram 入口锁、`vnode_lookup`、`vfs_busy`、`namei` 或其他线程停滞。本轮没有设备运行证据。
- **离线日志/UFS 源码结论：** APFS `vn_rdwr` 的成功 UFS 读取会释放命令锁；读取路径不设置 `pudding_log.in_flush`。并发 flush try 可能短暂返回 `EBUSY`，但源码没有显示成功读长期持锁或把 `in_flush` 永久留为真。因此没有按阶段加同步 flush，也没有把“UFS 读导致永久刷盘失败”写成结论。
- **新增观测：** logram 路径在锁、根 vnode lookup、root mount busy、每个 lower `namei()`、每个 `kernel_mount()`、两个 `probe_scope()` 调用前后写 `[PUB]`，每条同时记录 `current_thread()`、中断上下文与中断开关。M2b 阶段写 `[PULS]` 屏幕边界以及 `started/ready/in_flush/seq/flushed/total_bytes/ufsready` 七个状态值。构建审计确认这些调用/字符串存在。
- **危险步骤默认后置/跳过：** `pudding_var_logram` 通过 `PE_parse_boot_argn` 读取，缺省为 0。本候选不传该参数，写探针成功后跳过 logram 重挂与其 mountpoint 检查，继续 Caches/tempdirs 子挂载并返回；构建审计和 runner dry-run 均确认此默认路径。未重编内核整树、UEFI、BootShim、FD 或 DTB。
- **构建期门禁：** System DMG `/private/var` 递归列表共 10994 项；205 项清单全部存在且类型一致。唯一显式排除根项为 `staged_system_apps`；其不纳入清单的 10789 个递归项均落在该排除项之下；missing/type-mismatch/unexpected 均为 0。清单仍为 165 dirs / 39 files / 1 symlink / 611715 bytes。
- **UFS 定向对象：** 仅从冻结候选 UFS 源与固定 VerifiedRoot/extent 头构建诊断对象；加入 PULS helper 并更新候选专属 `vrp: image` 标签。符号差异只新增 `_pudding_log_puls`，没有新增/移除 undefined 或其他定义符号；完整 extent 表为 668 条。五个早启动对象逐项核对为原样复用、未重编。
- **候选与预检：** 构建命令 `python3 build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay` 完成。候选 [`pudding-display-gop-aks-var-overlay-957e240c-vdqybwr7/`](../../device-dump/pudding-display-gop-aks-var-overlay-957e240c-vdqybwr7/)；镜像 `pudding-display-gop-aks-var-overlay-957e240c.img` SHA-256 `12d0f9cf707518f544a6e4e8b6f2f70627134413c14940856e47b2125528e2bb`；prelinked kernel SHA-256 `69fc32c87770d9ef7ca42ab04c1f72de04b0bc42b456b66a620b6d9c293784ff`。runner 命令 `python3 run_pudding_watchdog_compat_once.py pudding-display-gop-aks-var-overlay-957e240c-vdqybwr7 --display --var-overlay --dry-run` 返回 `DRY-RUN PASS`，设备未查询，未运行 adb/fastboot。正式发布/package gate 未运行，`runtime_qualified=false`。
- **验收边界/风险：** `logram` 默认不挂载时，tmpfs 对 AF_UNIX socket vnode/bind 的行为尚未验证，launchd 的 `/private/var/run/syslog` bind 可能失败。尚无本候选的 EROFS、`usermanagerd`、`backboardd` 或桌面运行证据。此轮只完成离线并停在候选待启动状态；不得自行启动，等用户当轮说“启动”。

### 2026-12-03 M2b observe 屏幕照片补充（修正“无可用运行诊断”边界）

用户随后提供了本次卡住时拍摄的最后屏幕；因此，runner 的“没有新的持久化镜像日志”仍成立，但“本次启动没有可用诊断证据”不再成立。照片可读到：source dirs/files 为 `0xa5/0x27`，symlinks 行受挖孔遮挡但似为 `1`，source bytes `0x95583`；logram detach rc=0；tmpfs overlay mount rc=0，fstype `tmpfs`、flags `0x18`。复制 rc=0，entries/dirs/files/symlinks/bytes 为 `0xcd/0xa5/0x27/0x1/0x95583`（205/165/39/1/611715）；Caches、mobile tmp、dirs_cleaner 三个目标 rc 均为 0；探针 write/read/delete rc 均为 0。

照片中每个已显示的 PULS 状态采样均为 `started=1`、`ready=1`、`in_flush=0`、`seq=0`、`flushed=0`、`ufsready=1`。末行是 `PUVAR probe delete rc=0`，之后未见 `PULS probe-post`、`logram-pre/skip`、Caches/tempdirs 子挂载结果或 `M2b complete`。按源码顺序，停点可限定在探针 unlink 成功后、`var_overlay_probe_db()` 清理 vnode 引用/返回并打出 `probe-post` 之前这一段；照片不足以再精确到某条指令或具体锁。`seq/flushed=0` 与目前尚未到 hook 出口的停点相符，不单独证明 UFS 故障。现有证据证明覆盖挂载、清单复制和探针成功，但不能证明 M2b hook 完成、EROFS 消失或进入桌面。不要自动再启动。

## 2026-12-03 M2b probe vnode cleanup candidate（离线，等待“启动”）

- **根因边界：** 本次屏幕最后显示 `PUVAR probe delete rc=0`，没有显示 `probe-post`。对照实现，删除标记之后的首个实际资源释放是仍持有的探针文件 vnode `vnode_put(file)`，其次才是目录 vnode 释放和探针函数返回。照片把停点缩小到了探针删除成功之后、探针函数/PULS 返回标记之前，但尚不能证明是哪个 `vnode_put` 卡住。
- **最小候选改动：** 在 `scripts/pudding_var_overlay_mount.c` 中，探针文件 `vnode_close()` 成功/返回后立即 `vnode_put(file)` 并清空指针，再执行 unlink；这样不把已关闭文件的 vnode 引用留到 unlink 之后。围绕 file/check/directory 的 vnode 释放与探针函数返回增加屏幕 begin/done 标记，并在调用方输出探针函数返回与 rc。挂载、清单复制、日志参数及其他对象未改。此为针对可疑生命周期顺序的最小修复尝试，实机验证前不宣称根因已确认或问题已修复。
- **构建：** WSL 命令 `python3 build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay` 完成；使用隔离候选构建流程，没有运行 `unixnu build kernel`，没有重编 UEFI、BootShim、FD 或 DTB。System DMG gate 通过：10994 项、manifest 205 项、missing/type mismatch/unexpected 均为 0。早启动五对象均复用未重编，extent 表 668 条。候选内核编译、prelink 和离线检查通过；构建输出仅有既有 clang unused-argument 与缺失 framework/library 搜索目录警告。
- **候选：** `device-dump/pudding-display-gop-aks-var-overlay-2746cc52-1el3nu0w/`；镜像 `pudding-display-gop-aks-var-overlay-2746cc52.img` SHA-256 `cc712b29135d0e4be3641434a67481fa5754d999671864db193754078c28709e`；prelinked kernel SHA-256 `448ad47c9348ba7dd4aff51ee766e40b301f11e04751e7b5503957320bdf94cd`。
- **预检/边界：** runner `--display --var-overlay --dry-run` 返回 `DRY-RUN PASS`，明确未查询设备、未执行 adb/fastboot。本次未上机，`runtime_qualified=false`；不自动启动，等待用户另行明确说“启动”。

## 2026-12-03 M2b probe-cleanup candidate 实机启动记录

- **授权与执行：** 用户在本轮明确说“启动”。对候选 `pudding-display-gop-aks-var-overlay-2746cc52-1el3nu0w` 仅提交一次 runner `fastboot boot`。设备 `fb5d5292` / `pudding`，槽位启动前后均 `_a`；Fastboot Sending/Booting 均 `OKAY`。没有刷写、切槽或修改 GPT。
- **返回：** 934.7 秒后 Android 可访问，boot ID 从 `e21a427a-d179-4ba6-a44b-c09ec64bf3c9` 变为 `824d0496-c68c-4272-8280-8723d0a47deb`。
- **持久日志：** runner 前后 FIEMAP 镜像 SHA-256 完全相同，均为 `adf64cee43d52f53e7e3ba4212cfd3ad5559956114741041f6c28aba94c4974c`；seq/total 均为 0。runner 以 `No fresh image-tagged kernel log` 停止，未重试。由于 ring/header 游标为零，`after.txt` 中字符串不能可靠归属于本次启动。
- **结论边界：** 此候选的屏幕结果尚未收到，因此无法确认新增 vnode 清理标记是否越过上一轮停点，不能声称修复成功或失败。等待用户提供本次屏幕最后一屏；`runtime_qualified=false`。

## 2026-12-06 M2b probe double-`vnode_put` 根因定位与离线修复候选（等待当轮“启动”授权）

- **源码实锤根因：** 核对 XNU `bsd/vfs/vfs_subr.c`（L7744–L7755）确认 `vnode_close(vp, flags, ctx)` 在调用 `vn_close()` 之后**内部已调用 `vnode_put(vp)`** 释放 `vnode_open()` 持有的唯一 `iocount`；若调用方再额外调用 `vnode_put(vp)`，会立即触发 `vnode_put_internal_locked()`（`vfs_subr.c` L6374–L6376）的 `if (vp->v_iocount < 1) panic("vnode_put(%p): iocount < 1", vp)`。
- **对照与历史现象合理解释：** 同文件 `var_overlay_copy_file()`（L389–L392）与已实机通过的 `pudding_caches_mount.c` `caches_probe_tmpfs()`（L107–L110）在 `vnode_close()` 后均**不调用** `vnode_put()`；唯有 `var_overlay_probe_db()` 多调了一次 `vnode_put(file)`。这同时解释了：
  1. `957e240c` 即使默认跳过 logram 重挂（`pudding_var_logram=0`），仍精确停在 `PUVAR probe delete rc=0` 之后、`[PULS] probe-post` 之前；
  2. `2746cc52` 仅把多余的 `vnode_put(file)` 从 `unlink1()` 之后挪到 `unlink1()` 之前，并未删除，因而依然会命中同一 `iocount < 1` panic；
  3. 连续四轮 M2b（`52c4d15e` / `20da3ee2` / `957e240c` / `2746cc52`）持久 UFS 日志 `seq/total=0`——内核在持有 `vp->v_lock` spin lock 时即触发 panic，未走到函数末尾的 `pudding_log_pump()` 与周期刷盘（而非 APFS 复制破坏 UFS 刷盘；`957e240c` 屏幕 PULS 已显示 `started=1 ready=1 in_flush=0 ufsready=1`）。
- **最小离线修复：** 仅修改 `UniXNU-pudding/scripts/pudding_var_overlay_mount.c` 的 `var_overlay_probe_db()`（保留纯 LF 行尾）：移除 `vnode_close(file, FREAD | FWRITE, ctx)` 之后冗余的 `vnode_put(file)` 及对应临时 begin/done 标记，并保留 `file = NULLVP;` 与 `[PUVAR] probe function return\n`；保留 `check` / `directory` 的合法 `vnode_put()`；不改挂载逻辑、清单、子挂载、日志参数或其它对象。已核对同链路后续调用的 `pudding_caches_mount.c` 与 `pudding_tempdirs_mount.c` 均无同类 double-`vnode_put` 问题，且 205 项清单包含全部必需父目录（`root/Library/Preferences`、`mobile`、`run`、`db`、`preferences`）。
- **构建与离线核验：**
  - 命令：`wsl.exe -d Ubuntu-24.04 -- python3 <workspace>/device-dump/build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay`（增量重链，未跑 `unixnu build kernel`，未重编 UEFI/BootShim/FD/DTB）。
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda/`](../../device-dump/pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda/)
  - Tag：`b5d49ddb5dcd4ec7b8c511d9ce042273`
  - 镜像：`pudding-display-gop-aks-var-overlay-b5d49ddb.img`，SHA-256 `fa61a9505a302c027333b3aed8ead2acfb69139cd5d17cfe9fc0848ffd324990`
  - Prelinked kernel SHA-256：`657778a2cd366de37150bcc0e1fef9ce14bf9603e48f84d3fe493e8ea6304d90`（Native link SHA-256：`92c1d8d4e844ed4f64ca26d090a6e1b01a8cee9e528c0a5f5edfd42fee0f3483`）
  - 门禁：System DMG 递归门禁通过（`entries=10994 manifest=205 known-excluded=10789 missing=0 type-mismatch=0 unexpected=0`）；5 个早启动对象全部 `reused_without_recompile=true`；extent 表 `668` 条；FAT 仅变更 `kernel.macho` 与 `unixnu.toml`（`adt_trustcache_unchanged=true`，`pudding_reboot_after=1200`）；反汇编 `_var_overlay_probe_db` 确认 `_vnode_close` 之后直接进入 `_unlink1`、无冗余 `_vnode_put`。
  - Runner 预检：`wsl.exe -d Ubuntu-24.04 -- python3 <workspace>/device-dump/run_pudding_watchdog_compat_once.py <workspace>/device-dump/pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda --display --var-overlay --dry-run` 返回 **`DRY-RUN PASS`**，未查询设备，未运行 adb/fastboot。
- **验收预期与边界：** 当前为纯离线候选，`runtime_qualified=false`，等待用户在当轮明确说“启动”后经 runner 执行单次 RAM-only `fastboot boot`（不刷写、不切槽、不改 GPT）。上机后预期先看到 `PUVAR probe delete rc=0` → `[PUVAR] probe function return` → `[PULS] probe-post` → `[PUVAR] logram remount skipped` → `PUVAR caches/tempdirs mount rc=0` → `[PUVAR] M2b complete phase=complete` 且持久 UFS 日志恢复非零刷新；随后重点观察三处 EROFS 是否消失、`usermanagerd` 是否稳定、`[PUEXEC] backboardd` 是否出现，以及在未挂 logram 模式下 `launchd` 对 `/private/var/run/syslog` 的 AF_UNIX bind 表现。

## 2026-12-06 M2b `b5d49ddb` 单次 RAM-only 实机验收（M2b 首次全通）

- **授权与执行：** 用户在当轮明确说“启动”。经 runner 对 [`pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda`](../../device-dump/pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda/)（镜像 SHA-256 `fa61a9505a302c027333b3aed8ead2acfb69139cd5d17cfe9fc0848ffd324990`）提交唯一一次 `fastboot boot`（`Sending` / `Booting` 均 `OKAY`，`0.469s`），无刷写、无切槽、无 GPT 修改。
- **返回与持久日志：** 用户见后续日志进入循环后手动复位，设备于 **861.3 秒**后回到 Android `_a`（boot ID `3170d30d-...` → `ddc13ee9-...`）。**持久 UFS 日志彻底恢复**：FIEMAP 668 行校验通过，`seq=4016`、`total=290067` bytes、`after.bin` SHA-256 `5bb618dd3acadcea2834f957ced6a21557a3dd749e32ff298cd422edec53ff2c`，日志见 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-b5d49ddb-sbtiixda/after.txt)（10,288 行），无任何内核 panic。
- **M2b 全阶段实机通过：**
  - `PUVAR source manifest rc=0`（205 项 / 165 dirs / 39 files / 1 symlink / 611,715 bytes）→ `PUVAR logram detach rc=0` → `PUVAR overlay mount rc=0`（`fstype=tmpfs`，`flags=0x1018`）→ `PUVAR copy rc=0` → `PUVAR caches/mobile tmp/cleaner target rc=0` → `PUVAR probe write/read/delete rc=0` → `[PUVAR] probe function return` → `PUVAR probe function rc=0` → `[PUVAR] logram remount skipped` → `PUCACHE rc=0` → `PUTMP rc=0` → **`[PUVAR] M2b complete phase=complete`、`PUVAR rc=0`**。
  - 同时证实未挂 logram 时，`launchd` 在 tmpfs 上直接完成 syslog 初始化（`launchd logging initialized. name: com.apple.xpc.launchd pid: 1`），无 syslog bind 报错。
- **用户态显著改善（对比 M1 `72cad1df`）：**
  - **三处 `Read-only file system` 全部清零**（`init_featureflags`、`prng_seedctl`、`softwareupdated` 均不再报 EROFS）。
  - **5 个此前高频崩溃/重启的核心守护进程全部稳定存活**：`containermanagerd_system`（90 次重启 → 0 次退出，存活）、`containermanagerd`（存活）、`tccd`（20 次 SIGTRAP → 0 次，存活）、`cryptexd`（17 次崩溃 → 0 次，存活）、`logd`（4 次重启 → 0 次，存活）；**`securityd` 首次拉起并存活**；`auearlyboot` 退出码由 `0x100` 变为 `0x0`。
  - 显示内核侧保持 `PUDISP stage=0xa` / `registered=1`；AKS 应答正常（4 次 open、28 次 call 全返回 `0`）；`watchdogd`（PID 52、112）均正常走 `MonitoringDisabled` 退出 `0`。
- **剩余阻塞（仍未出帧，`PUDISP client=0`、`frame copied=0`）：**
  1. **`backboardd` 仍 0 次出现在 `[PUEXEC]`**（`SpringBoard` PID 26 已拉起存活）。核对 21H461 `com.apple.backboardd.plist` 为 `RunAtLoad=True`、`KeepAlive=True`、`UserName=mobile`、`_Conclave=com.apple.backboardd.conclave`。同时日志中出现 **23 个 `xpcproxy` 进程（PID 30、31、41、49、53、54…）启动后一直存活、既未退出也未 `exec` 到目标程序**。
  2. **`usermanagerd` 仍在崩溃循环**：`[PUEXIT] usermanagerd[...] rv=0x6 ns=2 code=0x6`（SIGABRT，共 14 次；仅早期 boot task PID 12 正常退出 0）。
  3. **`keybagd` 明确报 Data Protection 不支持**：`Unable to set /private/var//tmp to class D!`、`mount point (/private/var) does not support Data Protection`。
  4. 其余仍在循环的进程：`biomed`（19 次 `rv=0x100`）、`fairplayd.A2`（19 次退出 `0`，较 M1 的 `0xff5abe00` 异常退出已有改善）。
- **下一步方向（先离线排查）：**
  - 离线逆向 `/usr/libexec/usermanagerd` 查明 SIGABRT 精确触发点（是否与 Data Protection / keybag / Data 卷挂载点有关），并核查 `xpcproxy` 卡住（23 个未 `exec` PID）是否包含 `backboardd` 以及是否需要补充 `[PUEXEC]` 打印 `xpcproxy` 目标 label、`usermanagerd` 崩溃 PC/LR 或 `owner-dataprotect`（class D 模拟）支持。

## 2026-12-06 M2b `usermanagerd` SIGABRT 逆向定位与 `ephemeral_storage` 离线候选 `6f17fcc0`（等待当轮“启动”授权）

- **离线逆向实锤结论：**
  1. **`usermanagerd` 14 次 `SIGABRT`（`rv=0x6 ns=2 code=0x6`）根因**：反汇编 21H461 `/usr/libexec/usermanagerd` `main()`（`0x100053188–0x1000531c4`）确认其先调用 `_os_variant_uses_ephemeral_storage("com.apple.mobile.keybagd")`（读取内核 sysctl `hw.ephemeral_storage`）。若为 `1` 则跳过持久化会话初始化并直接注册 XPC 服务进入 `CFRunLoopRun()`；若为 `0`/缺失则进入 `0x10001bac0`，并在 `0x1000a6000 → 0x10005173c` 执行 `abort_with_reason(2, 6, "Daemon failed to load persona manifest.", 0)`。解包检查冻结 `kernel.macho.adt` 确认不含 `/chosen/ephemeral-storage`，故 `bsd/kern/kern_mib.c` 返回 `EINVAL`。
  2. **`xpcproxy` 与 `backboardd` 排查**：`mediaserverd`（`UserName=mobile` 且带 `_Conclave`）、`routined`、`healthd`、`tccd` 均成功穿过 `xpcproxy`，排除 `UserName=mobile` 或 `_Conclave` 单独阻断；`launchd.plist` 缓存确认 `com.apple.backboardd` 为 `RunAtLoad=True`、`KeepAlive=True` 且无排除条件，而 `xpcproxy` 存在 `_getpwnam` / `com.apple.xpc.roleaccountd` / `cryptex_trampoline_upgrade_wait` 等同步路径。
- **最小单变量离线改动（不动冻结 ADT）：**
  1. **核心变量（`kern_mib.c` + `pudding_ephemeral_storage=1`）**：在 `build_pudding_watchdog_compat_candidate.py` 新增 `compile_var_overlay_kern_mib()`（源 `bsd/kern/kern_mib.c` 已确认与 `stage-r36` 逐字节一致），仅在 `--var-overlay` 模式下将 `sysctl_load_devicetree_entries()` 扩展为：若 DT 未设 `ephemeral-storage` 且启动参数带 `pudding_ephemeral_storage=1`，则置 `ephemeral_storage = 1; property_existence.ephemeral_storage = 1;` 并打印 `[PUMIB] hw.ephemeral_storage=1 (boot-arg)`，如实反映当前 `/private/var` 为 RAM 易失 `tmpfs`。符号审计确认 `kern_mib.o` 仅新增 `_pudding_fbcon_mark` 一项 undefined symbol，无定义符号变更。
  2. **纯观测增强（`kern_exec.c`）**：在 `[PUEXEC]` 中，当可执行文件名为 `xpcproxy` 且 `ip_argc >= 2` 时，边界安全地输出 `argv[1]`（目标 job label），格式 `[PUEXEC] pid=%d xpcproxy <label>`，以便精确看清卡住的 `xpcproxy` 是否包含 `com.apple.backboardd`。
  3. 同步更新 `run_pudding_watchdog_compat_once.py` 门禁（校验 `pudding_ephemeral_storage=1` 参数、`kern_mib.o` 哈希及 `[PUMIB]` 标记计数），非 `--var-overlay` 路径完全不受影响。
- **构建与预检结果：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b/`](../../device-dump/pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b/)
  - Tag：`6f17fcc09f5441b589667be5612f133b`
  - 镜像：`pudding-display-gop-aks-var-overlay-6f17fcc0.img`，SHA-256 `594974cda1cf51d81a0fd6fc6a9d97aa9a487ec3982378312a99766a6d78c489`
  - Prelinked kernel SHA-256：`1b9f61b60554f27741a0ce6ba00928a419a292795b050e16b4156af1b944ae29`（Native link SHA-256：`3ea6f03e4ee55d18bec124ee4c529eb1247507b3e6d6f800fda3661368e36836`；`kern_mib.o` SHA-256：`1a0f63b6c358c094f5982998f073f6d56828105c7869fad54686d1cd787471e5`）
  - 门禁：System DMG 10,994 项递归门禁通过；5 个早启动对象全部 `reused_without_recompile=true`；extent 表 668 条；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；内核字符串验证 `[PUMIB]` 与 `[PUEXEC] pid=%d xpcproxy %.*s` 均在位。
  - Runner 预检：`run_pudding_watchdog_compat_once.py .../pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b --display --var-overlay --dry-run` 返回 **`DRY-RUN PASS`**，未查询设备、未运行 adb/fastboot。
- **边界与上机验收点：** 当前为纯离线候选，`runtime_qualified=false`，等待用户在当轮明确说“启动”后经 runner 执行单次 RAM-only `fastboot boot`。上机后重点观察：① `[PUMIB] hw.ephemeral_storage=1 (boot-arg)`；② `usermanagerd` 是否停止 `SIGABRT` 循环；③ 卡住的 `xpcproxy` 具体是哪些 job label、`com.apple.backboardd` 是否成功 `exec` 并打开 `PUDISP` 客户端出帧。

## 2026-12-06 `6f17fcc0` 单次 RAM-only 实机验收（`usermanagerd` 根治、全用户态解锁）

- **授权与执行：** 用户在当轮明确说“启动”。经 runner 对 [`pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b`](../../device-dump/pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b/)（镜像 SHA-256 `594974cda1cf51d81a0fd6fc6a9d97aa9a487ec3982378312a99766a6d78c489`）提交唯一一次 `fastboot boot`（`Sending` / `Booting` 均 `OKAY`，`0.462s`），无刷写、无切槽、无 GPT 修改。
- **返回与日志回绕：** 设备于 **1154.4 秒**后安全回到 Android `_a`（boot ID `ddc13ee9-...` → `b7b99373-...`），FIEMAP 668 行通过。持久日志产生 **`seq=14781`、`total=4,529,624` bytes（4.53 MB）**，`after.bin` SHA-256 `e470b51816ec4dfcedac3968dfe2a2c8ca3b8a7599ff2e16c3db5c06aae4626c`。由于总日志超过 1 MiB 环形缓冲容量的 4.5 倍，最早的 3.5 MB（含镜像 tag、`PUMIB`、`PUVAR`、`PUDISP` 初始化及早期守护进程启动段）被回绕覆盖，导致 runner 报 `No fresh image-tagged kernel log` 并正常停止。日志尾部（33,844 行）保存于 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-6f17fcc0-tn6rpt7b/after.txt)。
- **实机突破验证：**
  1. **`usermanagerd` 14 次 `SIGABRT` 彻底消失**：尾部 1 MiB 中 0 次崩溃/重启。
  2. **23 个卡死 `xpcproxy` 全部解锁**：尾部 1 MiB 记录 448 次 `xpcproxy` 退出全部为 `rv=0x0`；新加的 `xpcproxy <label>` 跟踪工作正常；系统总进程推进至 **PID 694+**，126 个独立服务（含 `com.apple.datamigrator`、`bluetoothd`、`assetsd`、`locationd`、`searchd`、`sharingd`、`fileproviderd`、`fontservicesd`、`medialibraryd`、`homed`、`maild`、`remindd`、`assistantd`、`chronod` 等）全面启动运行。
  3. **`SpringBoard` 从静止变为实际运行**：不再停死在 PID 26，尾部记录到 PID 297、358、418、503、693 连续拉起并运行到 `rv=0x5 ns=2 code=0x5`（`SIGTRAP`）。
- **新发现的两个关键问题：**
  1. **日志环被自激刷屏淹没（约占 70%+ 容量）**：尾部 33,844 行中仅 `log: wr err=0x10` 就占 11,696 行、加上 `log: wr blk=...` 共超过 23,000 行；其次是 `[O] /etc/group`（2,161 行）与 `alias seen / apfs: dyld dir alias hit / mm: mac allow`（5,200+ 行）。这导致启动前半段的 `PUDISP` 与 `backboardd` 证据全部被冲掉，无法确认 `backboardd` 是否已常驻存活或是否已打开显示客户端。
  2. **13 个用户态守护进程集中报 `rv=0x6 ns=8 code=0x1`（`OS_REASON_OBJC` 未捕获 `NSException`）**：包括 `CommCenterMobileHelper`(17)、`chronod`(15)、`assetsd`(15)、`symptomsd-diag`(15)、`remindd`(14)、`adprivacyd`(13)、`fileproviderd`(13)、`triald`(10)、`identityservicesd`(7)、`sharingd`(7)、`WirelessRadioManagerd`(7)、`homed`(6)、`locationd`(4)，以及 `SpringBoard`(5 次 `SIGTRAP`)。高度指向缺少 `/private/var` 的 Data Protection（class D）支持（`myron`/`sheng` 的 `owner-dataprotect=1`）或需读取 `p_exit_reason` 异常字符串确认具体原因。
- **下一步方向：**
  1. 静默 `pudding_ufs.c` 的 `log: wr err=0x10` / `log: wr blk=` 自激刷屏，并在 `[PUEXIT]` 中打印 `os_reason` 描述（或 `SpringBoard`/`backboardd` 状态），确保 1 MiB 日志环不再回绕，完整看清 `backboardd` 和 `PUDISP` 实机轨迹；
  2. 同步评估接入 `owner-dataprotect`（在可写 tmpfs `/private/var` 上模拟 Data Protection class D）以消除 `OS_REASON_OBJC` 异常与 `keybagd` Data Protection 报错。

## 2026-12-06 M2b `owner-dataprotect=1` + 日志降噪 + 异常描述离线候选 `9d17e5cf`（等待当轮“启动”授权）

- **离线改动（仅限 `--var-overlay` 路径，不动冻结 ADT / 早启动 5 对象 / 668 extents）：**
  1. **核心单变量修复（`bsd/vfs/kpi_vfs.c` + `owner-dataprotect=1`）**：核对 `kpi_vfs.c` 与 `stage-r36` 逐字节一致，且 `kern_descrip.c` 的 `F_GETPROTECTIONCLASS` / `F_SETPROTECTIONCLASS` 直接走 `VNOP_GETATTR` / `VNOP_SETATTR`。在 `build_pudding_watchdog_compat_candidate.py` 新增 `compile_var_overlay_kpi_vfs()`，参照 `UniXNU-sheng` 的 `owner-dataprotect=1` 在无 `MNT_CPROTECT` 的可写卷（即 `/private/var` `tmpfs`）的 `VNOP_GETATTR` / `VNOP_SETATTR` / `VNOP_CREATE` 中模拟 Data Protection class D（`4`），并对不支持 xattr 的 `tmpfs` 提供平滑兜底；启动后首次触发打印 `[PUDP] owner-dataprotect=1 enabled`。符号审计仅新增 `_PE_parse_boot_argn` 与 `_pudding_fbcon_mark`。
  2. **静默日志环自激刷屏（`compile_var_overlay_ufs()`）**：将 `pudding_ufs.c` 中 `log: wr err` / `log: wr blk` 的记录限定为 `error != EBUSY`（仍保留真实非 `EBUSY` 写入错误），消除占 70%+ 容量的 `log: wr err=0x10` 自激循环，避免 1 MiB 日志环回绕覆盖启动前半段（`PUMIB` / `PUVAR` / `PUDISP` / `backboardd`）。
  3. **异常描述诊断（`build_pudding_display_objects.py` `kern_exit.c`）**：在 `[PUEXIT]` 后安全解析 `p->p_exit_reason->osr_kcd_buf` 中的 `EXIT_REASON_USER_DESC`（`0x1002`），对 `OS_REASON_OBJC`（`ns=8`）、`SIGTRAP`/`SIGABRT`（`ns=2`）及 `SpringBoard`/`backboardd` 打印 `[PUEXIT-DESC] <name>[<pid>] <desc>`，不新增任何外部符号。
  4. 同步更新 `run_pudding_watchdog_compat_once.py` 门禁（校验 `owner-dataprotect=1`、`kpi_vfs.o` 哈希及 `[PUDP]` / `[PUEXIT-DESC]` 统计）。
- **构建与预检结果：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7/`](../../device-dump/pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7/)
  - Tag：`9d17e5cf0177433494b23247a3a7afd2`
  - 镜像：`pudding-display-gop-aks-var-overlay-9d17e5cf.img`，SHA-256 `ada1afc821e90fa2e9599c59a4a97161bd6ff4542829a69ec8847ccdc5423afc`
  - Prelinked kernel SHA-256：`adead962ebc25b0a5e02d0486cf8dd9a2e5497ac9bd368646a3f4d7695e10e1d`（Native link SHA-256：`bb35b07f369cabac48bf33e6208c548224af26056e40602bd361b5863fa1a407`；`kpi_vfs.o` SHA-256：`441b5c295c177e5cbc0308bb8b66f62c55c5959953a91cff0ea075c91949e5e9`）
  - 门禁：System DMG 10,994 项递归门禁通过；早启动 5 对象全部原样复用；extent 表 668 条；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；内核确认包含 `[PUDP]` 与 `[PUEXIT-DESC]`。
  - Runner 预检：`run_pudding_watchdog_compat_once.py .../pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7 --display --var-overlay --dry-run` 返回 **`DRY-RUN PASS`**，未查询设备、未运行 adb/fastboot。
- **边界与上机验收点：** 纯离线候选，`runtime_qualified=false`，等待用户当轮明确说“启动”经 runner 执行单次 RAM-only `fastboot boot`。上机后重点观察：① 1 MiB 持久日志环不再回绕，完整保留 `PUMIB` / `PUDP` / `PUVAR` / `PUDISP` 与 `backboardd` 启动轨迹；② `OS_REASON_OBJC` 崩溃数量是否大幅下降；③ 若 `SpringBoard` 或其他服务仍有崩溃，直接从 `[PUEXIT-DESC]` 拿到精确异常原因字符串。

## 2026-12-06 `9d17e5cf` 单次 RAM-only 实机验收（零日志回绕、`backboardd` 首次常驻并打开 `PUDISP`、`libobjc-trampolines.dylib` 根因实锤）

- **授权与执行：** 用户在当轮明确说“启动”。经 runner 对 [`pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7`](../../device-dump/pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7/)（镜像 SHA-256 `ada1afc821e90fa2e9599c59a4a97161bd6ff4542829a69ec8847ccdc5423afc`）提交唯一一次 `fastboot boot`（`Sending` / `Booting` 均 `OKAY`，`0.465s`），无刷写、无切槽、无 GPT 修改。
- **返回与完整无回绕日志：** 用户观察到后期循环后手动重启，设备于 **811.2 秒**后安全回到 Android `_a`（boot ID `b7b99373-...` → `ba80196b-...`），FIEMAP 668 行通过。持久日志产生 **`seq=9092`、`total=585,374` bytes（585 KB，21,481 行，0 次回绕）**，`after.bin` SHA-256 `55b1d9b880dd6b9097d1f4ba22f063c7ad0646570f573748eb4af166f366095f`，完整日志保存于 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-9d17e5cf-51g0tpq7/boot-transcript.txt)。`log: wr err` 从上一轮 11,696+ 行彻底归零。
- **历史性实机突破：**
  1. **三大核心开关全部实机激活**：`[PUMIB] hw.ephemeral_storage=1 (boot-arg)`（1 次）、`[PUDP] owner-dataprotect=1 enabled`（1 次）、`PUVAR rc=0`、`PUAKS open=4 / call=32` 全部生效；`keybagd[11]` 启动任务输出 `DEVICE HAS EPHEMERAL DATA VOLUME, SKIP INIT` 并以 `0` 退出。
  2. **`backboardd` 首次在 Pudding 实机启动并常驻，且首次打开显示客户端**：`L5877 xpcproxy com.apple.backboardd` → `L6401 [PUEXEC] pid=57 backboardd`，全程零退出。**`PUDISP client pid/type` 首次触发 4 次**：`IOMFB_FDR_Loader[85]`（`0x55`）、`MobileGestaltHelper[93]`（`0x5d`）、**`backboardd[57]`（`0x39`）**、`PerfPowerServices[73]`（`0x49`）。目前 `scanout released=0`、`frame copied bytes=0`（首帧尚未提交）。
  3. **核心用户态守护进程大面积常驻存活**：`runningboardd[26]`、`mediaserverd[29]`、`misd[35]`、`tccd[39]`、`keybagd[45]`、`amfid[47]`、`backboardd[57]`、`containermanagerd[64]`、`usermanagerd[88]`、`containermanagerd_system[91]`、`MobileGestaltHelper[93]`、`ReportCrash[94]`、`audiomxd[100]`、`securityd[106]`、`mobileactivationd[107]`、`installd[342]` 均正常运行且无崩溃。
- **精准根因定位（三大剩余崩溃类）：**
  1. **17 个守护进程 121 次 `OS_REASON_OBJC`（`rv=0x6 ns=8 code=0x1`）——100% 同一根因实锤**：全部 121 条 `[PUEXIT-DESC]` 均为 `couldn't dlopen libobjc-trampolines.dylib: dlopen(/usr/lib/libobjc-trampolines.dylib, 0x0106): tried: '/usr/lib/libobjc-trampolines.dylib' (no such file, not in dyld cache)`。
     - **离线 DMG、Trustcache 与 `dyld` / `Sandbox.kext` 完整根因审计（修正早期关于 `MNT_UNION` 与 lookup 回退的初步判断）**：
       1. OS 根卷 `044-76040-038.dmg` 确实不含 `/usr/lib/libobjc-trampolines.dylib`，但已自带真实的 `/System/Cryptexes/OS -> ../../private/preboot/Cryptexes/OS` 符号链接；`Cryptex1,SystemOS`（`044-76034-038.dmg`）共含 2,182 项条目（部分顶层目录与 OS 根重叠），包含 `/usr/lib/libobjc-trampolines.dylib`（mode `0100755`，root:wheel），其 cdhash `fac8b0f655abd6235bb6f793ebfe747338d134af` **已存在**于冻结镜像 `9d17e5cf.img` 与 `payload.img` 的 trustcache 中，无需改动 trustcache。
       2. 反汇编 21H461 `dyld`（`PathOverrides::forEachPathVariant` @ `0x22b30` 与 `_ignite` / `__graft_fetch_fire`）并对照 `9d17e5cf/after.txt` 全部 131 次 `OS alias hit` 及预链 `Sandbox.kext` 确认：上游 `offline-owner-systemos-mount.patch` 的 `XNU_OWNER_UNION_SYSTEMOS` 默认值为 `0`（仅是可选模式之一，并非默认将 Cryptex 叠挂到 `/`），正常 iOS 路径依赖 `dyld` 将 `_cryptexOSPath` 前缀拼接到 `/usr/lib/...` 上。
       3. 精确失效链：Pudding 当前将 `Cryptex1,SystemOS` 直接挂载于 `/private/preboot` 并靠 `pudding_cryptex_alias_lookup()` 截获 `/System/Cryptexes/OS` 返回 `/private/preboot` 根 vnode。但预链 `Sandbox.kext` 仅放行 `/System/Cryptexes` 与 `/private/preboot/Cryptexes`（不放行 `/private/preboot/System/...` 或 `/private/preboot/usr/...`）。因此 41 次非受限/宽松进程（含 `SpringBoard`、`bluetoothd`、`accountsd` 等）`_ignite()` 成功并设置 `_cryptexOSPath="/private/preboot"`（0 次 `OS_REASON_OBJC`）；而全部 17 个受限 `OS_REASON_OBJC` 守护进程（及 `dmd`/`assistantd`/`fitcored` 等共 90 次）在 `_ignite()` 中对 `/private/preboot/System/Library/Caches/com.apple.dyld` 触发 `EPERM`，导致 `_cryptexOSPath` 保持 `NULL`，回落到 `/System/Library/Caches/com.apple.dyld/` 后，后续 `dlopen("/usr/lib/libobjc-trampolines.dylib")` 不再尝试 Cryptex 前缀而触发 `OS_REASON_OBJC`。这也证明在 `apfs_vnop_lookup()` 补查 `/private/preboot/...` 仍会被 `Sandbox.kext` 拒掉，必须将挂载点重定位到标准路径 `/private/preboot/Cryptexes/OS`。
  2. **`SpringBoard`（14×）与 `fitcored`（9×）报 `rv=0x5 ns=2 code=0x5`（`SIGTRAP`）**：无 `EXIT_REASON_USER_DESC`（原始 `brk` 陷阱而非 `abort_with_reason`）；核对 `stage-r36` 确认 `native-priv-work-interval.patch` 与 `native-work-interval-soft-fail.patch` 已在基线中。需在下一步补齐崩溃线程 `PC`/`LR`/镜像偏移与 `__DATA,__crash_info` 读取及 `PUDISP` 客户端调用统计（`native_legacy_clients_dump()`）。
  3. **`dmd`（12×）与 `assistantd`（11×）报 `rv=0x6 ns=2 code=0x6`（`SIGABRT`）**：无 `USER_DESC`，且两者在 `9d17e5cf` 中均命中 `_ignite()` 回落；预期随 Cryptex 重定位及新增 `__crash_info` 诊断在下一次授权实机中明确归因或缓解（实际效果待上机验证）。

## 2026-12-06 Cryptex 标准挂载重定位 + `crash_info`/`PUDISP` 诊断离线候选 `2bcd4c2d`（等待当轮“启动”授权）

- **离线改动（仅限 `--var-overlay` / 显示探针路径；不动冻结 ADT、早启动 5 对象、668 extents、`pudding_ufs.o` 冻结基线与 `apfs_vnops.o` 冻结基线）：**
  1. **核心修复——将 `Cryptex1,SystemOS` 从 `/private/preboot` 重定位至 `/private/preboot/Cryptexes/OS`（`UniXNU-pudding/scripts/pudding_var_overlay_mount.c`）**：
     - 在 `pudding_var_overlay_boot_prepare()` 中 `pudding_tempdirs_boot_prepare()` 之后、PID 1 `launchd` `exec` 之前（`tmpfs` kext 已加载，且 `bsd_init` 中的 `pudding_owner_publish_mounted_boot_manifest("/private/preboot")` 已完成）调用 `var_overlay_relocate_cryptex()`：
       1. 清空 `pudding_cryptex_alias_vp` 与 `pudding_cache_dir_vp`，清理 `/System/Cryptexes` 与 `/System/Library/Caches` namecache 并 `vnode_put()` 释放原有 iocount；
       2. 通过 `vfs_unmountbyfsid()` 卸载旧 `/private/preboot` APFS 挂载（`apfs_unmount()` 释放 `/dev/puddingufs1`）；
       3. 在 `/private/preboot` 上挂载 4 MiB / 128 nodes `tmpfs`（`0755`, `root:wheel`），创建 `/private/preboot/Cryptexes` 与 `/private/preboot/Cryptexes/OS`（均为 `0755`, `root:wheel`）；
       4. 将 `/dev/puddingufs1` 只读 APFS 挂载至 `/private/preboot/Cryptexes/OS`；
       5. 保持 `pudding_cryptex_alias_vp = NULLVP`，让 OS 根卷真实的 `/System/Cryptexes/OS -> ../../private/preboot/Cryptexes/OS` 符号链接原生生效（同时彻底避免 `lookup_consider_update_cache` 覆写跨挂载根 vnode 的 `v_parent`）；
       6. 将 `pudding_cache_dir_vp` 重新指向 `/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld`（兼容 PID 1 `launchd` 因 `rd=puddingufs0` 走的 ramdisk 缓存路径）；
       7. 内核态自检 `/System/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib` 的 `vn_getpath()` 必须精确等于 `/private/preboot/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib`，并校验 `dyld_shared_cache_arm64` 双路径可达，输出 `[PUCRX]` 诊断。
     - 预期使受限守护进程的 `dyld` `_ignite()` 与 `dlopen("/usr/lib/libobjc-trampolines.dylib")` 通过 `Sandbox.kext` `/private/preboot/Cryptexes` 放行并消除 121 次 `OS_REASON_OBJC` 崩溃循环（实际效果待上机实测验证）。
  2. **`SIGTRAP`/`SIGABRT`/`SIGBUS`/`SIGSEGV` 崩溃现场诊断（`device-dump/build_pudding_display_objects.py` `kern_exit.c`）**：
     - 新增独立 `noinline` 辅助函数 `pudding_dump_crash_info()`（每进程名上限 2 次、全局上限 32 次），在 `p == current_proc()` 且 `ns == 2`、`code ∈ {5, 6, 10, 11}` 时：通过 `get_user_regs(self)` 读取用户态 `PC`/`LR`/`ESR`/`FAR`，经 `copyin()` 安全解析 `dyld_all_image_infos` 定位 `PC`/`LR` 所属镜像名与偏移及 `sharedCacheSlide`（输出 `[PUCRASH-PC]`），输出 `aii.errorMessage`（`[PUCRASH-DYLD]`），并扫描各已加载镜像的 `__DATA* / __crash_info` 节提取 `crashreporter_annotations_t` 文本（`[PUCRASH-CI]`）。符号门禁仅新增 `_get_user_regs`（其余 `_copyin`/`_task_get_all_image_info_addr`/`_current_proc`/`_snprintf` 均为基线既有导入）。
  3. **`PUDISP` 客户端活动与 swap 校验诊断（`UniXNU-pudding/scripts/pudding_legacy_display_probe.cpp`）**：
     - 在 `native_legacy_client_observed()` 记录 `PUDISP client rc`，在 `native_legacy_swap_validation_observed()` 记录前 4 次接受 / 前 8 次拒绝（`PUDISP swap ok` / `PUDISP swap rej`），并在 `wrappedExternal()` / `wrappedRegister()` 中以原子锁保护、全局上限 12 次输出 `[PUDISP-CALL]`、`[PUDISP-CLIENTS]`（调用既有 `native_legacy_clients_dump()`）与 `[PUDISP-STATE]`（调用既有 `native_legacy_state_words()`），全部仅写环形缓冲（`pudding_fbcon_mark` / `pudding_ufs_hex`），不在用户态客户端上下文调用 `pudding_log_pump()`。
  4. 同步更新 `build_pudding_watchdog_compat_candidate.py`（`audit_var_overlay` 审计 `_var_overlay_relocate_cryptex` 调用顺序与 `[PUCRX]` 标记）及 `run_pudding_watchdog_compat_once.py`（新增 `[PUCRX]`/`[PUCRASH-*]`/`[PUDISP-*]` 统计项）。
- **离线构建与预检结果：**
  - 命令：`wsl.exe -d Ubuntu-24.04 -- python3 <workspace>/device-dump/build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay`（增量重链，未跑 `unixnu build kernel`，未重编 UEFI/BootShim/FD/DTB）。
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb/`](../../device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb/)
  - Tag：`2bcd4c2d181c4d8ca159c8566b8f3141`
  - 镜像：`pudding-display-gop-aks-var-overlay-2bcd4c2d.img`，SHA-256 `90657087b581ad675022b0a7c9ac3e4b3041e044eb3c00faf7622a183c5be619`
  - Prelinked kernel SHA-256：`d87644cd83264c284391625902c340c9f4ad98d7e02313709fe18ec294c985cc`（Native link SHA-256：`c665848996872e88f3eeae90abe505301f9a196fe4acdec0bd512359af11c3b9`）
  - 门禁：System DMG 10,994 项递归门禁通过；早启动 5 对象全部 `reused_without_recompile=true`；extent 表 `668` 条；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；`apfs_vnops.o` 与 `pudding_ufs.o` 冻结基线未动；全部 13 个新诊断标记及 `_var_overlay_relocate_cryptex` / `_pudding_dump_crash_info` 反汇编调用链核验通过。
  - Runner 预检：`wsl.exe -d Ubuntu-24.04 -- python3 <workspace>/device-dump/run_pudding_watchdog_compat_once.py <workspace>/device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb --display --var-overlay --dry-run` 返回 **`DRY-RUN PASS`**，未查询设备、未运行 adb/fastboot。
- **边界与上机验收点：** 纯离线候选，`runtime_qualified=false`，`device_started=false`，等待用户在当轮明确说“启动”后经 runner 执行单次 RAM-only `fastboot boot`（不刷写、不切槽、不改 GPT）。上机后重点观察：① `[PUCRX] trampolines=/private/preboot/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib` 与 `[PUCRX] relocate ok` / `PUCRX rc=0`；② 17 个守护进程的 121 次 `OS_REASON_OBJC` 崩溃是否清零或显著减少；③ 若 `SpringBoard` / `fitcored` / `dmd` / `assistantd` 仍有 `SIGTRAP`/`SIGABRT`，直接从 `[PUCRASH-PC]` 与 `[PUCRASH-CI]` 读取崩溃镜像偏移与 `__crash_info`；④ 从 `PUDISP client rc`、`[PUDISP-CLIENTS]`、`[PUDISP-STATE]`、`PUDISP swap ok/rej` 看清 `backboardd` 首帧进展。

## 2026-12-06 `2bcd4c2d` 单次 RAM-only 实机验收（`OS_REASON_OBJC` 121→0 清零、`SpringBoard` `SIGTRAP` 根因 `infxinf@0x` 实锤）

- **授权与执行：** 用户在当轮明确说“启动”。经 runner 对 [`pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb`](../../device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb/)（镜像 SHA-256 `90657087b581ad675022b0a7c9ac3e4b3041e044eb3c00faf7622a183c5be619`）提交唯一一次 `fastboot boot`（`Sending` / `Booting` 均 `OKAY`，`0.462s`），无刷写、无切槽、无 GPT 修改。
- **返回与完整无回绕日志：** 用户见后期日志持续刷屏后手动重启，设备于 **767.5 秒**后安全回到 Android `_a`（boot ID `ba80196b-...` → `5ff734da-...`），FIEMAP 668 行通过。持久日志产生 **`seq=7017`、`total=381,944` bytes（381 KB，14,818 行，0 次回绕）**，`after.bin` SHA-256 `c212dac655e91c3d4eac4aea8e93143f7adf8978fa3a58edf00871d50f1ab6c1`，日志保存于 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-2bcd4c2d-v6augejb/boot-transcript.txt)。
- **历史性实机突破：**
  1. **`[PUCRX]` Cryptex 标准挂载重定位一次性全通**：`PUCRX umount rc=0` → `tmpfs rc=0` → `mkdir rc=0` → `apfs rc=0` → `cache lk rc=0` → `tramp rc=0` → `[PUCRX] trampolines=/private/preboot/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib` → `dsc rc=0` → `alias dsc rc=0` → **`[PUCRX] relocate ok` / `PUCRX rc=0`**；用户态 `apfs: OS alias hit` 从 131 次降至 0 次（仅剩重定位前早期 1 次探针）。
  2. **17 个守护进程 121 次 `OS_REASON_OBJC`（`ns=8 code=0x1`）彻底清零（121 → 0），且 `fitcored` 9 次 `SIGTRAP` 也同步清零（9 → 0）**：全日志 `[PUEXIT-DESC]=0`，353 次退出中 315 次 `ns=0`、无任何 `ns=8`。
  3. **`SpringBoard` 12 次 `SIGTRAP`（`rv=0x5 ns=2 code=0x5`）精准根因实锤**：
     - `[PUCRASH-CI] SpringBoard[26/186] img=BaseBoard m1=FBSDisplayMode cannot be configured as requested : <FBSDisplayMode: ...; infxinf@0x (12...>`
     - `[PUCRASH-PC] SpringBoard[26/186] sig=5 pc=0x1a75a8744 off=0xf744 img=FrontBoardServices ... esr=0xf2000000`
     - **离线核对确认**：冻结 `payload.img` 的 ADT 中不存在 `/chosen/display-scale` 与 `/chosen/display-rotation`（`idx=-1`），而 `build_pudding_display_objects.py` 的 `DISPLAY_ARGS` 遗漏了 `offline-legacy-unit-scale=2`（`UniXNU-sheng/board.toml` 对 21H461 已启用，且 `pudding_legacy_display_probe.cpp:453-478` 与 `NativeLegacyDisplay.cpp:508` 已内置完整发布逻辑，无须改动冻结 ADT）。因 `scale=0`，`1220×2656` 被除以 `0` 得到 `infxinf@0x`，触发 `FrontBoardServices` 断言陷阱；启用 `offline-legacy-unit-scale=2` 后逻辑分辨率为整数 `610×1328@2x`。
  4. **`[PUDISP-CLIENTS]` / `[PUDISP-STATE]` 完整捕获 `backboardd[57]` 轨迹**：4 次用户态客户端打开全部 `PUDISP client rc=0`（`IOMFB_FDR_Loader[85]`、`MobileGestaltHelper[94]`、`backboardd[57]`、`PerfPowerServices[73]`）；`[PUDISP-STATE] d+5808: 4c4 a60 0 0 0 0 0 1 1 ...` 确认帧缓冲尺寸 `1220×2656`。`backboardd[57]` 发起 15 次 externalMethod（`sel 8/88` 成功，`sel 15/57/22/29/33/79/74/12/27/84/50` 返回 `0xe00002bc`/`0xe00002c7`），尚未提交 swap（`PUDISP swap ok/rej=0`），紧随 `L10968` 后 `L10975` 即为 `SpringBoard[26]` 崩溃。
- **剩余次要问题：**
  1. 尾部刷屏来源（末 3,000 行）：`mm: mac allow`（2,364 行，约 79%）与 `[O] /etc/group[Or]=0`（392 行，约 13%），来自 `stage-r36` 历史调试打印。
  2. 剩余 3 个非显示 `SIGABRT` 守护进程：`dmd`（9×）、`ScreenTimeAgent`（8×，两者均报 `CoreFoundation` `NSInternalInconsistencyException: 'Fail...'`）、`assistantd`（8×，`abort() called`），均不阻塞 `SpringBoard` / 首帧，可在 `SpringBoard` 跑通后再看。
- **下一步建议（等待用户确认后再离线构建）：**
  1. 在 `DISPLAY_ARGS` 中加入 **`offline-legacy-unit-scale=2`**（并在 `pudding_legacy_display_probe.cpp` 记录 `PUDISP unit-scale` 发布状态与 `dmd`/`ScreenTimeAgent` 异常串截断长度放宽至 160 字节），直接解锁 `SpringBoard` `FBSDisplayMode` 并观测 `backboardd` 首帧；
  2. 可选同步静默 `mm: mac allow` / `[O] /etc/group` 刷屏，让串口/屏幕/持久日志更清爽。

## 2026-12-06 `041cf274` 单次 RAM-only 实机验收（**里程碑：首次实机点亮苹果 Logo 首帧，`SpringBoard`/`PosterBoard` 常驻存活**）

- **离线构建与预检：**
  - 改动：① [build_pudding_display_objects.py](../../device-dump/build_pudding_display_objects.py) 在 `DISPLAY_ARGS` 加入 `offline-legacy-unit-scale=2` 并将 `[PUCRASH-CI]` 文本缓冲放宽至 160 字节；② [pudding_legacy_display_probe.cpp](../../UniXNU-pudding/scripts/pudding_legacy_display_probe.cpp) 增加 `PUDISP unit-scale` 观测；③ [build_pudding_watchdog_compat_candidate.py](../../device-dump/build_pudding_watchdog_compat_candidate.py) 在 `--var-overlay` 内存补丁中将 `mac_file.c` 的 `mm: mac allow` 改为单次打印、静默 `vfs_syscalls.c` 成功的 `[O] /etc/group`（不动 `stage-r36` 源目录、冻结 ADT、早启动 5 对象、668 extents）。
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-041cf274-ckth6gwp/`](../../device-dump/pudding-display-gop-aks-var-overlay-041cf274-ckth6gwp/)
  - Tag：`041cf27466264efc8ddf33106fb0af62`
  - 镜像：`pudding-display-gop-aks-var-overlay-041cf274.img`，SHA-256 `c43486e750d23a9c2e88a2ff1124d0b0a962291373cb402f8eab3fcf31764fb5`
  - Prelinked kernel SHA-256：`31a6af3dedb18a4567b350f46b60087d5b3dbf56723b7e5279e63b4a6668d42c`（Native link SHA-256：`9df8d765132f69f19b8dce01e727663ebc60eecff761ddd675ef7ec24df7c9a6`）
  - 门禁：增量构建、prelink、System DMG 10,994 项递归门禁与 runner `--dry-run` 均返回 **`DRY-RUN PASS`**。
- **授权与实机执行：** 用户在当轮明确回复“好，这次你好了直接启动”。经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.466s`），无刷写、无切槽、无 GPT 修改。用户现场目视**屏幕首次出现苹果 Logo**，因停留在苹果 Logo 界面而手动重启，设备于 **990.6 秒**后安全回到 Android `_a`（boot ID `5ff734da-...` → `740dfeb4-...`），FIEMAP 668 行通过。
- **持久日志：** `seq=3635`、`total=279,260` bytes（**279 KB / 8,039 行，0 次回绕**），`after.bin` SHA-256 `6f5c5a5231259b5db204c595cfc1d6b2bbef810fda8bf746102e751ee4c35e0e`，日志见 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-041cf274-ckth6gwp/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-041cf274-ckth6gwp/boot-transcript.txt)。
- **历史性实机里程碑：**
  1. **`PUDISP unit-scale=0x0000000200000000`**（`scale=2`, `status=0`）：成功在 `/chosen` 发布 `display-scale=2`（`610×1328@2x`）与 `display-rotation=0`，未触碰冻结 ADT。
  2. **`SpringBoard[27]` 零崩溃常驻存活（12× `SIGTRAP` → 0 次）**，`backboardd[57]` 零崩溃常驻存活。
  3. **首次完成用户态首帧渲染与屏幕呈现**：
     - `L6930 PUDISP swap ok=0x1` → `L6931 [PUDISP] scanout released to system frames` → `L6933 PUDISP frame copied byte=0x0000000000c5c600`（`12,961,280` 字节 = `1220×2656×4` 完整 32-bpp 帧缓冲）；随后 `swap ok=2,3,4`（`rej=0`，`[5820]=3 [5824]=3` 正常 retire，且用户实机看到苹果 Logo）。注：runner 统计项 `PUDISP frame copied bytes` 为 0 仅因 `pudding_ufs_hex()` 将 25 字符 tag 截断为 24 字符 `"PUDISP frame copied byte"`，实际拷贝已成功触发 3 次上限日志与 4 次上限 swap 确认。
  4. **锁屏/桌面组件进一步启动**：`com.apple.datamigrator[99]` 以 `0` 正常退出（`L7172`），随后 `installd[258]`、`MobileInstallationHelperService`、`localizationswitcherd`、**`PosterBoard[269]`**（锁屏壁纸渲染进程）、`pkd`、`linkd`、`extensionkitservice`、`ShortcutsTopHitsExtension`、`medialibraryd` 全部启动并存活。
- **当前剩余阻塞（停在苹果 Logo 未切出锁屏/桌面）：**
  1. **卡苹果 Logo 原因待进一步离线 + 轻量观测定位**：`backboardd[57]` 在 `L7010` 达成 `swap ok=4` 后（`L7310` 才拉起 `PosterBoard`），总调用未达 128 次且未见 `Setup`/`PurpleBuddy` 启动。主要嫌疑方向：① `SpringBoard` / `PosterBoard` 卡在某项 IPC/系统服务等待（如 `dirhelper` `EIO`、应用安装/Setup、或无 `sheng-vsync` 刷新心跳导致 CoreAnimation 动画/渲染停顿）；② `SpringBoard` / `PosterBoard` 渲染或启动完成条件未满足。
  2. **剩余 4 个崩溃守护进程共 55 次崩溃全部指向同一 `EIO (5)` 根因**：放宽 `[PUCRASH-CI]` 后清晰读出——`dmd`（14×，`Failed to initialize darwin user temp directory: Input/output error`）、`ScreenTimeAgent`（14×，`Failed to create temporary directory: Input/output error (5)`）、`fitcored`（14×，`Failed to initialize temporary directory suffix for com.apple.fitcored (5): Input/output error`）、`privacyaccountingd`（13×，`Failed to initialize temp directory`）；全日志中 `dirhelper` 0 次启动。
- **下一步方向（纯离线排查，不触碰设备）：**
  1. 离线排查为何 `confstr(_CS_DARWIN_USER_TEMP_DIR)` / `_set_user_dir_suffix()` 返回 `EIO (5)` 且 `dirhelper` 从未启动（同时排查 `SpringBoard`/`PosterBoard` 是否也受此影响）；
  2. 离线排查 `SpringBoard` 解除苹果 Logo 过渡画面的精确阻塞点（核对 `sheng-vsync=60`、CPU 合成首帧后是否需要周期打印 `PUDISP` swap/copy 总数与 `SpringBoard`/`PosterBoard` 线程阻塞栈）。

## 2026-12-06 `e572dbba` 单次 RAM-only 实机验收（**历史性里程碑：正式进入 iPadOS 17.7.11「Hello」界面，全系统零崩溃，94 帧持续刷新**）

- **离线根因结论（基于 `041cf274` 实机日志 + 21H461 `/sbin/launchd` 与 `UniXNU-sheng/package/BootWatchdogPolicy.c` 审计）：**
  1. **55 次 `EIO (5)` 临时目录崩溃与 `mobile (uid=501)` 写权限缺陷**：21H461 `/sbin/launchd` 的 `fixup-mobile-tmp` 仅在 `/private/var/mobile/tmp` 不存在时创建并设置 `501:501` + `01777`；因 `pudding_tempdirs_boot_prepare()` 提前挂载了默认 `root:wheel 0755` 的 `tmpfs`，`launchd` 跳过修正，导致所有 `mobile (uid=501)` 进程（含 `SpringBoard`/`backboardd`/`PosterBoard`/`budd`/`dmd`/`ScreenTimeAgent`/`fitcored`/`privacyaccountingd`）无法写入 `/private/var/mobile/tmp`。
  2. **单核首启 XPC 死锁与 CPU 争抢风险**：Pudding 当前以单核启动（未启 `sheng-smp=1`），21H461 首次冷启干净 `/private/var` 时，`identityservicesd` + `locationd` + `CommCenter` 等存在同步 XPC 循环等待，且 `PerfPowerServices`/`coreduetd`/`fairplayd.A2`/`bluetoothd`/`cameracaptured` 等后台守护进程会严重争抢单核时间片。
  3. **首帧后观测盲区**：`041cf274` 仅记录前 4 次 `PUDISP swap ok` 与前 3 次拷贝日志，无法区分首帧后 30s–360s 间 `backboardd`/`SpringBoard` 是在继续提交 swap 还是已彻底静止。
- **本次离线改动（纯增量，未动早启动 5 对象、冻结 ADT、668 extents、`APFS_VNOPS`、`UFS_FROZEN`）：**
  1. [`pudding_tempdirs_mount.c`](../scripts/pudding_tempdirs_mount.c)：挂载 `/private/var/mobile/tmp` 后立即通过 `vnode_setattr()` 设置 `uid=501`、`gid=501`、`mode=01777`，并打印 `PUTMP mobile attr rc`。
  2. [`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)：新增 `pudding_lite=1` boot-arg 与 `var_overlay_write_lite_policy()`，在 `var_overlay_relocate_cryptex()` 后向 `/private/var/db/com.apple.xpc.launchd/disabled.plist`（及空标记文件 `disabled.migrated`，`root:wheel 0644`）写入 32 项精简禁用列表（对齐 `UniXNU-sheng/package/BootWatchdogPolicy.c` `lite_jobs` + `cameracaptured` + `callservicesd`，保留 `com.apple.watchdogd` 启用以维持 `PuddingWatchdog` 兼容），记录 `[PULITE] disabled.plist written` 与 `PULITE rc`。
  3. [`pudding_legacy_display_probe.cpp`](../scripts/pudding_legacy_display_probe.cpp) + [`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py)：首帧释放 scanout（`native_legacy_prepare_calls == 1`）时通过 `clock_interval_to_deadline` + `thread_call_func_delayed` 启动 30 秒周期 `[PUDISP-HB]` 轻量心跳（最多 12 次，纯 RAM 环日志、不调 `pudding_log_pump()`），并在第 1/3/6 拍（30s/90s/180s）输出 `[PUDISP-CLIENTS]` / `[PUDISP-STATE]`；同步在 runner 增加新标记计数与 `pudding_lite=1` boot-arg 校验。
- **离线构建与门禁产物：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-e572dbba-ifx83wpx/`](../../device-dump/pudding-display-gop-aks-var-overlay-e572dbba-ifx83wpx/)
  - Tag：`e572dbba51ab4fb2afabfa2e68be44f2`
  - 镜像：`pudding-display-gop-aks-var-overlay-e572dbba.img`（`12,226,560` bytes），SHA-256 `fb31012cea478cfb35ea39a521031c6d7073a7de6af04cfa1a0a647ecbc601f5`
  - Prelinked kernel SHA-256：`e55209c61f37bd4061a6ed1306c0afedf30fa0b1168abd35498ef5ee67fba1e9`（Native link SHA-256：`1d1d2aec1cb9c9ee353c61d836f4fbf2a8981affc283077085635feffdef33ef`）
  - 不变量核验：5 个早启动对象全部 `reused_without_recompile=true`；`extent_count=668`；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；System DMG 10,994 项门禁通过；runner `--dry-run` 返回 **`DRY-RUN PASS`**。
- **授权与实机验收结果：**
  - 用户在当轮明确回复“启动”。经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.463s`），无刷写、无切槽、无 GPT 修改。设备于 **954.1 秒**后安全返回 Android `_a`（boot ID `740dfeb4-...` → `1f95b20b-...`），FIEMAP 668 行校验通过。
  - 持久日志：`seq=3095`、`total=251,203` bytes（**251 KB / 7,416 行，0 次回绕**），`after.bin` SHA-256 `b657cf350defaff94babfb609d8a68f15120e77d7d9d62c20b701da9bc06b938`，日志见 [`after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-e572dbba-ifx83wpx/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-e572dbba-ifx83wpx/boot-transcript.txt)。
  - **历史性实机突破：**
    1. **三项修复全部零错误生效**：`L558 PUTMP mobile attr rc=0x0`、`L598 PUCRX rc=0x0`、`L599 [PULITE] disabled.plist written`、`L600 PULITE rc=0x0`、`L602 PUVAR rc=0x0`。
    2. **全系统零崩溃（69 次崩溃 → 0 次）**：`[PUCRASH-PC]=0`、`[PUCRASH-CI]=0`、`[PUCRASH-DYLD]=0`、`[PUEXIT-DESC]=0`。`SpringBoard[26]`、`backboardd[56]`、`dmd[99]`、`assistantd[30]`、`ScreenTimeAgent[112]`、`budd[147]`、`fitcored[169]`、`privacyaccountingd[160]`、`installd[184]`、`PosterBoard[190]`、**`Setup[215]`** 全部正常存活（`225` 次正常 `exit 0`，仅 7 次 `PosterExtension` 正常的 RunningBoard `ns=7 code=0x3` 生命周期回收）。
    3. **正式进入 iPadOS 17.7.11「Hello」界面并持续刷新 94 帧**：用户实机目视确认进入「Hello」界面；`[PUDISP-HB]` 清晰记录渲染演进：`n=1 swaps=5/5` → `L7146 Setup[215]` 启动 → `n=2 swaps=6/6` → `n=3 swaps=18/18` → `L7246/L7294 PosterBoard[190]` 打开显示（`clients=5`）→ `n=4 swaps=35/35` → **`n=5 swaps=94 ok=94 rej=0 copies=93 ret=93 gen=93/93 clients=5 c2=396/109`**。
- **下一步（外设驱动移植阶段，保持纯离线开发直至用户再次明确“启动”）：**
  - 按交互优先级从本地既有 SM8850（`data-a-live` / `pudding-ios`）+ 21H461（`UniXNU` / `UniXNU-sheng` / `UniXNU-zorn`）仓库逐批移植外设驱动：第 1 批 **21H461 `NativeHidInput` + Synaptics TCM SPI 触屏 (`0x1a80000`, GPIO 158) + 物理按键 (SPMI v8 PON + TLMM `0x0f100000` GPIO 101)**；第 2 批 **8 核 Oryon SMP (修复 Aff2 掩码) + EPSS CPU 调频**；第 3 批 **DCS 屏幕背光 + 电量/温控 + USB**；第 4 批 **Adreno 840 GPU / Metal + 音频 + Wi-Fi**。

## 2026-12-06 `f53226e7` Batch 1 外设交互驱动离线候选（21H461 HID + Synaptics S3910P 触屏 + 物理按键，仅离线未上机）

- **离线移植内容（基于 `UniXNU-zorn`/`UniXNU-sheng` 21H461 `IOHIDDevice` ABI + `data-a-live` SM8850 实测驱动，与 Pudding DTB 逐项核对一致）：**
  1. [`pudding_hid_input.cpp`](../scripts/pudding_hid_input.cpp)：基于冻结内核实测通过字节校验的 21H461 `IOHIDDevice`（207 槽、52 项原生绑定，采用 `compile_late` 延迟注册、零自动 `__mod_init_func`）发布双 HID 设备：
     - `PuddingTouchHid`：10 点触控数字仪（Report ID 3，`0..32767` 全屏映射 `1220×2656`），注册内核态 `IOHIDEventDriver` personality（`IOProbeScore=100000`），自动向 `IOHIDInterface`/`IOHIDEventDriver` 写回 `Built-In`/`DisplayIntegrated`/`PrimaryUsagePage=0x0d`/`PrimaryUsage=4`，并安装 `FromEdgeTip=0x800` 边缘手势钩子（适配「Hello」底部上滑与主屏幕手势条）；
     - `PuddingButtonsHid`：Consumer Control 物理按键（Report ID 2：Menu/Home `0x40`、Power `0x30`、Vol+ `0xE9`、Vol- `0xEA`）；
     - 提供 `pudding_dma_alloc_36bit()`（基于 `IOBufferMemoryDescriptor::inTaskWithPhysicalMask`，严格限制在 SM8850 `apps_smmu` 36 位物理地址范围内）。
  2. [`pudding_keys.c`](../scripts/pudding_keys.c)：移植自 `data-a-live` `fuxi_keys.c`（PANDORA SM8850 路径），只读轮询 PMK8850 SPMI v8 仲裁器（`0x0c400000`/`0x0c403000`/`0x0c42a000`/`0x0c4c0000`，PON PPID `0x013` → Power/Vol-）与真实基址 TLMM GPIO 101（`0x0f165000` → Vol+），20ms 去抖并记录 `[PUKEY]`。
  3. [`pudding_touch.c`](../scripts/pudding_touch.c)：移植自 `data-a-live` `pandora_touch.c`（完整合入 `0130`–`0135`：QUP4 SE0 `@0x01a80000` GPI DMA 通道 1、`apps_smmu` 复制 UFS `0x60` S2CR 至 QUP4 SID `0x536`/`0x523`、RPMh `L4I_E0` 1.8V 投票、TLMM `0x0f100000` IRQ 158 / Reset 66 / AVDD 117、Synaptics S3910P TouchComm v1/v2 + THP 兜底），去除 iPhone X 裁剪改为全屏 `1220×2656` 上报并记录 `[PUTOUCH]`。
  4. [`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) + [`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py)：加入构建期 21H461 `IOHIDDevice`/`IOHIDEventDriver`/`IOHIDEvent` 字节级门禁、双类 207 槽虚表审计、`pudding_input=1 pudding_touch=15 pudding_keys=3` 启动参数及 `[PUHID]`/`[PUKEY]`/`[PUTOUCH]` 日志统计。
- **离线构建与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-f53226e7-e2x4z_uk/`](../../device-dump/pudding-display-gop-aks-var-overlay-f53226e7-e2x4z_uk/)
  - Tag：`f53226e78e6a4ecf8a9b0e09026fadec`
  - 镜像：`pudding-display-gop-aks-var-overlay-f53226e7.img`（`12,255,232` bytes），SHA-256 `b0440cb3d9bd9f92ef035674436e3ab7cb9342c3044d8c0248fa5b202719cbe8`
  - Prelinked kernel SHA-256：`3d8f650ac86a61a436992bcba1156731416c0443efc78b4ae253fceafa50573e`（Native link SHA-256：`72aa94637e324a3e78b05142899a8c051014bc8fbd3c561c4e98e6e906d32c3b`）
  - 不变量核验：5 个早启动对象全部 `reused_without_recompile=true`；`extent_count=668`；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；System DMG 10,994 项门禁通过；反汇编确认 `_native_legacy_display_late_probe` 调用 `_pudding_input_probe`，所有新增符号与 `[PUHID]`/`[PUKEY]`/`[PUTOUCH]` 标记均存在于预链接内核。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **下一步：** 等待用户明确说“启动”以对 `f53226e7` 执行单次 RAM-only 实机验收（验证触屏点击/边缘上滑越过「Hello」及电源/音量键），或按指示先继续离线合入 Batch 2（8 核 Oryon SMP + EPSS CPU 调频）。（已按用户指示先离线合入 Batch 2，见下方 `296fc0e9` 合并候选。）

## 2026-12-06 `296fc0e9` Batch 1+2 合并外设离线候选（HID 触屏/按键 + 8 核 Oryon SMP + SCMI PDP CPU 调频与 TSENS 温控，仅离线未上机）

- **离线审计与移植内容（在 `f53226e7` Batch 1 基础上继续纯增量合入 Batch 2，零修改冻结 ADT、零改动 `xnu-work` 与 `libArmCpu.a` 原文件）：**
  1. **冻结 ADT 核验（无需改动 ADT）**：`::/EFI/UniXNU/Payloads/kernel.macho.adt`（14,244 B）已完整包含 SM8850 8 核 Oryon 拓扑（`cpu0..5` `reg=0x0..0x500`、`cpu6..7` `reg=0x10000/0x10100` 且 `Aff2=1`）、`/psci`（`arm,psci-1.0/1.1` `method=smc`）及 `/arm-io/intc` GICv3（GICD `0x17000000/0x10000`、GICR `0x17080000/0x200000`、`stride=0x40000` 覆盖全部 8 核）。
  2. **SM8850 8 核 SMP 修复（在候选目录隔离编译 `start.o`、`machine_routines.o`、`libArmCpu.a`）**：
     - `osfmk/arm64/start.s`：`_reset_vector` 掩码由 `and x0, x15, #0xFFFF` 改为 `and x0, x15, #0xFFFFFF`（同为 4 字节指令 `92405de0`，保留 `entry_bootstrap()` 零漂移，解决 `cpu6`/`cpu7` `Aff2=1` 与 `cpu0`/`cpu1` 冲突）。
     - `osfmk/arm64/machine_routines.c`：`ml_get_cpu_number()` 增加 `MPIDR_AFF2_MASK`（反汇编确认 `and w8, w8, #0xffffff`）。
     - `UniXNU/drivers/ArmCpu/ArmCpu.cpp` → 隔离 `libArmCpu.a`：`ArmCpu::initCPU()` 比较掩码由 `0xffff` 改为 `0xffffff`（反汇编确认 `tst x9, #0xffffff`）；`ArmCpu::startCPU()` 在 `PSCI CPU_ON` (`smc #0`) 前增加对 `cpu_ttep`、`sysreg_restore`、`CpuDataEntries`、`bootstrap_pagetables` 及从核 `cpu_data_vaddr` 的 `dc civac` PoC 缓存清理（堵死 SM8850 从核 MMU-off 读不到脏缓存页表/TTBR1 的竞态）。
     - 启动参数加入 `sheng-smp=1 armcpu-self-ipi=1`（SM8850 原生支持 GICv3 `ICC_SGI1R_EL1` SGI 0，通过自发 IPI 清除 `SIGPdisabled`）。
  3. **SM8850 SCMI PDP0/PDP1 CPU 调频 + TSENS 温控 + 输入升频（经 `dt-out/pudding-0.dts` 逐址核验：SM8850 采用 SCMI-over-PDP 而非 SM8550 EPSS）**：
     - [`pudding_cpu_idle.c`](../scripts/pudding_cpu_idle.c)（`osfmk` 层编译）：提供 `pudding_cpu_started()`、`pudding_cpu_idle_mach()`（经 `recount_processor_usage` 读实时空闲计数）与 `pudding_cpu_recommend()`（经 `sched_perfcontrol_update_recommended_cores`，永不下线 CPU 0）。
     - [`pudding_cpu.c`](../scripts/pudding_cpu.c)（BSD 层编译，移植自 `data-a-live` `pandora_cpu.c` `0200`–`0205`/`0213`/`0312`）：映射 `PDP0 @ 0x19980000`、`PDP1 @ 0x1a980000`、`pdp-sram @ 0x81f08000`（TX `+0x100`）与三组 TSENS（`0xc22a000` 小核、`0xc22c000` 大核、`0xc22e000` GPU/DDR），运行 16ms schedutil 调频（支持 SCMI fast-channel 自动探测、384 MHz–3.63 GHz / 768 MHz–4.40 GHz）、105°C/114°C/118°C 三级温控保护，以及触控/按键触发的 600ms 输入升频（接入 [`pudding_hid_input.cpp`](../scripts/pudding_hid_input.cpp)、[`pudding_keys.c`](../scripts/pudding_keys.c)、[`pudding_touch.c`](../scripts/pudding_touch.c)），并向持久日志输出限流 `[PUSMP]` / `[PUCPU]` 状态摘要。
  4. [`replay_pudding_native_link.py`](../../device-dump/replay_pudding_native_link.py) + [`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) + [`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py)：支持隔离 `libArmCpu.a` 与 `start.o`/`machine_routines.o` 替换、增加 `sheng-smp=1 armcpu-self-ipi=1 pudding_cpu=2` 参数及 runner 离线哈希与 `[PUSMP]`/`[PUCPU]` 计数检查。
- **离线构建、反汇编与门禁产物（严格离线，未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-296fc0e9-aq_xqxf5/`](../../device-dump/pudding-display-gop-aks-var-overlay-296fc0e9-aq_xqxf5/)
  - Tag：`296fc0e9f5bd45fdbd4bf9bd5af67509`
  - 镜像：`pudding-display-gop-aks-var-overlay-296fc0e9.img`（`12,263,424` bytes），SHA-256 `d2587a495e9c075a111889281b3f44f85d67b0ce4ef4e0ba84e1de9045221ffb`
  - Prelinked kernel SHA-256：`1d12ef2f769f809630375e37827908c3324baf617759ebea7b1175d47b01cc37`（Native link SHA-256：`6211229edddf65fb85342693ea3a76c950ebbdc20e9cb181a7d0eba84b2f986c`）
  - 不变量与反汇编核验：5 个早启动对象全部 `reused_without_recompile=true`；`extent_count=668`；`adt_trustcache_unchanged=true`；`fat_delta=["kernel.macho", "unixnu.toml"]`；21H461 `IOHIDDevice`（207 槽/52 绑定）+ `FromEdgeTip` ABI 校验通过；反汇编确认 `_reset_vector` 含 `and x0, x15, #0xffffff`、`_ml_get_cpu_number` 含 `and w8, w8, #0xffffff`、`ArmCpu::initCPU` 含 `tst x9, #0xffffff`、`ArmCpu::startCPU` 在 `smc #0` 前包含全部 8 段 `dc civac` PoC 缓存清理；全部 Batch 1+2 符号及 `[PUHID]`/`[PUKEY]`/`[PUTOUCH]`/`[PUSMP]`/`[PUCPU]` 标记已链接入预链接内核。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-06，用户回复“启动”，唯一一次 RAM-only `fastboot boot`）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.463s`），无刷写、无切槽、无 GPT 修改。设备于 `1092.5s` 后安全返回 Android `_a`（boot ID `1f95b20b-...` → `735eb9fb-...`），FIEMAP 668 行校验通过。
  - 持久日志：`seq=2466`、`total=246,475` bytes（**246 KB / 7,252 行，0 次回绕，0 崩溃**），`after.bin` SHA-256 `296b8c75c171dc186d1a6bf69555e4d10b79418e7477a69e69d3105480506c1b`，见 [`296fc0e9/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-296fc0e9-aq_xqxf5/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-296fc0e9-aq_xqxf5/boot-transcript.txt)。
  - **全部 4 套 Batch 1+2 外设驱动在 SM8850 实机首次全部初始化成功：**
    1. **8 核 Oryon SMP**：7 个从核全部 `psci=0`、`step=7`、`fail=0`（`steps=0,7,7,7,7,7,7,7`），全部 8 核持续接收 timer 中断并分担负载（`t=9 busy=22,19,28,29,30,26|32,34%`）；
    2. **SCMI PDP0/PDP1 动态调频 + TSENS**：`SCMI ver=0x40000 domains=2`，双域自动切入 Method 2 快速通道（`0x19980118` / `0x1a980118`），实测在 `384–3628 MHz` / `768–4396 MHz` 间完成数百次动态调频（`c154`/`c319`），实时读出 TSENS 结温；
    3. **Synaptics S3910P 触屏**：`L4I_E0 1800mV`、`SMMU 0x536/0x523`、`QUP4 SE0 GPII 1` 全部成功，识别出 `"S3910VA0A0-15.20"`（`1200×2608`）并开始轮询 GPIO 158 与接收 `0xc0` THP 帧；
    4. **物理按键 + 21H461 HID**：PMK8850 SPMI v8（`pon_apid=465`）+ GPIO 101 正常轮询，`PuddingTouchHid` 与 `PuddingButtonsHid` 均绑定至 `IOHIDEventDriver`。
  - **卡苹果 logo 与机身发烫根因（日志 + 反汇编 100% 证实）：**
    1. **上游 `ArmCpu.cpp` 16 处内联汇编分号注释 Bug**：Darwin/Mach-O ARM64 汇编器将 `;` 视为注释起始，导致 `"dsb ishst; msr icc_sgi1r_el1, %0; isb"` 中的 `msr icc_sgi1r_el1` 与 `isb` 被 clang 静默丢弃（反汇编 `296fc0e9` `ArmCpu::signalCPU` 证实仅有 `dsb ishst` 无 `msr`），全程 **`sgi=0,0,0,0,0,0,0,0`**。首帧（`PUDISP swap ok=1`）后 `cpu2..5` 4 个核因无核间中断死锁在 `100% × 3.40 GHz` 持续十余分钟，卡住 `backboardd` 在苹果 logo 并将结温拉至 **`104.2°C`**；
    2. 原版温控阈值（`105/114/118°C`）仅为芯片极限保护，`104.2°C` 未触发降频导致机身极烫；
    3. 次要日志发现：`[PUHID] edges=0(k=1,e=3)`（`PuddingEdge::install` 误比对已重定位的 `IOService` 基类虚表槽 `0..167`）与 `[PUSMP] online=2`（`pudding_cpu_started` 未包含 `PROCESSOR_IDLE`/`PROCESSOR_DISPATCHING`）。

## 2026-12-06 `eec46e74` Batch 1+2 修复离线候选（修复 ArmCpu IPI 汇编 + SGI 1 + 85°C 手持温控 + HID 边缘钩子，仅离线未上机）

- **离线修复内容（针对 `296fc0e9` 实机日志的全部 4 处精确修复）：**
  1. [`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)（隔离编译 `libArmCpu.a`）：将 `ArmCpu.cpp` 全部 16 处内联汇编 `;` 替换为 `\n\t`（对齐 `UniXNU-zorn/native/smp/ArmCpu-assembly-newlines.patch` 并加构建期零分号断言）；`signalCPU` 改用 SM8850 `pandora` 实证可用的 **SGI 1 (`1ULL << 24`)**，`interrupt()` 同时受理 `INTID 0` 与 `INTID 1`。
  2. [`pudding_cpu.c`](../scripts/pudding_cpu.c)：将 TSENS 温控阈值由 `105/114/118°C` 下调为适合手持的 **`85°C` 阶梯降频（`80°C` 恢复）/ `95°C` 热拔核（`89°C` 恢复）/ `100°C` 压最低频**，并在 `[PUSMP]` 增加 `ipi=sent/recv` 计数。
  3. [`pudding_cpu_idle.c`](../scripts/pudding_cpu_idle.c)：`pudding_cpu_started()` 改为 `p->state >= PROCESSOR_IDLE && p->state <= PROCESSOR_RUNNING`。
  4. [`pudding_hid_input.cpp`](../scripts/pudding_hid_input.cpp)：`PuddingEdge::install()` 改为校验 `IOHIDEventDriver` kext 本地虚表槽 `168..219` 及 `orig[198]`，消除因重编 `IOService` 重定位导致的 `e=3` 误拒。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-eec46e74-bjlk8v2t/`](../../device-dump/pudding-display-gop-aks-var-overlay-eec46e74-bjlk8v2t/)
  - Tag：`eec46e7467a74012adf4b59f0e8267dd`
  - 镜像：`pudding-display-gop-aks-var-overlay-eec46e74.img`（`12,263,424` bytes），SHA-256 `72fe0e6d6e8ea4db3777227d2b964252d6ae7d42f367288a3b1f73756acafe9a`
  - Prelinked kernel SHA-256：`d01d1f4b6e063eed8cc59337e0ccc344115fbd20f5cbe2181ea4852fd8715ebe`（Native link SHA-256：`0b4b19243dbb781853ec75edd02691d32177ce98fd3b26f5456bee19611f0ebd`）
  - 反汇编实证：`ArmCpu::signalCPU` 已正确生成有序指令序列 `orr x8, x8, #0x1000000` → `dsb ishst` → **`msr ICC_SGI1R_EL1, x8`** → **`isb`**；`ArmCpu::interrupt` 含 `msr ICC_EOIR1_EL1, x20` → `isb`。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机验收结果（2026-12-07，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 重大里程碑，Batch 1+2 全部实机通过）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.466s`），无刷写、无切槽、无 GPT 修改。设备于 `868.5s` 后安全返回 Android `_a`（boot ID `735eb9fb-...` → `339ddfda-...`），FIEMAP 668 行校验通过。
  - 持久日志：`seq=3044`、`total=332,933` bytes（**333 KB / 8,727 行，0 次回绕**），`after.bin` SHA-256 `b965a4a12244a4a5e1d22a1bd2a5db5b2db397886e5050c1e8fb07f4f9030525`，见 [`eec46e74/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-eec46e74-bjlk8v2t/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-eec46e74-bjlk8v2t/boot-transcript.txt)。
  - **全部 Batch 1 + Batch 2 驱动实机验收通过（用户实机目视与交互确认“这一版 ok，触摸按键都可以”）：**
    1. **8 核 Oryon SMP + SGI 1 IPI 全通**：`online=8`、`steps=0,7,7,7,7,7,7,7`、`fail=0,0,0,0,0,0,0,0`、`psci=0,0,0,0,0,0,0`；实测跨核 IPI **`4746 / 4744`**（全 8 核均有 SGI：`sgi=11,2035,2105,585,1,4,2,1`），全 8 核稳定分担用户态负载。
    2. **SCMI PDP0/PDP1 调频 + 85°C 手持温控生效**：稳态结温由上次 `104.2°C` 降至凉爽的 **`54.0°C / 54.4°C`**（冷启爆发最高 `76.8°C`，瞬时过温触发热拔核保护后即刻自动恢复）。
    3. **Synaptics S3910P 触屏 + `FromEdgeTip` 边缘手势 + 物理按键全通**：`[PUHID] bound touch_ed=1 edges=1(k=1,e=0) btn_ed=1`；实机捕获 `[PUKEY] vol- down/up`、`[PUKEY] power down/up`；用户实测触控与按键均可用，日志记录 `Setup[239]` → `SBRestartManager` 重载与 `69` 帧连续渲染（`swaps=69 ok=69 rej=0 copies=69 ret=69 gen=69/69`）。
- **下一步：** 按用户需求评估并实现 UniXNU 官方教程的 **跳过开机引导（Skip Setup / `com.apple.purplebuddy` 等 5 份偏好 plist）** 与 **手机版界面（iPhone MobileGestalt/ADT 身份 vs 21H461 iPadOS 根的边界与落地方案）**。（已完成离线合并候选，见下方 `a0ad1296`。）

## 2026-12-07 `a0ad1296` Skip Setup + RAM-only iPhone 手机身份尝鲜离线候选（仅离线未上机）

- **离线改动内容（叠加在 `eec46e74` 全部实机通过的 Batch 1+2 驱动之上，严格不动手机 `iosroot.img`/分区/信任缓存）：**
  1. **跳过开机引导 + 防自动息屏**（[`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c)）：新增 `pudding_skip_setup=1` 启动参数与 `var_overlay_write_skip_setup()`，在进 `launchd` 前于 tmpfs `/private/var` 下创建 `/private/var/containers/{Bundle,Data/System,Shared/SystemGroup,Temp}`（`0755`），并向 `/private/var/mobile/Library/Preferences/` 写入 UniXNU 官方 5 份 XML plist（`501:501 0600`）：`com.apple.purplebuddy.plist`、`com.apple.purplebuddy.notbackedup.plist`、`com.apple.managedconfiguration.notbackedup.plist`、`com.apple.springboard.plist`（含 `--no-auto-dim` 的 `SBDisableAutoDim`/`SBDontDimOrLockOnAC`/`SBDisableIdleSleep`）、`com.apple.migration.plist`（`21H461`），日志记录 `[PUSKIP] skip-setup prefs written` 与 `PUSKIP rc`。
  2. **RAM-only iPhone 手机身份 ADT + `@3x` 显示缩放**（[`audit_pudding_logram_packaging.py`](../../device-dump/audit_pudding_logram_packaging.py) + [`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) + [`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py)）：新增 `--skip-setup` / `--phone-ui` 构建选项；在候选 FAT 内存副本里通过无损往返校验的 ADT 解析/序列化器仅修改设备身份字段（根节点 `model=iPhone11,2`、`target-type=D321`，保留 `compatible=xiaomi,pudding/qcom,sm8850`；`/product` 改为 `iPhone XS`、`artwork-device-idiom=phone`、`artwork-device-subtype=2436`、`artwork-scale-factor=3`、`compatible-device-fallback=iPhone10,3`、`thin-bezel=1`，保留 `sRGB` 与 `/buttons` `home-button-type=2`、8 核 `/cpus` 及 `/chosen` 激活属性），同步切至 `offline-legacy-unit-scale=3`（`1220×2656 @3x = 406×885 pt`），`kernel.macho.trustcache` 逐字节不变。
  3. **触控日志单行化**（[`pudding_touch.c`](../scripts/pudding_touch.c)）：将 `tc_hex()` 改为单次缓冲格式化输出，避免初始化十六进制转储耗尽 `pt_log_lines` 256 行限额。
- **离线构建、ADT 回读与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-a0ad1296-suilucak/`](../../device-dump/pudding-display-gop-aks-var-overlay-a0ad1296-suilucak/)
  - Tag：`a0ad1296e3604578ac3f25c0093377d6`
  - 镜像：`pudding-display-gop-aks-var-overlay-a0ad1296.img`（`12,263,424` bytes），SHA-256 `1739c60d3e0c7d2c0a36b33f1082317b29ec16256c8500ba0e47d85b719f870d`
  - Prelinked kernel SHA-256：`0f9f2d1c4e783424cf232c9f9bc6c1c5d9d85ae6dd2d6ede53709d3bca39f8ca`（Native link SHA-256：`c094edc5f38f8f7a62052752daeff3f1fb240ce073d7620a636c51656e6894a3`）
  - 成品镜像回读核验：FAT 内 `kernel.macho.adt`（`14,240` bytes，SHA-256 `d2952bf8232ce1126684320e29f4614b4d241a39513cd267803544faee0a8e9f`）无损回读全部 iPhone 身份属性与 8 核节点；`trustcache_unchanged=true`；5 个早启动对象全部 `reused_without_recompile=true`；`extent_count=668`；反汇编确认 `_reset_vector` 含 `0xffffff`、`ArmCpu::signalCPU` 含 SGI 1 `msr ICC_SGI1R_EL1`、内核含 `[PUSKIP]` 与全部 5 份 plist 键。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07，用户回复“启动”，唯一一次 RAM-only `fastboot boot`）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.464s`），无刷写、无切槽、无 GPT 修改。设备于 `1033.5s` 后安全返回 Android `_a`（boot ID `339ddfda-...` → `995de79f-...`），FIEMAP 668 行校验通过。
  - 持久日志：`seq=3352`、`total=348,219` bytes（**348 KB / 9,117 行，0 次回绕**），`after.bin` SHA-256 `c808c2d9f1ad027890495093087c1c01ca9cfa38a7b77806a3877f967fceab9e`，见 [`a0ad1296/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-a0ad1296-suilucak/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-a0ad1296-suilucak/boot-transcript.txt)。
  - **实机验证结论：**
    1. **Skip Setup（`pudding_skip_setup=1`）100% 一次通过**：`[PUSKIP] skip-setup prefs written` / `PUSKIP rc=0x0`；`Setup.app` 全程 0 次启动，直接进入 `SpringBoard[27]`（自身 0 崩溃，`[PUDISP-HB]` 4 拍 29 帧全部成功 `rej=0`，`PUDISP unit-scale=3` 生效）。
    2. **85°C 温控与触控单行日志生效**：`[PUTOUCH]` 完整记录 `140` 行（含实时 THP 坐标与 `4129 reports, 0 errors`）；高负载下 TSENS 结温被稳压在 `80.3–83.0°C`。
    3. **证实 UniXNU 官方关于 iPadOS 根与 iPhone 身份不混用的边界**：在 iPadOS 21H461 根上强设 `model=iPhone11,2 / artwork-device-idiom=phone` 触发 18 次进程崩溃（全部集中于 3 处 iPadOS 根缺失的 iOS 专属资产）：`PosterBoard`/`CollectionsPoster` 因缺少 iPhone 壁纸 `Collections.plist` 反复抛 `NSInvalidArgumentException` 循环拉起（至 `pid=698`）；`routined` 试图 `dlopen` 缺失的 iOS 专属 `MomentsOnboardingAndSettings.framework`；`iconservicesagent` 在 `CoreUI`/`CoreImage` `@3x` phone 路径下 `SIGSEGV`。
- **下一步：** 询问用户本次实机目视画面，并按用户选择构建干净的 **`--skip-setup` + 原版 iPad 身份（可选 `@3x` 纯缩放）** 零崩溃桌面候选，或推进后续驱动移植（Batch 3 背光/电量/USB）。

## 2026-12-07 阶段里程碑存档（Milestone Checkpoint: Batch 1+2 + Skip Setup）

按用户指示（「非常好没问题……这个先停一停，保存好当前进度，现在是一个里程碑」），将当前全部实机验证成果、源码、构建链与校验哈希冻结存档，作为后续 **Batch 3** 的可回滚基线。

### 已验证实机里程碑镜像（不可变保留，全部单次 RAM-only `fastboot boot`）

| 里程碑 | 候选目录 | Boot Image SHA-256 | 实机结论 |
| --- | --- | --- | --- |
| 1. 首次 0 崩溃进「Hello」 | [`e572dbba`](../../device-dump/pudding-display-gop-aks-var-overlay-e572dbba-ifx83wpx/) | `fb31012cea478cfb35ea39a521031c6d7073a7de6af04cfa1a0a647ecbc601f5` | 0 崩溃、`94` 帧 swap 全过、用户确认看到「Hello」 |
| 2. Batch 1+2 驱动全通（最稳 0 崩溃基线） | [`eec46e74`](../../device-dump/pudding-display-gop-aks-var-overlay-eec46e74-bjlk8v2t/) | `72fe0e6d6e8ea4db3777227d2b964252d6ae7d42f367288a3b1f73756acafe9a` | 8 核 Oryon SMP + SGI 1 IPI (`4746/4744`) + SCMI PDP0/PDP1 调频 + 85°C 温控稳压 `54.0°C` + Synaptics S3910P 触控 + `FromEdgeTip` 边缘手势 + 物理按键全通；用户确认「触摸按键都可以」 |
| 3. Skip Setup + 手机界面尝鲜 | [`a0ad1296`](../../device-dump/pudding-display-gop-aks-var-overlay-a0ad1296-suilucak/) | `1739c60d3e0c7d2c0a36b33f1082317b29ec16256c8500ba0e47d85b719f870d` | `pudding_skip_setup=1` 0 次启动 `Setup.app` 直进 `SpringBoard[27]` + 防息屏 + `@3x` + 85°C 温控 (`80.3–83.0°C`) + 单行触控日志 (`4129 reports, 0 errors`)；用户确认「非常好没问题」（注：在 iPadOS 21H461 根强设 `iPhone11,2` ADT 导致 `PosterBoard`/`routined`/`iconservicesagent` 18 次缺资产崩溃） |

### 冻结快照与环境状态

- **里程碑源码与校验快照**：[`device-dump/milestone-2026-12-07-batch1-2-skipsetup/`](../../device-dump/milestone-2026-12-07-batch1-2-skipsetup/)（含全部 11 份修改的驱动/构建/runner 脚本副本、本文档与进度 JSON 副本、以及 [`MANIFEST.json`](../../device-dump/milestone-2026-12-07-batch1-2-skipsetup/MANIFEST.json) 全量 SHA-256 清单）。
- **手机安全状态**：已安全停留在 Android `_a`（boot ID `995de79f-79f1-497c-bcec-e05bc3413ff6`），无后台任务、零刷写、零切槽、零改 GPT、`/data/local/tmp/iosroot.img`（668 FIEMAP extents）完全未动。
- **恢复开发入口（Batch 3 预备清单）**：
  1. 选定 Batch 3 底包 UI 身份：推荐 `--skip-setup` + 原版 iPad ADT + 纯显示缩放 `@3x`（0 崩溃 + `54°C`），或沿用 `iPhone11,2` ADT 并对缺资产守护进程做精简禁用；
  2. 离线移植 Batch 3 外设驱动（已核对 `dtbo-0.dts`/`dtbo-1.dts` 与 `pudding-ios/docs/PUDDING_DT.md`）：**PMK8850 SPMI RTC (`rtc@6100`)**、**`BQ27z561@55` 电量计 (`QUP1 I2C @ 0x0a94000`) + `IOPMPowerSource`**、**`AppleARMBacklight` + DSI0 Video Mode (`p3_42_02_0a_mp_dsc_vhm`) DCS `0x51` 背光亮度**、以及可选 **DWC3 (`0x0a600000`) USB CDC 实时日志**；
  3. 之后进入 **Batch 4**：Adreno 840 GPU / Metal + 双 `CS35L43` (`0x40`/`0x42`) ADSP 扬声器音频。

## 2026-12-07 `2db5caf3` 大升级离线候选（零风险小甜点 + 方案 B 优化 + Batch 3 四套外设 + 核心组件升级 + UFS 128 KiB/SSD 提速，仅离线未上机）

- **离线改动总览（严格离线，未触碰手机；完整核心组件与存储评估见 [`CORE_UPGRADE_AND_STORAGE_ASSESSMENT.md`](CORE_UPGRADE_AND_STORAGE_ASSESSMENT.md)）：**
  1. **零风险小甜点 + 方案 B（`iPhone11,2 / D321 / @3x`）降噪**：
     - [`audit_pudding_logram_packaging.py`](../../device-dump/audit_pudding_logram_packaging.py)：方案 B RAM-only ADT 新增上游 `21H461` 的 `/product/audio/wireless-splitter=1` 节点（无损往返校验通过，`kernel.macho.trustcache` 逐字节不变）。
     - [`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c)：在 `var_overlay_lite_plist` 中新增禁用 `com.apple.routined`（消除 iPadOS 21H461 根缺失 `MomentsOnboardingAndSettings.framework` 引起的崩溃）。
  2. **Batch 3 四套外设驱动（全部按 `dtbo-0.dts` / `dtbo-1.dts` / `pudding-0.dts` 逐址核验）**：
     - **PMK8850 SPMI RTC**（[`pudding_keys.c`](../scripts/pudding_keys.c)）：复用已实机验证的 SPMI v8 仲裁器读取 `rtc@6100`（PPID `0x061`，`0x46`/`0x48..0x4b`），支持 `pudding_rtc_offset` 或直设 `clock_set_calendar_microtime`，输出 `[PURTC]`。
     - **`BQ27z561@55` 电量计 + `IOPMPowerSource`**（[`pudding_gpi.h`](../scripts/pudding_gpi.h)、[`pudding_gpi.c`](../scripts/pudding_gpi.c)、[`pudding_battery.c`](../scripts/pudding_battery.c)、[`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp)）：移植 SM8850 QUP1 SE5 (`0x0a94000`, `qcom,gpi-dma@a00000`, `GPII {1,0,2,3,4}`, `GCC 0x52008`, `clk={2,5,11,22}`) 20s 周期轮询并直连 21H461 已导出的 `IOPMPowerSource` 发布真实电量/电压/电流/温度/循环数/充电状态（`[PUBATT]` / `[PUBATT-IO]`）。
     - **`AppleARMBacklight` + DSI0 探针/亮度**（[`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp) + 隔离 `NativeLegacyDisplay.cpp`）：注册 `AppleARMBacklight` 承接 CoreBrightness 滑块与熄屏指令，安全探测 DSI0 (`0x09ac0000`) Video Mode 寄存器（`pudding_dsi_bl=1` 探测 + `pudding_fb_dim` 平方根感知像素调光兜底，`pudding_dsi_bl=2` 可显式启用 Video Mode BLLP DCS `0x51`），输出 `[PUBL]`。
     - **SM8850 DWC3 USB 审计**（[`pudding_usb.c`](../scripts/pudding_usb.c)）：`pudding_usb=1` 对 `GCC @ 0x00100000` 五路 USB 时钟、`SMMU @ 0x15000000` Page 0（SID `0x40`，不碰 GRS1）与 `DWC3 @ 0x0a600000` 状态做非侵入只读核验（`[PUUSB]`）。
  3. **核心组件全面升级合并**：
     - **`ArmCpu` `9066b53b` → `7620b651`**（[`scripts/vendor/ArmCpu/`](../scripts/vendor/ArmCpu/)）：合并上游 Darwin 内联汇编修复、计时器 PPI 提权、直接 GIC SPI 分发 (`armcpu_spi_share`)、`armcpu-idle-latency-us=50`、失败从核 WFI 驻留，并叠加 SM8850 Aff2 `0xffffff` + PoC `dc civac` + SGI 1 (`1ULL<<24`) + `smp`/`sheng-smp` 双参数兼容。
     - **`AppleKeyStoreState` `42ff83e0` → `309cf585`**（[`scripts/vendor/AppleKeyStoreState/`](../scripts/vendor/AppleKeyStoreState/) + [`PuddingAksCallbacks.cpp`](../drivers/PuddingAksCallbacks.cpp)）：启用自包含 SHA-256 软件密钥包装（selector `10`/`11`/`23`/`40`/`160` + `native_aks_device_id`）及 per-user `kIOReturnNotFound`。
     - **`GopFramebuffer` 21H461 安全樱桃摘取**：合入上游 `e9ed763` 首帧 `vc_progress_set(FALSE, 0)` 停止内核进度条 + `pudding_fb_dim` 像素调光路径。
  4. **存储提速（融合最新 `ShengUfs 8f7ea0f` + `NativeUfs-myron cc33d26` 精华）**：
     - [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) (`compile_var_overlay_ufs`)：方向感知缓存维护（读前免 clean、写后免 invalidate）、`yield` 轻量门铃轮询（消除 `2000× isb` 停顿）、新增 `DKIOCISSOLIDSTATE=1` 并修复 `DKIOCGETMAXSEGMENTBYTECOUNTREAD`（`1` → `131072`）、以及带 36 位地址核验与 GPT LBA 1 逐字节开机自检的 **`pudding_ufs_fast=1` 128 KiB 高速 DMA 缓冲（单次吞吐 ×16，异常自动无损回退 `fw_list` `dma_blocks=2`）**。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-2db5caf3-q7ct87d4/`](../../device-dump/pudding-display-gop-aks-var-overlay-2db5caf3-q7ct87d4/)
  - Tag：`2db5caf3423546f7ae37f24be0363257`
  - 镜像：`pudding-display-gop-aks-var-overlay-2db5caf3.img`（`12,283,904` bytes），SHA-256 `fb8ab81905c22ffff333b3fdfd5cb5a95e276ae6288860bfef1831b0e961f932`
  - Prelinked kernel SHA-256：`29ec4ae5a2b63aeebff8388f0921be0607369ba6feb6eed4931473566ee744b7`（Native link SHA-256：`fe445a9b65f4c1014cc67d18628067f6ac4a91658fabc0e8b5ec2c3baaec777e`）
  - 方案 B ADT SHA-256：`c61aa30b330cb1bdf58d5b3f932103418c0a120d7f591ab84fa798fbcda22789`（`trustcache_unchanged=true`；命令行总长 `718` bytes < `DarwinBoot`/`XNU` 上限 `1024` bytes）
  - 反汇编与标记实证：`_reset_vector` 含 `and x0, x15, #0xffffff`；`ArmCpu::signalCPU` (`7620b651`) 含 `orr x9, x8, #0x1000000` → `dsb ishst` → `msr ICC_SGI1R_EL1, x9` → `isb`；`ArmCpu::startCPU` 含全部 8 段 `dc civac` 后 `smc #0`；预链接内核含 `[PURTC]`、`[PUBATT]`、`[PUBATT-IO]`、`[PUBL]`、`[PUUSB]`、`[PUUFS] fast128k`、`[PUSKIP]`、`com.apple.routined`、`PUDDING-SM885021`。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 17:32–17:46，用户回复“启动”，唯一一次 RAM-only `fastboot boot`）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.465s`），无刷写、无切槽、无 GPT 修改。卡在 `bsd_autoconf` 阶段（`vfs_mountroot` 之前，故持久 UFS 日志保持 `seq=3352` 未新增），`850.1s` 后安全返回 Android `_a`（boot ID `995de79f-...` → `912153ae-...`，FIEMAP 668 行校验通过）。
  - **用户实机屏幕照片实证**（串口未就绪前的开机日志实拍）：
    1. **首测即通的硬件突破**：
       - **`BQ27z561` 电量计 + QUP1 SE5 GPI DMA I2C 首次实机 100% 通过**：`[PUGPI] open gpii=1 se=5 pa=0x8c9112000 err=0` → **`[PUBATT] n=1 err=0 ok=1 soc=46% v=3832mV i=232mA t=32.0C rem=2847/6185mAh cyc=430 flg=0x0`**（同时实证 `kmem_alloc_contig` 36 位地址 `0x8c9112000` 经 SM8850 SMMU CB0 passthrough 可直接 DMA）。
       - **采集到 Pudding 实机 DSI0 寄存器**：`[PUBL] boot DSI0 ctrl=0x1f7 vid=0x1010 dma=0x14000000 int=0x10000`（`0x1f7` 同时置位 `DSI_EN|VIDEO_MODE_EN|CMD_MODE_EN`）。
       - `PUAKS stage=1 status=0xe00002e2` 核查与已通基线 `a0ad1296` 完全一致（因 `NativeKeyStoreEvents.o` 保留 `__mod_init_func` 在早期 `IOStartIOKit` 已完成 `AppleKeyStore` 注册，属正常早退，并非故障）。
    2. **导致卡死在 `bsd_autoconf` 的两个确切根因（全部代码/反汇编实证）**：
       - **根因 1（`ArmCpu 7620b651` 屏蔽了 SGI 1）**：上游 `7620b651` 将 `kSgiPpiEnable` 从 `0xffffU | (1U << 27)` 改为 `1U | (1U << 27)`，仅使能 SGI 0 而将 SM8850 核间中断所用的 **SGI 1 (`1U << 1`) 置 0**，导致全部 8 核核间 IPI 唤醒被 GIC Redistributor 屏蔽。
       - **根因 2（`pudding_power_services.cpp` 缺少剥离 `__mod_init_func` 后的元类初始化）**：`build_pudding_display_objects.py` 通过 `compile_late()` 剥离了 `pudding_power_services.o` 的 `__DATA,__mod_init_func`，但 `pudding_power_services_probe()` 未调用 `OSMetaClass::preModLoad()` + `__GLOBAL__sub_I_pudding_power_services.cpp` + `OSMetaClass::postModLoad()`，导致 `PuddingBattery::gMetaClass` 与 `AppleARMBacklight::gMetaClass` 全零后即调用 `registerService()`，锁死 IOKit 匹配队列（阻塞 `[PUHID]` 与 `IOCoreSurfaceRoot`）。

## 2026-12-07 `987109b0` 大升级修复版离线候选（修复 SGI 1 + `pudding_power_services` 元类初始化 + DSI0 Video Mode 保护 + UFS 缓存/SMMU 加固，仅离线未上机）

- **外科修复清单（全部纯 LF，严格离线未触碰手机）：**
  1. **修复 `ArmCpu 7620b651` SGI 1 屏蔽**（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）：将 `kSgiPpiEnable` 恢复为 `0xffffU | (1U << 27)`，反汇编确认 `ArmCpu::enableGic` 向 `ISENABLER0` 写入 `mov w10, #0x800ffff`，与 `ArmCpu::signalCPU` 的 SGI 1（`orr x9, x8, #0x1000000`）完全匹配。
  2. **修复 `pudding_power_services.cpp` 元类初始化与 DSI0 Video Mode 安全判定**（[`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp)）：在 `pudding_power_services_probe()` 入口执行 `OSMetaClass::preModLoad` → `__GLOBAL__sub_I_pudding_power_services.cpp` → `OSMetaClass::postModLoad`；移除 `PuddingBattery::start()` 中对 `IOClass` 的覆盖；针对实机 `DSI0 ctrl=0x1f7`（含 `VIDEO_MODE_EN` bit 1）改用 `(ctrl & 7u) == 5u` 判断纯 Command Mode，确保 Video Mode 面板默认走安全 `pudding_fb_dim` 软件感知调光（`pudding_dsi_bl=2` 才显式启用 BLLP 硬件写）。
  3. **控制台降噪 + `ml_io_map` 瘦身 + UFS `SID 0x60` 只读 SMMU 审计**（[`pudding_gpi.c`](../scripts/pudding_gpi.c)、[`pudding_battery.c`](../scripts/pudding_battery.c)、[`pudding_usb.c`](../scripts/pudding_usb.c)）：静默 `[PUGPI] ev type=0x22` 正常传输刷屏（仅报异常）；`pudding_battery.c` 与 `pudding_usb.c` 的 GCC/DWC3 映射从 `692 KiB` 压至 `12 KiB`；`pudding_usb.c` 并行只读审计 `apps_smmu` Page 0 的 USB (`0x40`) 与 UFS (`0x60`) `SMR`/`S2CR`。
  4. **UFS 缓存一致性加固 + 安全启动参数瘦身**（[`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)、[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）：修正读 DMA 前未 `dc civac` 的潜在脏行回写风险（读前+读后 `ufs_cache_invalidate`，写后跳过无效化）；`DKIOCGETMAXSEGMENTBYTECOUNTREAD` 动态回报 `dma_blocks * 4096`；结合 `NativeUfs-myron` 关于 SM8850 UFS `SID 0x60` `VA64=1` 约束的核查，`pudding_ufs_fast=1` 保留为 opt-in（默认保持稳定 `fw_list` + `yield` 轮询 + `DKIOCISSOLIDSTATE=1` + 修正缓存维护，待本轮 `[PUUSB] smmu ufs sid=0x60` 实机回读后再决定是否默认开启）；移除 7 个与 C 默认值重复的 boot-arg，命令行从 `718` bytes 压回 **`606` bytes**（短于 `a0ad1296` 的 `626` bytes）。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-987109b0-vat7gn1y/`](../../device-dump/pudding-display-gop-aks-var-overlay-987109b0-vat7gn1y/)
  - Tag：`987109b0ecb74c309c3e7c9795789c16`
  - 镜像：`pudding-display-gop-aks-var-overlay-987109b0.img`（`12,283,904` bytes），SHA-256 `c27c93677c2254be3d8ce387e5b2f90f3271dda9195ab0bbfe55becb1bd0d9af`
  - Prelinked kernel SHA-256：`bc5bdae6db1abfc2b03af0239b1d47f7742ebce5896b693c1989dfa4149f03aa`（Native link SHA-256：`b74a340c0b91258ebe99cf11530a894ce703091c496743d178f38f11067d83d6`）
  - 方案 B ADT SHA-256：`c61aa30b330cb1bdf58d5b3f932103418c0a120d7f591ab84fa798fbcda22789`（`trustcache_unchanged=true`；命令行 `606` bytes）
  - 反汇编实证：`ArmCpu::enableGic` 含 `mov w10, #0x800ffff`；`ArmCpu::signalCPU` 含 `orr x9, x8, #0x1000000` + `dsb ishst` + `isb`；`_reset_vector` 含 `and x0, x15, #0xffffff`；`_pudding_power_services_probe` 依次调用 `OSMetaClass::preModLoad` → `__GLOBAL__sub_I_pudding_power_services.cpp` → `OSMetaClass::postModLoad` → `getServiceRoot` → `pudding_battery_init` → `PuddingBattery` → `AppleARMBacklight` → `pudding_usb_init`。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 18:14–18:30，用户回复“启动”，唯一一次 RAM-only `fastboot boot`）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.463s`），无刷写、无切槽、无 GPT 修改。`903.0s` 后安全返回 Android `_a`（boot ID `912153ae-...` → `ecc8d4b4-...`，FIEMAP 668 行校验通过）；因停在 `bsd_autoconf`（`vfs_mountroot` 之前），持久日志保持 `seq=3352` 未新增。
  - **用户实机照片实证**（串口未就绪前的开机日志实拍）与源码锁死两大根因：
    1. **AB-BA 锁序死锁（`sStalledClassesLock ↔ sKextLock`）**：`987109b0` 修复 SGI 1 后从核立刻被唤醒，`puddingInputBootstrap` 在从核调用 `OSKextLoadKextWithIdentifier("IOHIDFamily")`（先锁 `sKextLock` → 再调 `preModLoad` 锁 `sStalledClassesLock`），同时主核 `pudding_power_services_probe()` 调用 `OSMetaClass::preModLoad`（先锁 `sStalledClassesLock` → 再在 `postModLoad` 调 `OSKext::lookupKextWithIdentifier` 锁 `sKextLock`），导致停在 `PUAKS service=0` 之后、`[PUBATT-IO]` 之前。
    2. **`AppleARMBacklight` 重名类 `panic()`**：21H461 预链接内核缓存已自带 Root kext `com.apple.driver.AppleARMPlatform` 定义的 `class AppleARMBacklight`；在 iOS 模式（`!XNU_TARGET_OS_OSX`）下 `OSMetaClass::postModLoad()`（`OSMetaClass.cpp:892`）遇重名类直接触发 `panic()`。

## 2026-12-07 `3673e165` 大升级离线候选（`PuddingBacklight` + 常规 `__mod_init_func` 去 `preModLoad` + `IOSurface` 串行化消 AB-BA 死锁，仅离线未上机）

- **外科修复清单（纯 LF，严格离线未触碰手机）：**
  1. **消除 `AppleARMBacklight` 重名类冲突**（[`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)）：将背光类更名为唯一类 **`PuddingBacklight`**（节点名 `pudding-backlight`，不触发 `AppleARMPlatform` 的 `IONameMatch=backlight`），并在 `IOService.cpp` 增加与 `IOWatchdog → PuddingWatchdog` 同款的 6 行 `AppleARMBacklight → PuddingBacklight` 匹配回退。
  2. **改用常规 `__mod_init_func` 注册，彻底删除运行期 `preModLoad`/`postModLoad`**（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) + [`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp)）：`PuddingBattery`（`IOPMPowerSource`）与 `PuddingBacklight`（`IOService`）均仅继承内核内建类，不再用 `compile_late()` 剥离构造函数；链接后核心 `__mod_init_func` 从 `0x318` 增至 `0x320`，由早期单线程 `IOStartIOKit` 自动完成元类注册。
  3. **消除全内核残留的 `sKextLock ↔ sStalledClassesLock` 并发竞态**（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）：`_native_legacy_display_late_probe` 按严格无死锁顺序执行：`native_keystore_probe` → `pudding_power_services_probe`（零 kext/元类锁）→ `OSKextLoadKextWithIdentifier("com.apple.iokit.IOSurface")` → `pudding_input_probe`。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-3673e165-4tny_1ap/`](../../device-dump/pudding-display-gop-aks-var-overlay-3673e165-4tny_1ap/)
  - Tag：`3673e16570e149bca435b509116a73ec`
  - 镜像：`pudding-display-gop-aks-var-overlay-3673e165.img`（`12,283,904` bytes），SHA-256 `f4dc59174fc47320b2718d440c016a76ac8292ac7cbd7efe647611b61cbfedd4`
  - Prelinked kernel SHA-256：`b8609bf3b5ba03e1b1fe1c66a4c89c69e23830a5eefcf455e0949ce547da5556`（Native link SHA-256：`b1cc1480071c4c6bb077d5a5831d0913529834daba4e10c82da7be36255b794d`）
  - 方案 B ADT SHA-256：`c61aa30b330cb1bdf58d5b3f932103418c0a120d7f591ab84fa798fbcda22789`（`trustcache_unchanged=true`；命令行 `606` bytes）
  - 反汇编实证：核心节 `6 __mod_init_func = 0x320`（含 `__GLOBAL__sub_I_pudding_power_services.cpp`，且 `pudding_power_services.o` 仅有 `PuddingBattery`/`PuddingBacklight`、无 `AppleARMBacklight`）；`_pudding_power_services_probe` 零 `preModLoad`/`postModLoad`；`_native_legacy_display_late_probe` 确认 `OSKextLoadKextWithIdentifier("IOSurface")` 严格先于 `pudding_input_probe`；`ArmCpu::enableGic` 含 `mov w10, #0x800ffff`，`ArmCpu::signalCPU` 含 SGI 1 `0x1000000`。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 18:44–18:59，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 大升级全栈实机通过！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.466s`），无刷写、无切槽、无 GPT 修改。运行 `901.2s` 后安全返回 Android `_a`（boot ID `ecc8d4b4-...` → `67c1de6e-...`，FIEMAP 668 行校验通过）。
  - 持久日志：`seq=3471`、`total=361,269` bytes（361 KB 完整无回绕），`after.bin` SHA-256 `ccf9c418aa9c3f91eeb0e738db93a09523277e3a716a9c35ee7140c2166252b4`，见 [`3673e165/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-3673e165-4tny_1ap/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-3673e165-4tny_1ap/boot-transcript.txt)。
  - **实机验证总览（全部 4 大阶段首战告捷）：**
    1. **Batch 3 四套外设全通**：
       - **PMK8850 SPMI v8 RTC (`rtc@6100`)**：`[PURTC] rc=0 raw=76551 off=0 wall=0`（SPMI 读取一次通过）。
       - **`BQ27z561@55` 电量计 + `IOPMPowerSource`**：`[PUGPI] open gpii=1 se=5 pa=0x8c910f000 err=0`；连续 30 轮（10 分钟）零错误实时采数：`soc=49% v=3904→3854mV i=+199→-380mA t=28.8→33.9°C rem=3000→2975/6185mAh cyc=430`，并准确联动 USB 插拔自动切换 `ext=1 chg=1` → `ext=0 chg=0` 推送至 `IOPMPowerSource`。
       - **`PuddingBacklight` + DSI0 探针**：`[PUBL] PuddingBacklight registered` + `[PUBL] boot DSI0 ctrl=0x1f7 vid=0x1010 dma=0x14000000 int=0x10000 mode=0`（与 `AppleARMPlatform` 零冲突）。
       - **SM8850 DWC3 USB + SMMU 审计**：`[PUUSB] gcc bcr=0x0 gdscr=0xfa22f800 clk=8000001×5`、`dwc3 id=0x33313130 gctl=0x102005 dctl=0x10f00000 dsts=0xd3a374 (ready for CDC)`（五路时钟与控制器均已就绪）；并证实 `pudding_ufs` 随后在 `slot=3` 成功写入 `ufs: smmu bypass ok`。
    2. **核心组件全面升级全部实机稳定**：
       - **`ArmCpu 7620b651` + `armcpu-idle-latency-us=50`**：8/8 核全上线（`steps=0,7,7,7,7,7,7,7 fail=0..0`），核间 IPI `2407/2404`（较 `a0ad1296` 的 `4746` 降低近半），静置频率稳落 `384/768 MHz`、结温稳在 `49.0–51.7°C`。
       - **`AppleKeyStoreState 309cf585`**：`PUAKS open=4`、`32+` 次调用全 `rc=0`。
       - **`GopFramebuffer` 樱桃摘取 + 方案 B 优化**：`SpringBoard[27]` / `backboardd[55]` 0 崩溃，`Setup.app` 0 启动；`[PUDISP-HB]` 5 拍 `swaps=25 ok=25 rej=0`；触控 `2133 reports, 0 errors` + 电源/音量键正常；`routined` 与 `iconservicesagent` 崩溃均清零（剩余 17 次崩溃中 16 次为 iPadOS 根缺 iPhone 壁纸 `CollectionsPoster`/`PosterBoard`、1 次 `announced`）。
    3. **UFS 实测提速（仅靠 `yield` 轮询 + 缓存修正，尚未开启 `pudding_ufs_fast=1`）**：
       - Verified-root 9.38 GiB 全量校验读从 `a0ad1296` 的 **`405.46 s`** 降至 **`366.60 s`（净提速 `-38.86 s` / `+11.5%` 吞吐）**；且 `ufs: smmu bypass ok` + `BQ27z561` 36 位 DMA 实证已为下一步开启 `pudding_ufs_fast=1`（128 KiB DMA 缓冲 ×16 吞吐）扫清障碍。
- **下一步可选方向（严格待用户决定）：**
  1. 开启 **`pudding_ufs_fast=1`**（128 KiB 连续 DMA + 开机 LBA 1 逐字节自检回退）冲击 5–10× 启动读盘加速，并可选接入 `pudding_rtc_offset` 同步准确实时时钟；
  2. 方案 B 进一步降噪（在 `disabled.plist` 精简 `PosterBoard`/`CollectionsPoster` 或切纯 iPad 身份 `@3x` 达成 0 崩溃）；
  3. 同步本轮里程碑源码与文档至 Git 仓库，或向 Batch 4（USB CDC 实时串口 / Adreno 840 GPU / 音频）推进。

## 2026-12-07 `b8f2ac92` Batch 4 离线候选（128 KiB UFS 提速 + PMK8850 RTC 自动对时 + DWC3 USB CDC 实时日志 + Adreno 840v2 Phase 1 GPU 驱动，仅离线未上机）

- **用户指令范围（音频优先级降低，严格离线未触碰手机）：**
  1. **解锁 128 KiB UFS 高速 DMA（`pudding_ufs_fast=1`）**（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)）：默认注入 `pudding_ufs_fast=1`（通过 `kmem_alloc_contig` 分配 128 KiB WB 可缓存连续缓冲、校验 `<64 GiB` 36-bit SMMU 范围并做 LBA 1 GPT 逐字节自检，不匹配自动回退 `dma_blocks=2`），同时放宽 `ufs_vr_slot0_clear_enabled()`（`dma_blocks >= 2`）与 `ufs_command()` 长度检查（`4096..131072`），保持 slot-0 快速清空并同时消除 `3673e165` 实测中 uncacheable `fw_list` 复制（87s）与 74 万次 8 KiB SCSI 往返开销（目标 9.38 GiB 校验扫描从 `366.6s` 压缩至 `~40–60s`）。
  2. **PMK8850 RTC 自动壁钟对时**（[`pudding_keys.c`](../scripts/pudding_keys.c)）：依据 `3673e165` 实机回读 `[PURTC] rc=0 raw=76551`（2026-12-07 18:45:09+08:00，UTC epoch `1796640309`）校准内置 `PK_DEFAULT_RTC_OFFSET = 1796563758LL`，开机自动调用 `clock_set_calendar_microtime()` 同步正确日期时间（仍支持 `pudding_rtc_offset=<n>` 覆盖或 `=0` 禁用）。
  3. **完整 SM8850 DWC3 USB CDC ACM 实时内核日志驱动**（[`vendor/qcomusb/`](../scripts/vendor/qcomusb/) 7 个 `.c` + [`pudding_usb.c`](../scripts/pudding_usb.c) + `pe_serial.c` `pudding_log_set_usb_sink()` 钩子）：
     - 完整集成 `qcomusb`（`VID 0x1209 / PID 0x316d`，产品名 `"Xiaomi 17 XNU Debug"`，序列号 `"PuddingXnuUsbDebug"`），所有 MMIO 窗口均走 `ml_io_map_unmappable(..., VM_WIMG_IO)`（占 8 MiB `io_submap` 为 0 字节）。
     - `QcomUsbBypass.c` 适配 `pudding` 实机 `SID 0x40 slot=-1` 状态：自动申请首个空闲 SMR 槽位，从 `banks - 2` 向下选择未用且禁用的 CB（留出顶槽 `banks - 1` 给 UFS、槽 `0` 给 GPI），且在 `pudding_usb_init()` 同步完成（`<2 ms`，`QUD_INIT_ENUM_WAIT_MS=0`），严格早于 `vfs_mountroot`/`pudding_ufs` 杜绝 SMMU 并发写；`QcomXnuUsbDebug.c` 移除 `master_cpu` 单核限制（无锁原子 `usb_busy` + 关中断 + 环形缓冲防递归）。
     - 通过 `pudding_log_set_usb_sink()` 将每一条 `pudding_fbcon_mark()` 结构化内核日志实时镜像到 USB-C CDC ACM 串口，并起 4 ms 后台轮询线程持续收发（保留 `HELLO`/`PING`/`STATUS`/`SCREENSHOT` 控制协议，`QUD_PSCI_SMC_RESET=0` 不接管 `PE_halt_restart`）。
  4. **Adreno 840v2（`chipid=0x44050a01`, `gen8-2-1`）Phase 1 硬件带起驱动与移植蓝图**（[`pudding_gpu.c`](../scripts/pudding_gpu.c) + [`ADRENO840_PORTING_PLAN.md`](ADRENO840_PORTING_PLAN.md)）：
     - 3 秒延迟后台线程、纯 `ml_io_map_unmappable` 零 `io_submap` 开销；所有寄存器偏移已与主线 Linux `torvalds/linux/drivers/clk/qcom/{gcc,gpucc}-kaanapali.c` 及 `dt-out/pudding-0.dts` 逐项核对一致：使能 `GCC_GPU_CFG_AHB_CLK (0x71004)`、`GCC_GPU_GEMNOC_GFX_CLK (0x71010)` 与 `GPLL0` 投票（`0x52000` bits 15/16）→ 解折叠 `GPU_CC_CX_GDSCR (0x9080)` 并开启 `CXO_AON (0x9008)`/`CXO (0x90e4)`/`HUB_AON (0x93ec)`/`AHB (0x90bc)`/`SMMU_VOTE (0x7000)` → 在确认 `cx_on` 且对应时钟就绪后安全探测 `gx_clkctl@0x03d68024`、`cx_misc@0x03d9e000` 与 `kgsl-smmu@0x03da0000`（`sCR0`/`IDR0..2`/活跃 SMR），绝不触碰未上电的 GX 核区（`0x03d00000`）。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-b8f2ac92-luwnhdaj/`](../../device-dump/pudding-display-gop-aks-var-overlay-b8f2ac92-luwnhdaj/)
  - Tag：`b8f2ac92fdb94e4f961dfeb4771a9aff`
  - 镜像：`pudding-display-gop-aks-var-overlay-b8f2ac92.img`（`12,328,960` bytes），SHA-256 `34ab75c6977a842167117f462382c6aebbe26313570ea4c9819fd44bb85a156b`
  - Prelinked kernel SHA-256：`60ce56712ab6d86b4abac4bbd6bd3e6c68f024bfb31cd65a285fe256f950505e`（Native link SHA-256：`38d260e6cda5355f9be2b675e1f6d1d82dae207e0ef8a22fed2664ec6bf69a63`）
  - 方案 B ADT SHA-256：`c61aa30b330cb1bdf58d5b3f932103418c0a120d7f591ab84fa798fbcda22789`（`trustcache_unchanged=true`；命令行 `625` bytes，远低于 XNU `BOOT_LINE_LENGTH=1024`，含 `pudding_ufs_fast=1`）
  - 反汇编与符号实证：`ArmCpu::enableGic` 含 `mov w10, #0x800ffff`，`ArmCpu::signalCPU` 含 SGI 1 `0x1000000`，`_reset_vector` 含 `and x0, x15, #0xffffff`；节 `6 __mod_init_func = 0x320`（无 `AppleARMBacklight` 重名类）；`_pudding_power_services_probe` 零 `preModLoad` 且依次调用 `_pudding_usb_init` → `_pudding_gpu_init`；`_native_legacy_display_late_probe` 保持 `IOSurface` 严格先于 `pudding_input_probe`；已链接 `_qcom_usb_debug_map`、`_qcom_usb_debug_init`、`_qcom_usb_debug_write`、`_qcom_usb_debug_poll`、`_pudding_log_set_usb_sink`、`_pudding_gpu_init` 与 `[PUUFS] fast128k`/`[PUUSB] cdc`/`[PUGPU]` 标记。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 19:54–20:02，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 三大核心突破实机通过！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.462 s`），无刷写、无切槽、无 GPT 修改。运行 `469.9 s` 后用户长按电源键安全返回 Android `_a`（boot ID `67c1de6e-...` → `9b419076-...`，FIEMAP 668 行完好）。
  - 持久日志：`seq=4128`、`total=391,445` bytes（391 KB 完整无回绕），`after.bin` SHA-256 `034fa8d49a5e3e74179ad49e32fb80b4f2e574bfc62e6b147a6b1bcb09c7e60c`，见 [`b8f2ac92/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-b8f2ac92-luwnhdaj/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-b8f2ac92-luwnhdaj/boot-transcript.txt)。
  - **实机验证总览：**
    1. **128 KiB UFS 高速 DMA（`pudding_ufs_fast=1`）— 实机提速 29.6× / 32.7×（721.3 MiB/s）！**
       - `[PUUFS] fast128k verified dma_blocks=32 ssd=1`，`fast pa=0x00000008ca50c000`（LBA 1 GPT 逐字节自检一次通过）。
       - Verified-root 9.38 GB（8.74 GiB）全量扫描耗时从 `a0ad1296` 的 **`405.46 s`**、`3673e165` 的 **`366.60 s`** 断崖式暴跌至 **`12.40 s`**（Window 0: `8.10 s` / `46,369` cmds，其中 `copy` 从 `87.07 s` 降至 `0.49 s`；Window 1: `4.31 s` / `25,200` cmds），整体加速 **32.7×**（相比 `3673e165` 加速 **29.6×**），用户实机直呼“开机挺快的”。
    2. **PMK8850 RTC 自动壁钟对时 — 精确到秒！**
       - `[PURTC] rc=0 raw=80726 off=1796563758 wall=1796644484 src=cal` → `2026-12-07T19:54:44+08:00`（较 `19:54:41` `Booting OKAY` 仅差 3 秒内核冷启耗时）。
    3. **Adreno 840v2（`chipid=0x44050a01`）Phase 1 GPU 硬件带起 — 首次上机 100% 全通！**
       - `[PUGPU] gcc before bcr=0x0 cfg_ahb=0x8000001 gemnoc=0x88000003 gpll0=0xe0217f`
       - `[PUGPU] gpucc before cx=0x222f801 ... smmu=0x80000000` → **`[PUGPU] gpucc after cx_on=1(0xfa22f800) cxo=1/1 hub=1 ahb=1 smmu=1`**（成功解除 CX GDSC 折叠并开启全部 5 路 GPUCC 时钟）。
       - `[PUGPU] Adreno840v2 CX live: gx_gdsc=0x0 cx_misc=0x0/0x0`（零总线挂死/零 SError）。
       - **`[PUGPU] kgsl-smmu cr0=0x210406 idr0=0x4c017e18(smr=24) idr1=0x40000015(cb=21) idr2=0x5511`**、`active_smr=0 ready for Phase2 GMU/SQE bring-up`（独立 GPU SMMU 实机 EL1 可达，24 组 SMR / 21 个 CB / 36-bit IAS/OAS）。
    4. **DWC3 USB CDC ACM — 物理枚举已拉起，定位到 `GET_DESCRIPTOR`（代码 43）故障面：**
       - `[PUUSB] cdc map=1 ok=1 ph=3 err=0 cr=0 qr=0 dr=0 slot=0 bank=79 aw=64 dma=0x8c3a90000`（DWC3 成功初始化并置 `RUN_STOP=1` 拉起 D+，Windows 设备管理器已检测到新设备接入，但 `GET_DESCRIPTOR` 请求失败报代码 43；且 `[PUUSB] cdc live polls=390 ev=0 accepted=3772 replayed=3772 pend=0 drop=0`）。
       - **下一步定位与修复方向**：① `QcomUsbBypass.c` 补齐与 `pudding_ufs` 一致的强制写 `SCTLR=0`/`CBA2R=1`/`CBAR=0x10000`（或 `0x1f000` coherent）+ 逐项回读校验（失败自动换下个 bank）；② `QcomXnuUsbDebug.c` 将 `poll_owned()` 事件预算从 `1` 扩至 `64`、`dc ivac` 改 `dc civac`、轮询间隔调至 `1–2 ms`；③ `pudding_usb.c` 打印 `st.traces`/`last_trace`/`trace_a`/`trace_b`、`DWC3_DSTS`/`GEVNTCOUNT(0)`、`SMMU GFSR`/`CB_FSR`/`SMR`/`S2CR`/`CBAR` 以便一举打通 USB CDC 枚举。
    5. **系统其余功能稳定**：8 核 Oryon SMP、SCMI 调频与温控（`45.5–48.6°C`）、`BQ27z561` 电池（`65% 4098→4017mV`）、`PuddingBacklight`、触控与按键、`SpringBoard` 31 次 swap (`ok=31 rej=0`)、`AKS` 32 次调用全 `rc=0` 均正常。
- **下一步：** ① 修复 DWC3 USB CDC ACM 枚举（代码 43）让 Windows 识别出实时串口；② 同步从手机 Android `/vendor/firmware_mnt/image/` 只读提取 `gen80200_{gmu.bin,sqe.fw,aqe.fw}`（需用户授权执行只读 `adb pull`）以启动 Adreno 840v2 Phase 2（GMU + SQE 硬件命令环带起）。

## 2026-12-07 `b99480fc` Batch 4B 离线候选（DWC3 USB CDC Stage-1 SMMU 修复 + Adreno 840v2 Phase 2 GMU 冷启，仅离线未上机）

- **经用户明确授权完成的只读固件提取（零写入手机）：**
  - 从小米 17 `/vendor/firmware/` 只读流式提取并校验本地与设备端 SHA-256 逐字节一致，保存于 `device-dump/adreno840-fw/`：
    - `gen80200_gmu.bin`（`112,570` B，SHA-256 `7e2f9381dbae6ba3eda632e51e07377a90a9549e2e164a033255ab4ecd431ba8`，GMU FW v5.03.0027 `0x50030027`）
    - `gen80200_sqe.fw`（`121,172` B，SHA-256 `1f1c7bae8050a9910902ec42b3d741ff3a68bc21114dea966a502ade2a9b606d`）
    - `gen80200_aqe.fw`（`25,880` B，SHA-256 `ed7916ca84e663d63fa94b0d40cc8c222e362e6cff860c539a8cca30d3721b68`）
- **本轮离线升级清单（全部纯 LF）：**
  1. **修复 DWC3 USB CDC 代码 43 枚举问题**（[`Sm8850.h`](../scripts/vendor/qcomusb/soc/Sm8850.h) + [`QcomUsbDmaDomain.c`](../scripts/vendor/qcomusb/soc/QcomUsbDmaDomain.c) + [`QcomXnuUsbDebug.c`](../scripts/vendor/qcomusb/kernel/QcomXnuUsbDebug.c) + [`pudding_usb.c`](../scripts/pudding_usb.c)）：
     - 核对 `pudding-0.dts` 确认 `dwc3_mem_region` 将 DWC3 DMA 窗口限定在 `0x90000000..0xefffffff`，而静态内核 `usb_dma` 位于 35 GiB 高位 `0x8c3a90000`；将 `Sm8850.h` 切换为 `QUD_DMA_PREFER_IDENTITY=0 / QUD_DMA_BYPASS_BANK=0`，启用私有 AArch64 Stage-1 SMMU 域（`QcomUsbDomainInstall`）将 **`IOVA 0x90000000` 映射到 `usb_dma` 物理地址**并做全寄存器回读校验。
     - `QcomUsbDmaDomain.c` 仅扫描有效 NS `S2CR` 引用的 bank（避免触碰 QHEE/TZ 保护 bank），并从 `bank_count - 2`（79 号）向下挑选空闲 CB，留出 80 号给 UFS、0 号给 GPI。
     - `QcomXnuUsbDebug.c` 将 `dc ivac` 升级为 `dc civac`、`poll_owned()` 单次事件预算由 `1` 扩至 `64`；`pudding_usb.c` 轮询间隔缩至 `2 ms`，并打印完整 SMMU `sCR0/sCR2/GFSR/CB_FSR`、`DWC3 DCTL/DSTS/GEVNTCOUNT/QSCRATCH` 及 `traces`。
  2. **Adreno 840v2 Phase 2 GMU + `kgsl-smmu` + HFI 驱动**（[`pudding_gpu.c`](../scripts/pudding_gpu.c) + [`pudding_adreno840_gmu_fw.h`](../scripts/pudding_adreno840_gmu_fw.h) + [`ADRENO840_PORTING_PLAN.md`](ADRENO840_PORTING_PLAN.md)）：
     - 严格对齐主线 Linux `a6xx_gmu.c` / `a8xx_gpu.c` / `a6xx_hfi.c`：使能全套 Kaanapali 关键 AON 与 GMU 时钟（`RSCC_XO_AON`/`CXO_AON`/`RSCC_HUB_AON`/`CXO`/`HUB_AON`/`HUB_CX_INT`/`AHB`/`CX_GMU`/`MEMNOC_GFX`/`SMMU_VOTE`）；读取 A8xx `CX_MISC` 切片掩码与熔丝并在必要时执行 `qcom_scm_gpu_init_regs(0x9)`（`SMC 0x42002801`）；在 `kgsl-smmu@0x03da0000` 为 GMU `SID 0x05` 安装 3 级 AArch64 Stage-1 页表（映射 `0x00004000` icache、`0x60000000` dummy、`0x60010000` HFI、`0x60020000` log、`0x60400000` debug，带全寄存器回读门禁）；加载嵌入式 `gen80200_gmu.bin` 并校验 `GMU_CORE_FW_VERSION (0x1d3f8)` 回读 `0x50030027`；初始化 HFI 队列表，释放 `CM3_SYSRESET` 并轮询 `GMU_CM3_FW_INIT_RESULT` 与 `GMU_HFI_CTRL_STATUS`。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-b99480fc-a72hx_tp/`](../../device-dump/pudding-display-gop-aks-var-overlay-b99480fc-a72hx_tp/)
  - Tag：`b99480fc0537434080db60d75b5a0068`
  - 镜像：`pudding-display-gop-aks-var-overlay-b99480fc.img`（`12,402,688` bytes），SHA-256 `8ab06cddc97022c996e4d549dcff59b68fcb9b694fc42b1daa46d569a726d087`
  - Prelinked kernel SHA-256：`1d68e0d3fecd382a7afb1a92eeb962997f0a1a357efc1441958d51e19613610d`（Native link SHA-256：`c3fc4e8b278d491076fe83b8475ac6fe93b99d3eb30ac97d27ec36f332640950`）
  - 反汇编验证：`_qcom_usb_debug_init` 已切换调用 `_QcomUsbDomainInstall`（不再走 bypass），`_poll_owned` 含 `dwc3_poll(..., 0x40)`，`_pg_probe_thread` 完整链接 `_pg_scm_gpu_init_regs` / `_pg_setup_gmu_smmu` / `_pg_load_gmu_fw` / `_pg_init_hfi_table`，并保留全部 `ArmCpu` / `__mod_init_func=0x320` / `IOSurface` 不变量。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何重启或 `fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 20:36–20:46，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — USB CDC 枚举全通 + Adreno 840v2 TZ/SMMU/GMU 固件加载全通！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.461 s`），无刷写、无切槽、无 GPT 修改。运行 `572.2 s` 后安全返回 Android `_a`（boot ID `9b419076-...` → `c5b14c47-...`，FIEMAP 668 行完好）。
  - 持久日志：`seq=4656`、`total=425,972` bytes（426 KB 完整无回绕），`after.bin` SHA-256 `832e7c7f36f5cf2eacb4200235938e8324864ae3dcf359df9268248905fcccd0`，见 [`b99480fc/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-b99480fc-a72hx_tp/after.txt) 与 [`boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-b99480fc-a72hx_tp/boot-transcript.txt)。
  - **实机验证总览：**
    1. **DWC3 USB CDC ACM 实时串口 — 私有 Stage-1 SMMU 一次打通 Windows USB 2.0 HS 枚举！**
       - `[PUUSB] smmu cr0=0x240406 cr2=0x0 gfsr=0x0 smr0..3=60/540/80020800/40`
       - **`[PUUSB] cdc map=1 ok=1 ph=3 err=0 cr=0 qr=0 dm=16 dr=0 stg=8 slot=0 bank=79 iova=0x90000000 dma=0x8c3aac000`**（`dm=16` 私有 Stage-1 SMMU 域 `LIVE`，精准将 `0x90000000` 映射到 35 GiB `usb_dma`）。
       - **`[PUUSB] cdc live#0 polls=1143 tr=31(5:80060302/40900ff) acc=3915 rep=3915 txp=3915 dctl=90f00000 dsts=826938 ev=0 qscr=10100000 gfsr=0 fsr=400`** 与 `live#1 acc=5234 rep=5234 txp=5234`：共收到 **31 条 DWC3 控制/总线事件**，`80060302/40900ff` 实证 Windows 已成功读回产品字符串描述符 `"Xiaomi 17 XNU Debug"`，链路处于 USB 2.0 High-Speed U0 活动态，`SMMU gfsr=0 / fsr=400` 零缺页，5,234 B 实时日志就绪待主机串口工具打开（拉高 DTR）即刻输出！
    2. **Adreno 840v2 Phase 2 — 五大核心硬件里程碑首次全通，锁定 `GMU boot=0` 唯一收口点：**
       - **全部关键 GPUCC 时钟就绪**：`[PUGPU] gpucc cx=1(0xfa22f800) cxo=1/1 hub=1/1 ahb=1 gmu=1 noc=0/0 smmu=1`。
       - **TrustZone SIP SMC 解锁 GPU 熔丝一次通过**：`[PUGPU] scm gpu_init_regs rc=0 a1=0x0 fuse_after=0x7`（`SW_FUSE_VALUE` 从 `0x0` 解锁为 `0x7` = Raytracing + Fastblend + LPAC 全开！）。
       - **GMU MMIO 实机可读**：`[PUGPU] gmu before rst=0x1 cfg=0x4052 init=0x0 ver=0xd750bd43 rpmh=0xf fence=0x0 rscc=0x0`。
       - **`kgsl-smmu@0x03da0000` GMU `SID 0x05` 私有 Stage-1 页表一次就绪**：`[PUGPU] gmu-smmu S1 ok slot=0 cb=20 cbar=0x1f300 fsr=0x400 ttbr0=0x5000008caa49000`。
       - **`gen80200_gmu.bin` 实机写入硬件 ITCM/DTCM 并回读校验通过**：`[PUGPU] gmu-fw loaded itcm=508 dtcm=64 icache=111628 dum=0 unm=0 ver=0x50030027 itcm0=0x10007f80`（精确回读版本 `0x50030027` 与 Cortex-M3 栈顶 `0x10007f80`）。
       - **剩余唯一收口点（`[PUGPU] GMU cb=20 boot=0 init=0x0 hfi=0x0 gfsr=0x0 fsr=0x400`）**：`L323` 显示 `rscc=0x0` 且 `L319` 显示 `noc=0/0`——尚未执行 `a6xx_rpmh_start()`（拉起 `GMU_RSCC_CONTROL_REQ BIT(1)` 等 `ACK`）与配置 `gpu_cc_gmu_clk_src` / `gpu_cc_hub_clk_src` RCG 频率及检查 `gmu_cx`/`gmu_mx` 电源域；补齐后即可冲刺 `GMU boot=1 init=0x100 hfi=0x1`。
    3. **基础子系统零退化**：128 KiB UFS 再次稳定 `12.46 s` 读完 9.38 GB；RTC 自动对时精确至 `20:36:30`（距 `Booting OKAY` 仅 1 秒）；`SpringBoard`/`backboardd` 全程 **0 次崩溃/重启**（`[PUEXIT-DESC]: 0`，`42/42 swaps ok rej=0`），触控/按键/8 核 SMP/SCMI/电池均稳。
  - **用户实机反馈补充（2026-12-07 20:51）**：① Windows 侧仍报 **代码 43**（尽管 DWC3 已通过 Stage-1 SMMU 收到 31 条事件并响应至 `80060302/40900ff`）；② iOS 电池充电状态存在两处异常——先前插线充电一段时间后状态会掉（实测日志 `L387`: 负载上升后 500 mA PC USB 净电流变为 `-45 mA`，触发 `cur > 20` 误判掉充），本次则是拔线后状态仍停留在充电中（因 `pudding_battery.c` 20 s + `PuddingBattery` 10 s 轮询延迟最长 30 s）；③ 用户明确要求**优先点亮 GPU**。
- **下一步：** 进入 Batch 4C（`2f7dcd7b`）——以点亮 **Adreno 840v2（GMU + HFI + GX + RBBM）** 为最高优先级，并同步修复电池充电状态判断与响应延迟。

## 2026-12-07 `2f7dcd7b` Batch 4C 离线候选（Adreno 840v2 GMU/HFI/GX 点亮 + 电池 3 s 充电状态修复，仅离线未上机）

- **对 `b99480fc` `GMU boot=0` 的根因反汇编与主线对照定位（`gen80200_gmu.bin` + `a8xx_catalog.c` + `gpucc-kaanapali.c` + `a6xx_gmu.c`）：**
  1. **缺失 GMU scatter-loader 必需的 3 段 SMMU IOVA 区域 + ICACHE 不可执行**：反汇编 `gen80200_gmu.bin` ITCM `Reset_Handler @ 0x104` 证实其启动即写入 `0x10007fdc`（`DTCM + 0xff7`），随后按 scatter table 拷贝/清零 `0x00100000`（`BLK[10] = 0x21b30`）、`0x00200000`（`BLK[11] = 0x1eaa0`）、`0x00300000`（`BLK[12] = 0x29800`）；`b99480fc` 仅映射了 `0x00004000`（128 KiB），且对代码段置了 `UXN|PXN`、未写 `kgsl-smmu` `ACTLR = 0x32b`。
  2. **`.gmu_chipid` 与 `a840_gbif` 寄存器不完整**：主线 `a8xx_catalog.c` 针对小米 17 `0x44050a01` 明确规定 `.gmu_chipid = 0x08020100`（`b99480fc` 误写成 `0x4405a100`），且需写入全部 4 组 `GBIF_QSB_SIDE0..3 (0x3c03..0x3c06) = 0x00071e20`。
  3. **未配置 GPUCC GMU/HUB RCG 时钟源且未唤醒 RSCC**：需检查 `GPU_CC_GMU_BCR (0x9314)`、将 `gpu_cc_hub_clk_src (0x93f0/0x93f4)` 切至 `0x603`（`150 MHz`）、`gpu_cc_gmu_clk_src (0x9318/0x931c)` 切至 `0x505`（`200 MHz` via `GPLL0`，带 `0x001` BI_TCXO 回退），并在加载固件前按 `a6xx_rpmh_start()` 通过 `RSCC@0x03d50000` 唤醒 GPU RSC。
- **本轮离线升级清单（全部纯 LF `CR=0`）：**
  1. **Adreno 840v2 Phase 2 + Phase 3（[`pudding_gpu.c`](../scripts/pudding_gpu.c)）**：
     - 补齐 GPUCC `GMU_BCR`/`GMU` (`200 MHz`)/`HUB` (`150 MHz`) RCG 配置与前后日志；映射 `RSCC@0x03d50000` 执行 `a6xx_rpmh_start()`。
     - 将 GMU SMMU 连续内存池扩至 **`1 MiB`**，在 `kgsl-smmu@0x03da0000` 3 级 Stage-1 页表中映射全部 4 段 scatter-load IOVA（`0x00004000` 128 KiB、`0x00100000` 144 KiB、`0x00200000` 128 KiB、`0x00300000` 176 KiB，均为 **RWX `UXN=0/PXN=0`**）及 `dummy`/`hfi`/`log`/`debug`，写入 `ACTLR = 0x32b`。
     - 修正 `REG_A8XX_GMU_GENERAL_10 = 0x08020100`、`a840_gbif` 全部 5 个寄存器，并读取 **`dtcm_boot = 0x10007fdc`** 与 A8xx `GMU_ALWAYS_ON_COUNTER_L (0x1f840)` 作为启动 X 光诊断。
     - **Phase 3 同次冲刺 GX 上电与 RBBM 实读**：一旦 `GMU boot=1 && hfi=1`，直接只读解析实机 AOP **`cmd-db@0x81c60000`**（`gfx.lvl`/`gmxc.lvl`/`mx.lvl`/`cx.lvl`/`gbx.lvl` 及 `SH0`/`MC0`/`ACV`/`CN0`），按主线 `a6xx_hfi.c` 依次下发 `HFI_TABLE_GPU_PERF`、`HFI_H2F_MSG_BW_TABLE`、`CORE_FW_START`、`START`、`GX_BW_PERF_VOTE`，随后拉起 **`GMU_OOB_GPU_SET`**，并在确认 `GX` 上电（`GMU_PWR_CLK_STATUS 0x1f7e8` / `CX_MISC_GFX_PWR_CLK_STATUS 0x20c`）后映射 `0x03d00000` 实读 **`A8XX_RBBM_STATUS (0x012<<2)`**、`RBBM_INT_0_STATUS`、`CP_SQE_CNTL`！
  2. **电池充电状态与延迟修复（[`pudding_battery.c`](../scripts/pudding_battery.c) + [`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp) + [`pudding_usb.c`](../scripts/pudding_usb.c)）**：
     - 将 `BQ27z561` 轮询周期从 `20 s → 3 s`、`PuddingBattery` IOKit 定时器从 `10 s → 3 s`，拔线后 **≤ 3 秒**刷新；
     - 在 `pudding_usb.c` 导出 `pudding_usb_host_connected()`（检测 DWC3 `RUN_STOP=1 && !HALTED && USBLNKST==0` 且主机 SOF 帧号递增），与 `BQ27z561` 电流 `cur > 15 mA` 联合判定 `ext`/`chg`——插 PC 500 mA USB 哪怕高负载净电流为负也不会掉充电图标，拔线瞬间 SOF 停跳立即掉充；
     - 在 `pudding_usb.c` 将轮询睡眠缩至 `1 ms` 并补打 `DWC3_DALEPENA (ep=)` 以便顺手观察 Windows 是否下发过 `SET_CONFIGURATION`。
- **离线构建、反汇编审计与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-2f7dcd7b-x0f9mw7r/`](../../device-dump/pudding-display-gop-aks-var-overlay-2f7dcd7b-x0f9mw7r/)
  - Tag：`2f7dcd7bf50b4aabaa8cafdf78e2134f`
  - 镜像：`pudding-display-gop-aks-var-overlay-2f7dcd7b.img`（`12,406,784` bytes），SHA-256 `c7b893e03da1d5df32e6a132f6e439c2637e7a45055be97b7e0dae4f2467b117`
  - Prelinked kernel SHA-256：`058ac139dd7142ed2148bc527b0b6a5486ed9ee09f22645ae592f532bd2758fc`（Native link SHA-256：`c545333da8728d82d6a500479a544ede2849a5716e2f2e25278a26e6f650cc8d`）
  - 反汇编与符号审计通过：`kernel.prelinked.macho` 链接 `_pudding_gpu_init`、`__ZN14PuddingBattery11pollBatteryEv`、`_pudding_usb_host_connected`；`pudding_gpu.o` 反汇编实证 `ACTLR=#0x32b`、`GMU RCG=#0x505`、`HUB RCG=#0x603`、`GMU_CHIPID=0x08020100`、`a840_gbif=0x00071e20`、`1 MiB` arena (`#0x100000`) 与 `cmd-db=0x81c60000` (`#-0x7e3a0000`)。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **授权与实机结果（2026-12-07 21:36–21:45，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 电池充电修复全通 + GMU Cortex-M3 首次跑起来并精准抓出 1-bit `IOMMU_PRIV` 故障！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.473 s`），运行 `538.9 s` 后安全返回 Android `_a`（boot ID `23849d00-4f08-4761-9a0d-97d7d334d53f`，FIEMAP 668 行完好）。
  - 持久日志：`seq=4485`、`total=411,855` bytes，`after.bin` SHA-256 `e048d972bcf536c0f535014e035127b8ae58051b893799ac19e3e8402ba9e39a`，见 [`2f7dcd7b/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-2f7dcd7b-x0f9mw7r/after.txt)。
  - **实机验证总览：**
    1. **电池充电状态 3 s 响应 + 防高载掉充 — 100% 实机修复（用户确认「充点修好了」）！**
       - 插 PC 线高负载净电流 `-73 mA` / `-947 mA` / `-2320 mA` 时均保持 `ext=1 chg=1` 不掉充；拔线/插线时 `[PUBATT]` / `[PUBATT-IO]` 在 3 秒内即时翻转（`L9788`–`L10379` 实证多次插拔切换）。
    2. **Adreno 840v2 GPU — 4 项新硬件里程碑全通，GMU Cortex-M3 首次执行代码，精准锁定唯一 1-bit 页表权限故障：**
       - `L320`: **`[PUGPU] rcg bcr=0x0 gmu=0/100000->0/505(ok=1) hub=0/100000->0/603(ok=1)`**（GMU 200 MHz + HUB 150 MHz RCG 双锁通）。
       - `L322`: **`[PUGPU] scm gpu_init_regs rc=0 a1=0x0 fuse_after=0x7 slice_after=0x7`**（全部 3 个 GPU Slice 解锁）。
       - `L325`: **`[PUGPU] gmu-smmu S1 ok slot=0 cb=20 actlr=0x32b cbar=0x1f300 fsr=0x400 ttbr0=0x5000008ce8cd000`**（`ACTLR=0x32b` 生效）。
       - `L328`: **`[PUGPU] GMU cb=20 boot=0 init=0x0 hfi=0x0 dtcm=0x1141516 rst=0 aon=5888dec8->58bcba36 pwr=0x3`**（19.2 MHz Always-On 计数器实时推进 `+3.40M` 周期；**`dtcm=0x1141516` 证实 Cortex-M3 首次真正跑起 `Reset_Handler`**！）。
       - `L329`: **`[PUGPU] GMU irq ao=0x0 g2h=0x0 gfsr=0x0 fsr=0x408 far=0x4000 log=0/0`** — **一针见血定位唯一根因**：`fsr=0x408` 的 bit 3 (`0x8`) 为 ARMv8 SMMU **Permission Fault (`PF`)**，地址正是 `ICACHE` 入口 `0x4000`！ARMv8 架构规定 Stage-1 页表若 `AP[2:1]=01`（EL0 可写，`0x0f43`）则**硬件强制 `PXN=1`**，阻止特权态（EL1）取指；主线 `a6xx_gmu.c` L1581 对 `icache` 明确使用 `MSM_BO_MAP_PRIV`（`AP[2:1]=00`，即 `0x0f03`）。
    3. **USB 补充观测**：`L313`/`L330` 显示 `ep=3b`（EP0/1/3/4/5 全启用，证实 Windows 实际已下发 `SET_CONFIGURATION(1)`），暂置 GPU 之后再看。

## 2026-12-07 `a93768cc` Batch 4D 离线候选（Adreno 840v2 1-bit `IOMMU_PRIV` 修复冲刺 GMU+HFI+GX，仅离线未上机）

- **唯一精准修改（[`pudding_gpu.c`](../scripts/pudding_gpu.c)，纯 LF `CR=0`）：**
  - 将 `PG_SMMU_LEAF_RWX` 从 `0x0000000000000f43ULL`（`AP=01` 强制 `PXN=1`）修正为 **`0x0000000000000f03ULL`**（`AP=00` = `EL1 RWX` / `IOMMU_PRIV`，精确对齐主线 `a6xx_gmu.c` L1581），解除 `FAR=0x4000` 的 `FSR=0x408 (PF)`；
  - 去掉冷启冗余的 `RSCC_CONTROL_REQ=BIT(1)`（主线冷启 `GMU_STATUS_PDC_SLEEP=0` 不触发唤醒），仅只读打印 `[PUGPU] rscc cold ack=... busy=...`，并加固 `pg_arc_index` 负值兜底。
- **离线构建、反汇编与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-a93768cc-ca_idztu/`](../../device-dump/pudding-display-gop-aks-var-overlay-a93768cc-ca_idztu/)
  - Tag：`a93768ccefd64831b5528fb735cba91f`
  - 镜像：`pudding-display-gop-aks-var-overlay-a93768cc.img`（`12,406,784` bytes），SHA-256 `5e0a81de54cc48a1dd2e8fd3a344ac86026b54c743e13476dfc00088f1adb353`
  - Prelinked kernel SHA-256：`da46b7a0a5d15ffad446263739b6107a2331d8b270f2987c8b7bc9a42380a5fd`（Native link SHA-256：`d68a4cfc679e7e9e0d600de57418b80f825167622a2893b5415e13d9c16245df`）
  - 反汇编验证：`pudding_gpu.o` 实证 `mov w9, #0xf03`（`IOMMU_PRIV` RWX）与 `mov x10, #0xf43`（数据 RW）及 `[PUGPU] rscc cold ack=`；Runner 离线预检返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-07 21:57–22:09，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 历史性里程碑：Adreno 840v2 GPU GMU + HFI + GX 供电 + RBBM 首次在 XNU / iPadOS 上 100% 零报错全通点亮！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`，`0.467 s`），无刷写、无切槽、无 GPT 修改。运行 `746.2 s` 后安全返回 Android `_a`（boot ID `50b42ccc-12e2-411c-bb33-587c84715915`，FIEMAP 668 行完好）。
  - 持久日志：`seq=3301`、`total=321,894` bytes，`after.bin` SHA-256 `c0278986d840cc062deec1d87942c62a5f4851046c0384c0f948a0d0b13e9a8c`，见 [`a93768cc/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-a93768cc-ca_idztu/after.txt)。
  - **Adreno 840v2 GPU 实机全链路点亮实证（`L318`–`L333`，连续 16 行零错误）：**
    - **GMU 5.2 ms 冷启通过 + HFI 就绪 + 零 SMMU 缺页**：
      - `L328`: **`[PUGPU] GMU cb=20 boot=1 init=0x100 hfi=0x1 dtcm=0xa0b0c10 rst=0 aon=24ed46d3->24eecc51 pwr=0x3`**
      - `L329`: **`[PUGPU] GMU irq ao=0x0 g2h=0x0 gfsr=0x0 fsr=0x400 far=0x1373ea1e6a6d2 log=21/24ee5ece`**（GMU 固件实时写入日志环，零缺页！）
    - **实机 AOP `cmd-db@0x81c60000` 解析全通**：
      - `L330`: **`[PUGPU] cmd-db ok arc=20/18/13/13/0 bcm=SH0:50004 MC0:50000 ACV:50068 CN0:50030`**（`gfx.lvl=20`/`gmxc.lvl=18`/`mx.lvl=13`/`cx.lvl=13` 及全部 4 路 BCM 实机读出！）
    - **全部 5 条 A8xx HFI 建链与调频指令 `rc=0 (err=0)` 一次通过**：
      - `L331`: **`[PUGPU] HFI perf=0(0) bw=0(0) cfw=0(0) start=0(0) vote=0(0)`**
    - **`GMU_OOB_GPU_SET` 成功拉起 Adreno 840v2 GX 硬件供电域与时钟**：
      - `L332`: **`[PUGPU] OOB_GPU_SET ack=1 g2h=0x80000000 pwr_clk=0x0 gfx_pwr=0x24 gx_gdsc=0xf8223800 slice=0x7 gx_on=1`**（`GMU_PWR_CLK_STATUS 0x3→0x0`、`CX_MISC_GFX_PWR_CLK_STATUS 0xdb→0x24`、`GX_CLKCTL 0x0→0xf8223800` `PWR_ON=1`，3 个 Slice `0x7` 全开！）
    - **GX 核心 MMIO `0x03d00000` 实读 `A8XX_RBBM_STATUS` 通过（零 SError / 零挂死）**：
      - `L333`: **`[PUGPU] Adreno840v2 GX LIVE!! rbbm=0x1 int0=0x0 sqe=0x0 gbif_hlt=0x0 slice=0x7`**
  - **其余子系统零退化**：128 KiB UFS (`fast128k verified`)、RTC 对时 (`21:57:13`)、电池 3 s 插拔切换 (`ext=1→0`)、触控/按键/8 核 SMP/SCMI、`SpringBoard`/`backboardd` 0 崩溃（`[PUEXIT-DESC]: 0`）全稳。
- **下一步（Phase 3B — GPU 命令处理器 SQE/AQE 微码执行与 PM4 实算验证）：**
  1. 在 `kgsl-smmu@0x03da0000` 为 GPU 用户/内核流 `SID 0x00`（`gfx3d_user`）安装 Stage-1 页表，加载实机已提取的 **`gen80200_sqe.fw`（121,172 B）** 与 **`gen80200_aqe.fw`（25,880 B）**，初始化 A8xx CP Ringbuffer 0 并提交首个 **PM4 `CP_MEM_WRITE` 硬件围栏自测**（确认 GPU 着色器/命令处理器真正执行指令写回内存）；
  2. 随后对接 `GopFramebuffer` GPU 硬件搬运/合成加速与 `AdrenoMetal`；USB CDC Windows 串口代码 43 可按用户需求在 GPU 间隙排查（已知 `ep=3b` 已过 `SET_CONFIGURATION(1)`）。

## 2026-12-08 `6cc1e142` Batch 4E 离线候选（Step 1：移植 `data-a-live` Adreno 840v2 Levels 1–15 内核引擎 + `ArmSmmu4K` + `NativeAdreno` ABI v1 UserClient + `sheng-vsync=60`，仅离线未上机）

- **背景与硬件对齐核对：**
  - 对照本地 `data-a-live`（commit `db88a20`，同 SoC SM8850 / 同 Adreno 840v2 `0x44050a01`）与小米 17 `device-dump/live.dts`，确认全部物理基址与频率/带宽表逐位一致（`GCC 0x00100000`、`GPUCC 0x03d90000`、`KGSL-SMMU 0x03da0000`、`GPU 0x03d00000`、`GMU 0x03d37000`、`cmd-db 0x81c60000`、`gpu_microcode_region 0x9959a000 (0x2000)`、12 档 DDR 带宽表 `0..20832031 KBps`、speed-bin `0xfc` 18 档 GPU OPP `160..1200 MHz`）。
- **核心代码改动（全部纯 LF `CR=0`）：**
  1. **Vendor `ArmSmmu4K` 与 128-IB `NativeAdrenoABI.h`（[`UniXNU-pudding/scripts/vendor/adreno/`](../scripts/vendor/adreno/)，14 个 MIT 文件）**：引入 `ArmSmmu4K*.c/.h` 与 `NativeAdrenoABI.h`（支持 128 IB 提交、`BoImport`、`BoCpuMap`、36-bit GPU VA）。
  2. **嵌入小米 17 实机 CP 微码（[`pudding_adreno840_cp_fw.h`](../scripts/pudding_adreno840_cp_fw.h)）**：内嵌已校验 `gen80200_sqe.fw`（`121,172` B，SHA-256 `1f1c7bae...`）与 `gen80200_aqe.fw`（`25,880` B，SHA-256 `ed7916ca...`）。
  3. **升级 [`pudding_gpu.c`](../scripts/pudding_gpu.c) 至完整的 Levels 1–15 引擎**：
     - 保留 `a93768cc` 已验证的 `GPUCC` 防御性时钟使能与 GMU 200 MHz (`0x505`) / HUB 150 MHz (`0x603`) RCG 锁频；
     - 新增 `gpu_contig()` 16 KiB `round_page()` 对齐修复（适配 21H461 arm64 `PAGE_SIZE=16384`，防止 `debug 0x7000` / `scratch 0x1000` / `ib 0x1000` 分配失败）；
     - 完整集成：序列化 SMC（含 `SCM_WAITQ_SLEEP` 重试）、`kgsl-smmu` CB0 36-bit GPU 上下文（15 × 4 GiB 客户端窗口）、`SQE` 加载与 `CP_THREAD_CONTROL=0x08000000` / `CP_ME_INIT` / `CP_MEM_WRITE`（Level 10）、内置 ELF32 TrustZone PAS 13 ZAP 加载器（Level 11，当前 `gen80200_zap.mbn` 尚未提取故自动优雅跳过并继续安全态自检）、`CP_INDIRECT_BUFFER`（Level 12）、启动 `launchd` 前预留连续显存池（默认 `512 MiB`，支持 `pudding_gpu_pool_mb` 覆盖并可自动折半至 `16 MiB`）+ BR/BOTH 帧封装提交与 Ring Timestamp 围栏（Level 13）、用户引擎内核自测 `0x14141414`（Level 14）、`a8xx_hw_init` 全量寄存器/UBWC 6.0/非上下文表/CP 保护表 + GPU 动态调频 DCVS 线程（Level 15，空闲日志限流保护 1 MiB 日志环）。
  4. **新增 [`pudding_adreno_uc.cpp`](../scripts/pudding_adreno_uc.cpp) 并接入 [`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp)**：
     - 发布 `PandoraAdrenoGpu`（服务名 `"NativeAdrenoGpu"`）与 `AGXDeviceUserClient`（open type `0x4147`、`'NTNL'` 隧道、全部 17 个 NativeAdreno ABI v1 方法）；
     - 刻意不在 Step 1 定义 `IOAcceleratorES` / `AGXAccelerator`，避免与 21H461 预链接 `com.apple.iokit.IOGPUFamily` 冲突（留待 Step 2 接入真 21H461 `IOAcceleratorES` 子类 + Turnip + `NativeAdrenoMetal.bundle`）。
  5. **开启 60 Hz VSync（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）**：`DISPLAY_ARGS` 加入 `sheng-vsync=60`（`kernel_args` 总长 `640 / 1024` 字节），为 `NativeLegacyDisplay` 提供稳定 60 Hz 垂直同步节拍以缓解 UI 卡顿。
- **离线构建、符号/启动节审计与门禁产物（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-6cc1e142-cvk7appu/`](../../device-dump/pudding-display-gop-aks-var-overlay-6cc1e142-cvk7appu/)
  - Tag：`6cc1e142c1134321a4949910fed0b541`
  - 镜像：`pudding-display-gop-aks-var-overlay-6cc1e142.img`（`12,517,376` bytes），SHA-256 `73ba065a033551188ce21cf2918596e7909f0029829a1300b5bb3c378abeb534`
  - Prelinked kernel SHA-256：`b9cd81a59a88e0515084a05e5de0b22907facbc1752c4e493e59bc9bc601cee6`（Native link SHA-256：`720bab49c5dc7bfe2e505f85ab0f0ae9b0b1790cbc1199c61e31ee37cd2043e2`）
  - 深度符号与二进制审计全过：17 个关键 GPU/SMMU/UserClient 符号全部链接，0 个 `IOAcceleratorES`/`AGXAccelerator` 冲突，`__DATA_CONST,__mod_init_func`（101 项）确认包含 `__GLOBAL__sub_I_pudding_adreno_uc.cpp` 与 `__GLOBAL__sub_I_pudding_power_services.cpp`，`__BOOTDATA,__init_entry_set` 确认包含 `gpu_lck_grp`/`pg_scm_grp`/`gpu_lock`/`pg_scm_lock` 全部 4 个启动锁表项，反汇编确认 `_pudding_power_services_probe` 依次调用 `_pudding_usb_init` → `_pudding_gpu_init` → `_pudding_adreno_uc_probe`。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**；**未执行任何 `adb`/`fastboot` 命令，`device_started=false`，`runtime_qualified=false`**。
- **下一步：**
  1. 待用户回复“启动”后，通过 runner 执行唯一一次 RAM-only `fastboot boot` 实机验证 `6cc1e142`（Levels 1–15 实算自检、`512 MiB` 显存池、`PandoraAdrenoGpu` 注册及 `sheng-vsync=60` 流畅度）；
  2. 后续 Step 2：提取小米 17 `/odm/firmware/gen80200_zap.mbn`（8 KiB，启用 Level 11 非安全态）、在 WSL 构建 Mesa Turnip（Gen8.2.1）+ `metal2vulkan` + `NativeAdrenoMetal.bundle`（面向 21H461），并对接 21H461 `IOGPUFamily` `IOAcceleratorES` 实现真硬件 GPU 加速。

## 2026-12-08 ZAP 固件候选：已启动、待验收

- 单变量修复：只把 `gen80200_zap.mbn` 接入 GPU 固件查询/内嵌头文件，增加 PAS `init_image`、`mem_setup`、`auth_and_reset` 返回值日志；不更改 PM4 命令流和其他驱动。
- 只读从手机 `/odm/firmware/gen80200_zap.mbn` 提取，12,288 B（不是旧笔记估计的 8 KiB），本机与手机 SHA-256 一致：`de4cd87e909d4727c5f214774e53662f5d2448ff160851501042827a5eb6b890`。ELF32 加载段页对齐后占 4 KiB，适配既有 8 KiB 保留区。
- WSL 后台构建：`python3 build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay --skip-setup --phone-ui`。未重编整树、UEFI、BootShim、FD 或 DTB。
- 候选：`device-dump/pudding-display-gop-aks-var-overlay-4aadef7c-2dkfxgvu/`；镜像 `pudding-display-gop-aks-var-overlay-4aadef7c.img`，SHA-256 `7705c68327efc12db5d4c3fb5c43078d14065d7fff37e09c88400867a8df7b1a`；prelinked kernel SHA-256 `d2bc2658fa7bcbceaf41486013d6527716383c0de7e21bcacc2a4b75d269e61c`。
- 验证：System DMG 清单门禁通过（10994/205，missing/type mismatch/unexpected 均为 0）；ZAP 字节在对象与链接内核内均找到；早启动五对象与基线一致；668 extent；显示启动参数不变；runner dry-run **PASS**。
- 实机：Android `_a`、FIEMAP 和冻结对象门禁通过。2026-12-08 17:52:28 +08:00 单次 RAM-only `fastboot boot`，Sending/Booting 均 `OKAY`。runner 正在等待 Android 回来并自动抓取日志。
- 待验收：PAS 三阶段、退出 secure mode、Level 13 fences/目标值、Level 14 自测；尚不能宣称 GPU 渲染或 Metal 加速已通。
- 记录：`device-dump/pudding-display-gop-aks-var-overlay-4aadef7c-2dkfxgvu/gpu-zap-audit.json`、`boot-transcript.txt`、`device-dump/gpu-zap-fix-20261208/`。


## 2026-12-09 启动日志复核 + Gemini GPU Step 2 链接候选（离线，等待“启动”）

- **日志判定：不是内核未启动。** 2026-12-09 的 a04203e7（2026-12-09 22:19:32 +08:00）在 466.6 s 后 Android 返回；GPU Levels 2–14、ZAP PAS 三阶段、secure/non-secure CP_MEM_WRITE、Level 13 framed submit 均有成功日志，SpringBoard 与 backboardd 均执行且没有退出记录。故障边界在用户态合成/屏幕刷新，不是 BootShim、内核启动或 GPU 上电失败。
- **显示与 GPU 负载没有接通：** a04203e7 的 [PUGPU-UC] 只有 PandoraAdrenoGpu registered，没有 client-open；DCVS 连续采样为 busy 0%、222 MHz；[PUDISP-HB]、frame-copy、swap 计数均为 0。对比 2de425a2 的同类日志：曾有 5 个 heartbeat、24 次成功 swap、24 次 frame copy。a04203e7 相对前次的显示退化原因尚未由日志确定；不能把硬件 smoke test 当作 Metal/桌面 GPU 加速已经工作。
- **回退镜像核验：** SHA-256 确为 7705c68327efc12db5d4c3fb5c43078d14065d7fff37e09c88400867a8df7b1a。它于 2026-12-08 17:52:28 通过一次 RAM-only fastboot boot，但 runner 到 2026-12-08 18:37:30 超时，未等到 Android 返回；boot-issued-once.txt 已存在。因此它不是已证明可启动的良好点，且按 runner 的一次性门禁不能再次启动。本轮没有回退或重跑。
- **按 data-a-live/Gemini 的路线推进：** 推荐路线是 Metal → metal2vulkan → Turnip → Adreno，而不是模拟 Apple AGX GPU。已在 build_pudding_display_objects.py 增加基线限定的 IOAcceleratorES ABI 绑定生成：读取 21H461 frozen kernel 的 IOGPUFamily，要求完整 __TEXT_EXEC SHA-256 d372b021ff816aaf6f2e3ca991d0f88d2322af0e06e6bb739740f5d6d5f23b35，并逐项核对四个原始 ABI 入口的 32-byte SHA 后，才为 object 中实际出现的三个未定义符号生成绝对绑定。未知或变化的导入会构建失败；不改原始 IOGPUFamily 指令。
- **新候选：** pudding-display-gop-aks-var-overlay-7d4f6257-xmx5jhfa/，tag 7d4f6257e06149b58511de24b66fc8e1；prelinked kernel SHA-256 f730522ce941290454f5af8c7a410c7af4075a3d44248637c7d30c28825fc2b5；镜像 pudding-display-gop-aks-var-overlay-7d4f6257.img SHA-256 fe9beafd6ec3b1b0f684aa1fde167b081fd96135ac58668095e4de87e824470a。System DMG gate 10994/205 通过，缺失/类型错误/意外项均为 0；构建器链接与 prelink/offline checks 通过；runner --display --var-overlay --dry-run 返回 DRY-RUN PASS。phone_ui=true，身份参数为 iPhone XS / iPhone11,2。没有查询设备或运行 adb/fastboot。
- **GPU 仍未完成：** pandora_gpu_metal 保持默认关闭；工作树中尚无可发布的 NativeAdrenoMetal.bundle。Linux bundle 脚本要求 iPhoneOS SDK、NativeMetal、Mesa/Turnip、metal2vulkan 与 Rust/LLVM 工具；本机 WSL 检查到 clang 18，但缺少上述 SDK/checkout 与 cargo/rustup、glslc、spirv-val、rcodesign，因此本轮没有伪造或空壳 bundle，也没有宣称 GPU 加速已修复。下一段必须先准备这些精确版本的构建输入，再做离线 bundle 构建/审计；设备测试仍等用户当轮明确说“启动”。

## 2026-12-10 Codex/GPT 推进版本全面审计 + Step 2 GPU Metal 完整离线候选 `640cf11d`（纯离线，未触碰手机）

### 1. 对 Codex/GPT（2026-12-08～12-09：`4aadef7c`、`2de425a2`、`a04203e7`、`7d4f6257`）的逐项审计结论

- **确认通过并保留的实机成果：**
  - 从小米 17 只读提取 `/odm/firmware/gen80200_zap.mbn`（`12,288` B，SHA-256 `de4cd87e909d4727c5f214774e53662f5d2448ff160851501042827a5eb6b890`）并内嵌至 [`pudding_adreno840_zap_fw.h`](../scripts/pudding_adreno840_zap_fw.h)，[`pudding_gpu.c`](../scripts/pudding_gpu.c) 仅做 +10 行极简接入。
  - **实机证实 Adreno 840v2 内核 Levels 1–15 全通**（`4aadef7c`、`2de425a2`、`a04203e7` 三次实机日志均证实）：ZAP PAS 13 `init_image=0, mem_setup=0, auth_and_reset=0` 退出安全态、`level 12 (indirect buffer)`、`level 13 (pool, framed submit)`、`level 15 (a8xx_hw_init)`（GMEM `0x4000000`、UBWC 6.0、`slice mask 7`、`chip id 44050a31`）、`level 14 (user interface, zap=1, hw_init=1) done`（`word 14141414`）、DCVS（`160..1200 MHz`）全部通过。
  - [`OriginalAcceleratorABI.h`](../scripts/vendor/adreno/OriginalAcceleratorABI.h) 及 `build_original_accelerator_bindings()` 对 21H461 预链接 `com.apple.iokit.IOGPUFamily` 的 `__TEXT_EXEC` SHA-256 + 4 入口 SHA-256 校验框架有效，已保留并增强。
- **审计发现的 4 处严重失误与误判：**
  1. **【致命早启动 Panic 缺陷 — 严禁启动 `7d4f6257`】** GPT 将 `class AGXAccelerator : public IOAcceleratorES` 与 `OSDefineMetaClassAndStructors(AGXAccelerator, IOAcceleratorES)` 直接写入 [`pudding_adreno_uc.cpp`](../scripts/pudding_adreno_uc.cpp) 并按普通对象编译，导致 `__GLOBAL__sub_I_pudding_adreno_uc.cpp` 留在 `__DATA_CONST,__mod_init_func` slot 96（`0xfffffff007a7e1dc`），且全内核**从未调用** `OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily")`。即便默认 `pandora_gpu_metal=0`，早启动 `IOStartIOKit()` 也会在 `IOGPUFamily` 加载前对未构造的 `IOAcceleratorES::gMetaClass`（`0xfffffff006aeb688`）调用 `OSMetaClass` 构造函数，必发早启动 Kernel Panic。且 GPT 未校验 `AGXAccelerator` 的 168 槽 vtable。
  2. **【漏读 `4aadef7c` 实机日志的误判】** 上文 GPT 声称 `4aadef7c`（SHA-256 `7705c683...`）“不是已证明可启动的良好点”，实属漏看已抓回的 [`device-dump/gpu-zap-fix-20261208/kernel_log.txt`](../../device-dump/gpu-zap-fix-20261208/kernel_log.txt)（8,877 行）：该日志明确记录 `4aadef7c`（含 `--phone-ui`）完整过 Levels 1–15、`PUDISP swap ok=1..4`、`[PUDISP] scanout released`、`[PUDISP-HB] n=2 swaps=12 ok=12 rej=0 copies=12 ret=12`、0 崩溃正常进桌面。
  3. **【无效重复构建与误读】** `2de425a2` 丢失了 `--phone-ui`（仍成功进桌面 `swaps=24 ok=24`），`a04203e7` 与 `4aadef7c` 源码完全一致，仅遭遇偶发早启动 IPI 风暴（约 481 万次 IPI 导致 `backboardd` C3 卡在 `calls=0`），并非代码退化。
  4. **【Step 2 过早放弃且遗漏已有资产】** GPT 仅执行 `which cargo`/`which glslc` 即停止，未发现：(a) `SILICIUM_UEFI.fd` 内置 `DarwinBoot.efi` **已自带 `kernel.macho.gpuaddon` (`NGPUADD2`) 与 256 MiB 窗口**；(b) 现有内核已内置 `native_bindfs_boot_mount`（`BINDM_FORCE_ROOT`）与 `IOUserClient` **`NativeSandboxGrantProcess` 沙盒白名单**及 `XNU_NATIVE_CS_HASH_CACHE=1`；(c) 64 MiB FAT 仍有 `14.66 MiB` 空闲空间；(d) `ShueiTsuki/data-a-live` `turnip-ci`（`d8f5d51d`）已提供 4 KiB 签名、`sdk=17.5.0`、兼容 21H461 `536 B _MTLDevice` 的 Adreno 840v2 `libvulkan_freedreno.dylib` + `NativeAdrenoMetal`（zlib-9 总计仅 `11.68 MiB`）。

### 2. 本轮修复与 Step 2 GPU Metal 全链路离线落地（`640cf11d`）

- **彻底修复早启动 Panic 并加装永久构建门禁：**
  - 新建 [`pudding_adreno_accel.cpp`](../scripts/pudding_adreno_accel.cpp)，将 `AGXAccelerator : public IOAcceleratorES` 剥离并经 `compile_late()` 移出 `__mod_init_func`；仅在 `pandora_gpu_metal=1`/`pudding_gpu_metal=1` 时于 `pudding_adreno_uc_probe()` 内严格按序执行 `OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily")` → 核验 `IOAcceleratorES::gMetaClass`（size `136`）→ `OSMetaClass::preModLoad` → `__GLOBAL__sub_I_pudding_adreno_accel.cpp` → `postModLoad` → 挂载 `AGXAccelerator`（发布 `MetalPluginName="NativeAdrenoMetal"`、`MetalPluginClassName="NativeAdrenoMetalDevice"` 及 `NativeSandboxGrantProcess="backboardd,SpringBoard,PosterBoard,iconservicesagent,WidgetRenderer_Default"`）。
  - 在 [`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py) 与 [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) 增加强门禁：校验 `pudding_adreno_uc.o` 含 0 个 `IOAcceleratorES` 导入、`pudding_adreno_accel.o` 含 0 个 `__mod_init_func`、精确 168 槽 `__ZTV14AGXAccelerator`（仅 `[0, 1, 7, 86, 140]` 覆盖，其余 163 槽逐槽匹配 21H461 `IOService`），并反汇编核验链接后内核 `__mod_init_func` 不含 `AGXAccelerator` 初始化器且 `IOGPUFamily` 加载先于其调用。
  - 在 [`pudding_adreno_uc.cpp`](../scripts/pudding_adreno_uc.cpp) 新增 `[PUGPU-MARK]`（`0x4147xxxx` 插件进度打点日志）、`[PUGPU-META]`（插件遥测文本日志）及 `pudding_gpu_addon_memory()`（读取 `/chosen/memory-map/GpuAddon`）。
- **RAM-only GPU 插件解包、Union 挂载与 Owner TrustCache 打包（零改动 `iosroot.img` / UEFI / 分区）：**
  - 已下载并校验 `turnip-ci`（`d8f5d51d` run 57）至 [`device-dump/adreno840-userland/`](../../device-dump/adreno840-userland/)：`libvulkan_freedreno.dylib`（`17,193,744` B，4K SHA-256 CDHash `f7de08e68b7f7b55fc9dd960172143ab82c97525`）、`NativeAdrenoMetal`（`22,274,752` B，4K SHA-256 CDHash `f8baff7f93911878f8753bb908fe840c91d45dcc`）、`NativeAdrenoMetal.Info.plist`（`622` B）。
  - 在 [`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c) 新增 `var_overlay_prepare_gpu_addon()`（仅在 `sheng-gpu-addon=1` 时启用）：写入 `com.apple.backboardd.plist`（关闭 10-bit `CAEnableDeepFramebuffer` 与两种帧缓冲压缩以匹配 `NativeLegacyDisplay` 8-bit BGRA）、以 256 KiB 流式 zlib 解压 `NGPUADD2` 至 `/private/var/ngpu/`（避免大块 `kalloc`）、经 `bindfs` `MNT_RDONLY | MNT_UNION`（`native_bindfs_boot_mount=1` 启用 `BINDM_FORCE_ROOT`）挂载 `/private/var/ngpu/addons` 到 `/System/Library/Extensions` 并双向验证 `AGXMetalA10.bundle`（下层密封系统）与 `NativeAdrenoMetal.bundle`（上层插件）均可见；任何错误优雅回退软件渲染，绝不触发 panic。
  - 在 [`audit_pudding_logram_packaging.py`](../../device-dump/audit_pudding_logram_packaging.py)、[`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) 与 [`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py) 新增 `--gpu-metal` 打包链路：生成 `kernel.macho.gpuaddon`（`12,243,272` B，含 `NativeAdrenoMetal.publish` 优先加速 `backboardd` `CARenderServer`）、向 `kernel.macho.adt` 注入 `/chosen/memory-map/GpuAddon`（16 字节零占位）、向 `kernel.macho.trustcache` 前置 1 个 Owner 模块（2 个升序 4K CDHash，2 个原版 Apple 模块逐字节不变并通过 `ValidTrustCaches` 校验）、向 `unixnu.toml` 追加 `pandora_gpu_metal=1 sheng-gpu-addon=1`（`kernel_args` 总长 `678 / 1024` B）。
- **离线构建、深度二进制审计与门禁结果（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-640cf11d-zpexboo9/`](../../device-dump/pudding-display-gop-aks-var-overlay-640cf11d-zpexboo9/)
  - Tag：`640cf11d1bc244a89ef6d19c8eb6a71c`
  - 镜像：`pudding-display-gop-aks-var-overlay-640cf11d.img`（`23,810,048` B），SHA-256 `4bf005c1cdb7649c45f6c90a116b0ce61a7d3fc615475439bf301a8eb9d0188e`
  - Prelinked kernel SHA-256：`3ced547c944c2baf6b1af7a57157457fe8ae54111b81824bf48d6d01cc42bc82`（Native link SHA-256：`4d143b808d21c35f83e4c49785049a075783c530cc6580c8c2a6f3f9b1e739e8`）
  - `kernel.macho.gpuaddon` SHA-256：`9fca3f20c98046b034c511f218fabc772e24933caf136f9ab2c9703b95876508`（`12,243,272` B）
  - `kernel.macho.trustcache` SHA-256：`c9014b85bc25c3a51f7f50aca53fd0139bd902daa6d149b119a94186e249eb80`（3 模块，原版 2 模块未动）
  - `kernel.macho.adt` SHA-256：`1e2b3f1e76665770191c6e94ad3d007e98ca6e25a60db2e376e8ef0738f72ae0`（`iPhone11,2 @3x` + `/chosen/memory-map/GpuAddon`）
  - 深度审计全过：`__DATA_CONST,__mod_init_func`（101 项）确认包含 `uc_init`、**不含** `accel_init`；`_pudding_adreno_accel_probe` 严格先调 `_OSKextLoadKextWithIdentifier` 再调 `__GLOBAL__sub_I_pudding_adreno_accel.cpp`；`NativeSandboxGrantProcess` 与全部 11 项关键字符串核验通过。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-10 21:27:08–21:32:36，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — Step 2 硬件 GPU Metal 首测告捷！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending`/`Booting` 均 `OKAY`），无刷写、无切槽、无 GPT 修改；`327.9 s` 后安全返回 Android `_a`（FIEMAP 668 行校验通过）。
  - 持久日志：`seq=3765`、`total=379,215` bytes（`9,689` 行完整无回绕），`after.txt` SHA-256 `ad0a1d0a...`，见 [`640cf11d/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-640cf11d-zpexboo9/after.txt)。
  - **实机验证突破（Adreno 840v2 Metal 硬件渲染实时点亮）：**
    1. **21H461 `IOGPUFamily` + 延迟挂载 `AGXAccelerator` 一次无 Panic 通过**：`L182 [PUGPU-UC] IOGPUFamily load rc=0x0`、`L183 [PUGPU-UC] AGXAccelerator (21H461 IOAcceleratorES) registered`。
    2. **RAM-only GPU 插件解包与 Union 挂载一次通过**：`L891–L906` `PUGPUADDON bbpref rc=0`、`unpack rc=0`（4 文件 `39,469,120` B）、`mount rc=0`、`rc=0`，`NativeAdrenoMetal.bundle` 成功 union-mount 到 `/System/Library/Extensions`。
    3. **`backboardd` (`CARenderServer`) 真实打开 Adreno 840v2 Metal 设备并实算合成**：`L7094–L7115` 打点 `0x6800 → 0x6801 → 0x6a3b → client 0 opened by backboardd through AGXAccelerator → 0x6814 (Library/Caches/com.apple.backboardd/m2v) → 0x6802 → 0x6803`；解码桥接遥测 `S c0/0 d0 p24 x7 R6 D0 F0 M18k C0 B2`、`T pipeline n=24 total=561ms max=56ms`、`T library n=4 total=11ms max=3ms`；全程分配 `251` BO、导入 `72` IOSurface、映射 `323` BO、提交 `23` 次 GPU 作业、完成 `26` 个围栏，DCVS 最高升频 `1200 MHz`，**0 GPU Fault、0 Hang、0 `backboardd` 崩溃、0 swap 拒绝**。
    4. **用户目视确认画面出现真实毛玻璃特效（Frosted Glass）**，同时反馈「屏幕刷新率还是低的离谱，好几秒刷新一帧」。

## 2026-12-10 ~5 秒/帧刷新瓶颈根因定位 + `68299e6f` Write-Combine 120 Hz 显示提速离线候选（纯离线，未触碰手机）

- **对 `640cf11d`（及对比 `4aadef7c`、`2de425a2`）实机日志的帧率瓶颈审计：**
  1. **GPU 渲染本身极快、并非瓶颈**：24 条 Metal→Vulkan 管线总编译仅 `561 ms`（单条最大 `56 ms`），运行期 GPU `DCVS: busy 0%`（`97–98%` 时间处于 222 MHz 空闲待命）；且开启 Metal 前（`4aadef7c` `swaps=12/60s`、`2de425a2` `swaps=24/150s`）与开启 Metal 后（`640cf11d` `swaps=17/120s`）均锁定在约 **5 秒/帧（~0.2 FPS）**。
  2. **第一核心根因（实机铁证）：`NativeLegacyDisplay::kickOnce()` 单帧搬运耗时数秒并长时间锁死 `IOMobileFramebuffer` `IOWorkLoop`**：
     - `640cf11d` `L8510`（`t=130.1s`）GPU 提交完成进入 `SwapEnd`/`kickOnce()`，约 2 秒后 `L8533` 心跳捕获 `swaps=7 ok=7 copies=6 ret=6` 且 `sel 4: 7/0/0, sel 5: 6/0/0`；`L8859` 再次捕获 `swaps=13 copies=12`；`L8146→L8154→L8155` 显示 `PosterBoard` 连 `IOMobileFramebuffer::newUserClient` 都被阻塞至 `PUDISP frame copied` 释放 gate 后才得以放行（与 Metal 前 `2de425a2` `L7601..L7792` 连续四次捕获 `sel 4: 3, sel 5: 2` 完全一致）。
     - 代码定位两处直接祸首：(a) `NativeLegacyDisplay::startHardware()` 以 **`kIOMapInhibitCache`**（ARM64 **`Device-nGnRnE`**，非合并、无提前写确认）映射 `1220×2656×4 = 12,961,280` B GOP 显存（`0xFC800000`），每帧 `1,620,160` 次 8 字节标量存储逐次穿透 SM8850 总线（而同机 `pudding_fbcon` 早已用 `ml_io_map_wcomb` `VM_WIMG_WCOMB` 映射 `0xFC800000`，且 `data-a-live` 同芯片同面板实测 Write-Combine `memcpy` 仅需 **`2.4 ms/帧`**）；(b) `scanBudget = 32` 导致前 32 帧每帧额外做两次逐字节全屏扫描（`25.92 MiB/帧`，结果从未写入日志）。
  3. **第二根因（刷新率上限）**：原 `DISPLAY_ARGS` 为 `sheng-vsync=60`，未满足 `NativeLegacyDisplay::registerService()` 的 `hz > 60` 条件，从未发布 `IOMFBDisplayRefresh`（CoreAnimation 仅按默认 60 Hz 节拍）。
  4. **次要背景噪音（未变动身份以保留用户已选手机 UI）**：`--phone-ui` 在 iPadOS 21H461 根上仍触发 `CollectionsPoster`/`PosterBoard` 缺 `Collections.plist` 循环重启（6 核持续 `50–67%` 忙、温度峰值触发 `thermal hotplug mask=0x80`），后续可按需单独治理。
- **本轮离线外科优化（`68299e6f`，全部纯 LF `CR=0`，严格离线未触碰手机）：**
  1. **GOP 显存切换 `kIOMapWriteCombineCache` (`VM_WIMG_WCOMB`) + 高速 `memcpy` + 关闭无用扫描（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）**：将 `NativeLegacyDisplay::startHardware()` 映射标志从 `kIOMapInhibitCache` 改为 `kIOMapWriteCombineCache`（与 `pudding_fbcon` 对 `0xFC800000` 的 `VM_WIMG_WCOMB` 属性完全统一，顺带消除 ARM64 内存属性别名不一致）；`scanBudget` 置 `0`；全亮度帧改用 `pudding_copy_wcomb()`（XNU `memcpy` + `dsb sy`），调光帧升级为非 `volatile` 64-bit 双像素聚合写 `pudding_copy_dimmed()`。
  2. **开启 120 Hz 固定刷新率发布（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）**：`DISPLAY_ARGS` 将 `sheng-vsync=60` 升级为 `sheng-vsync=120 sheng-vsync-fixed=1`（`kernel_args` 总长 `699 / 1024` B），通过已验证的 21H461 `native_legacy_set_refresh_properties`（`0xfffffff00579ebb8`）向 CoreAnimation 发布 120 Hz `IOMFBDisplayRefresh`。
  3. **微秒级拷屏耗时与逐帧间隔遥测（[`pudding_legacy_display_probe.cpp`](../scripts/pudding_legacy_display_probe.cpp)）**：`[PUDISP-HB]` 改为每 15 s 输出并新增 `copy_us=last/mean/max` 与 `vsync=hz/sent/prop`，同时在 `dumpClientsNow()` 输出 `[PUDISP-TIMELINE]` 逐帧毫秒间隔。
  4. **高帧率日志限流防溢环（[`pudding_gpu.c`](../scripts/pudding_gpu.c)）**：GPU 就绪后对正常 `WPTR written` 与 `HFI response` 保留前 32 条日志后自动静默（启动期及全部错误/重试恒常输出），避免 60–120 FPS 下每秒上百行刷爆 1 MiB 持久日志环。
- **离线构建、反汇编与门禁结果（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-68299e6f-ctuzxjtu/`](../../device-dump/pudding-display-gop-aks-var-overlay-68299e6f-ctuzxjtu/)
  - Tag：`68299e6fe66440539c06c2064960a3c3`
  - 镜像：`pudding-display-gop-aks-var-overlay-68299e6f.img`（`23,810,048` B），SHA-256 `370c25f472640ee35dbcae91f1fe1f8f3c150e54cc69495899c0e2b55ba5dbae`
  - Prelinked kernel SHA-256：`46541e7672ca9dfa6fdcd457648b75cdb7f0cb0c9b936af710e33eabd057fcac`（Native link SHA-256：`983643fc3242b5e179a0c5933c5293f4f180b268651cc5db84d2b173a45fdc44`）
  - 反汇编实证：`NativeLegacyDisplay::startHardware()` 向 `mapDeviceMemoryWithIndex` 传入 **`mov w2, #0x400`**（`kIOMapWriteCombineCache`）；`kickSwapQueue()` 调用 `_pudding_copy_wcomb` / `_pudding_copy_dimmed`；预链接内核确认包含 `copy_us=%llu/%llu/%llu`、`[PUDISP-TIMELINE]`、`NativeAdrenoMetalDevice`、`NativeSandboxGrantProcess`；`AGXAccelerator` 168 槽 vtable 与 0 `__mod_init_func` 门禁全过。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-10 22:15:42–22:20:33，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 实机抓出两个确凿根因！）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending 'boot.img' (23252 KB) OKAY [0.602s]` / `Booting OKAY [0.147s]`），无刷写、无切槽、无 GPT 修改；`291.5 s` 后安全返回 Android `_a`（`boot_id=0b90f951-bda4-4db9-b3bd-5154a2ed29f7`，FIEMAP 668 行启动前后均校验通过）。
  - 持久日志：`seq=3595`、`total=374,080` B（`9,551` 行完整无回绕），`after.txt` SHA-256 `0ef7268eeeb375cf8bf117710692f253d350636576d42ed15dc0141968179d4e`，见 [`68299e6f/boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-68299e6f-ctuzxjtu/boot-transcript.txt) 与 [`68299e6f/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-68299e6f-ctuzxjtu/after.txt)。用户肉眼反馈：「一样，没什么变化」。
  - **Step 2 GPU Metal 稳定性继续零故障全过：**
    - `L182 [PUGPU-UC] IOGPUFamily load rc=0x0`、`L183 AGXAccelerator (21H461 IOAcceleratorES) registered`、`L892–L906 PUGPUADDON bbpref/unpack(4 文件 39,469,120 B)/mount rc=0`。
    - `L7120–L7124` `backboardd` 通过 `AGXAccelerator` 打开 `client 0`；解码 `[PUGPU-MARK]` 确认编译 `24` 条管线共 `361 ms`（`max=27 ms`）、`4` 个库 `11 ms`、`17` 个函数 `0 ms`。
    - 最终 `[PUGPU] WATCH`（`L9306–L9307`，`200 s`）：`alloc 347 import 61 map 408 free 32 submit 30 fence 33; mapped 252 of 4096 MiB, pool 198 of 512 MiB`，`ring timestamp 33 (issued 33) rbbm 00000001 cp int 00000000 rptr 3565 wptr 3565; table pages 139 of 2048`；`[PUGPU] DCVS`：`busy 0%`（`222 MHz: 95–98%`、`578 MHz: 1–3%`、`0 failed`）；**0 GPU 挂死、0 运行期 SMMU Fault、0 swap 拒绝、0 拷贝失败、0 `backboardd`/`SpringBoard` 崩溃**；`WPTR`/`HFI` 就绪后限流生效（全程仅 `38`/`37` 条）。
  - **新增显示遥测（`[PUDISP-HB]` & `[PUDISP-TIMELINE]`）实锤两个独立根因：**
    - `L8300..L9517`（8 次 15 s 心跳）：`swaps = 3, 6, 9, 12, 15, 18, 20, 20`（`ok=20, rej=0, copies=20, ret=20, gen=20/20`，`L9396 [PUKEY] power down` 后停在 20）；`copy_us = 95306/99586/116065`（末帧 `95.3 ms` / 均值 **`99.6 ms`** / 最大 `116.1 ms`，`12.96 MiB` 约 `131 MB/s`）；`vsync=120/0/1`（`hz=120`、`vsyncSent=0`、`IOMFBDisplayRefresh` 已发布 `prop=1`）；`bl_logs=0`（`pudding_fb_dim=256`，确认走 `pudding_copy_wcomb`）。
    - `L9207–L9225` `[PUDISP-TIMELINE]`（`W1..W18`）：`W1 t=131.917s (+0ms, done=107ms)`、`W2 t=136.114s (+4196ms, done=97ms)`（35 帧手指滑动 `L8150–L8184` 后）、`W3 t=146.185s (+10071ms, done=99ms)`（Spotlight `L8286` 后），**`W4..W17`（`151.469s..216.203s`）锁相在 `t = 136.114s + 5.000s * k`**（`+5283 / +4647 / +5004 / +5173 / +4887 / +4968 / +5041 / +5031 / +4936 / +5007 / +5034 / +4983 / +5009 / +5007 ms`，16 周期共 `80.089 s`，均值 **`5.0055 s/帧` = `0.200 FPS`**，零累加漂移，连打开 `Preferences` `L8991` 也被锁死在 `5.000 s` 节拍；`W18 t=221.854s +5650ms`）。
    1. **【主瓶颈 — 5.000 秒整周期阻塞（`0.200 FPS`）】**：单帧拷贝仅耗时 `89–110 ms`（占 5 s 周期的 2%）、GPU `busy 0%`、`backboardd`（`C3 pid=55`）在 18 帧 / 90 s 内仅发了 `90` 次 `IOMobileFramebuffer` 调用（说明渲染循环每帧之间**真实休眠了 `4.900 s`**，而非忙等 `sel 6` `kIOReturnBusy` `0xe00002d5`）。历史对照已逐项排除拷贝耗时、GPU Metal（无 Metal 的 `2de425a2` 同为 ~5 s）、`PosterBoard` 崩溃（`2de425a2` `PosterBoard_exits=0` 同为 ~5 s）、`sheng-vsync=120`/`IOMFBDisplayRefresh`（`640cf11d`/`2de425a2` 用 `sheng-vsync=60` 已复现）及 `vsyncSent=0`/`sel 6`（早期 `e572dbba` 在 `Setup.app` 画面下以完全相同的 `IOMFB` selector/错误与 `regs=0` 跑出 `+59 swaps/30s = 2.0 FPS`，`eec46e74` 跑出 `+31 swaps/30s = 1.0 FPS`）。`eec46e74` 到首次出现 5 s 墙的 `a0ad1296` 的全部源码差异仅有 `pudding_var_overlay_mount.c` 引入 `--skip-setup` 直接落到 `SpringBoard` 桌面（以及 `pudding_touch.c` 一条日志辅助函数）。
    2. **【次瓶颈 — XNU `IOMemoryDescriptor.cpp` 静默忽略 `kIOMapWriteCombineCache`（100% 源码实锤）】**：核验 `xnu-work/iokit/Kernel/IOMemoryDescriptor.cpp` 第 `555–564`、`756–765`、`4833–4850`、`4949` 行：`NativeLegacyDisplay::startHardware()` 对 `IODeviceMemory::withRange(0xFC800000, 0xC5C600)`（`_flags` 默认缓存模式 `kIODefaultCache == 0`）调用 `mapDeviceMemoryWithIndex(0, kIOMapWriteCombineCache)` 时，`memoryReferenceCreateOptions()` 会丢弃 `kIOMapWriteCombineCache`（仅保留 `kIOMemoryReferenceWrite`），随后 `memoryReferenceCreate()` 调用 `IODefaultCacheBits(0xFC800000)` 退回 **`VM_WIMG_IO`（`Device-nGnRnE`）** 并交给 `device_pager_setup()`！因此 `0xFC800000` 在 `68299e6f` 上**依然是 `Device-nGnRnE`**（`memcpy` 128-bit `stp` 仅 `131 MB/s` = `99.6 ms`，而非 `data-a-live` 真 Write-Combine 的 `~2.4 ms`）。确切修复：直接用 **`ml_io_map_wcomb(video.v_baseAddr, video.v_rowBytes * video.v_height)`**（`osfmk/arm64/machine_routines.c:1652` → `io_map(..., VM_WIMG_WCOMB, ...)`，绕过 `device_pager`，与 `pudding_fbcon` 一致），并加一次性 ARM64 `AT S1E1R` (`PAR_EL1`) 缓存属性验证。
    - 次要背景噪音不变：`--phone-ui` 下 `PosterBoard` 仍崩溃循环 25 次（`CollectionsPoster` `NSInvalidArgumentException`，小核 40–62% 忙、温度 `79–85°C` 触发 `thermal hotplug`）；`iconservicesagent` SIGSEGV 6 次（`CoreImage+0x1b0ac4`）。
- **下一步离线计划（已于 2026-12-11 按用户“都处理一下，崩溃也修掉”落地至离线候选 `80fdabef`）：**

## 2026-12-11 `80fdabef` 真 Write-Combine 拷屏 + 5 秒卡顿线程采样 + 双崩溃修复离线候选（纯离线，未触碰手机）

- **四项外科改动（全部纯 LF `CR=0`，严格离线未触碰手机）：**
  1. **真 Write-Combine 拷屏 + 硬件 `AT S1E1R` 缓存属性验证（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）**：
     - 保留 `bootMapping` 元数据不变，在 `NativeLegacyDisplay::startHardware()` 中额外用 **`ml_io_map_unmappable(video.v_baseAddr, gopBytes, VM_WIMG_WCOMB /* 6 */)`**（绕过 `IOMemoryDescriptor` `device_pager_setup()` 退回 `VM_WIMG_IO` 的坑，同时避开 `ml_io_map_wcomb` 的 8 MiB `io_submap` 溢出 panic，`stop()`/`free()` 配对 `ml_io_unmap`）建立真正的 `VM_WIMG_WCOMB` 映射供 `pudding_copy_wcomb`/`pudding_copy_dimmed`/黑屏填充写入。
     - 首帧拷屏前关中断执行 ARM64 `at s1e1r` + `mrs par_el1`，一次性输出 `[PUDISP-ATTR] wc=1 dst=... par=...(attr=0x..) src=... par=...(attr=0x..)` 实证 `dst`/`src` 硬件页表缓存属性；同时在首次 `dumpClientsNow()` 输出 `[PUDISP-PROPS]` 核验发给 CoreAnimation 的 `IOMFBDisplayRefresh` XML。
  2. **5.000 秒卡顿只读线程采样探针（[`pudding_stall_trace.c`](../scripts/pudding_stall_trace.c)、[`pudding_legacy_display_probe.cpp`](../scripts/pudding_legacy_display_probe.cpp)）**：
     - 在 `W2` 与 `W4` 拷屏完成后通过 `thread_call_func_delayed` 延迟 `2.0 s`（正好落在 4.9 s 休眠窗口正中）在工作线程安全抓取 `backboardd` 与 `SpringBoard` 全线程快照（`task_lock_try` + 短暂 `sched_lock` try-lock 后立即释放全部锁并恢复中断再读用户栈），输出 `[PUSTALL]`：`tid`、`state`、`block_hint`、`sched_pri`、`c_switch`、去 slide 的 `wait_event`/`continuation`/`klr`、Mach trap 号、IPC 接收方 `peer(name)`、dyld 共享缓存 slide 及用户态 `pc`/`lr`/4 层 FP 栈帧，一枪锁定 5.000 秒休眠点。
  3. **修复 `--phone-ui` 下 `PosterBoard` + `CollectionsPoster` 25× 崩溃循环（325+ 扩展反复启停与 85°C 过热降频）（[`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c)）**：
     - 实测 21H461 System DMG `/Library/Wallpaper/` 已内置 `Stripe.wallpaperCollection`（`logicalScreenClass=any`）与 `Bokeh.wallpaperCollection`（`supportedDeviceClasses=['iPhone']`），但仅自带 `*~ipad.plist` 清单；`--phone-ui` 切 `iPhone11,2` 后 `WKWallpaperRepresentingCollectionsManager` 找不到 `Collections~iphone.plist`/`Collections.plist` 抛 `NSInvalidArgumentException`。
     - 新增 `var_overlay_prepare_phone_wallpaper()`（由 `--phone-ui` 自动追加的 `pudding_phone_wall=1` 门控）：在 tmpfs `/private/var/nwall/` 写入 `Collections{~iphone,}.plist`（指向 `Stripe` + `Bokeh`）、`DefaultWallpapers{~iphone,}.plist`（默认 `Stripe Blue 7390`）与 `Wallpapers{~iphone,}.plist`，按序以只读 `bindfs MNT_RDONLY | MNT_UNION` 联挂至 `/Library/Wallpaper/Collections` 与 `/Library/Wallpaper`，并在内核启动时逐项核验 9 条下层原目录与上层清单全部可见（`PUWALL rc=0`），零修改 `iosroot.img`。
  4. **修复 `iconservicesagent` 6× `SIGSEGV`（`CoreImage+0x1b0ac4`, `pc=0x0` in `CI::GLContext::init`）（[`audit_pudding_logram_packaging.py`](../../device-dump/audit_pudding_logram_packaging.py)）**：
     - 反汇编确认 `turnip-ci` `NativeAdrenoMetal`（已含 `dedicatedMemorySize`/`sharedMemorySize`/`Apple2`/`newLibraryWithStitchedDescriptor:error:`）在 `NativeAdrenoMetal.publish` 模式下对非 `backboardd` 进程查 `NativeAdrenoMetal.clients`；此前漏放该文件导致 `iconservicesagent` 拿到 `nil` 后回退死路 `CI::GLContext::init` 跳空指针崩溃。
     - 现于 `NGPUADD2` 中补齐 `addons/NativeAdrenoMetal.clients`（内容 `iconservicesagent\n`，`AGXAccelerator` `NativeSandboxGrantProcess` 已含该进程），并在 `var_overlay_prepare_gpu_addon()` 联挂自检中核验 `/System/Library/Extensions/NativeAdrenoMetal.clients` 可见。
- **离线构建、反汇编审计与门禁结果（未触碰手机）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-80fdabef-fxnda1mt/`](../../device-dump/pudding-display-gop-aks-var-overlay-80fdabef-fxnda1mt/)
  - Tag：`80fdabef3b624bd0924202d7ad8b830a`
  - 镜像：`pudding-display-gop-aks-var-overlay-80fdabef.img`（`23,818,240` B），SHA-256 `cc3c9ff3b28059368d01d365243b7f7de27ca79ad7f88fb5505f78271fce6b43`
  - Prelinked kernel SHA-256：`0662a4e531d1a384caa458b6f6f270f5f3aab3252a5c3ddc4bf522422dda4838`（Native link SHA-256：`61caf6656c20c6b50d8541bab043838ac7efe51d108817c7e8a3552bc1644681`）
  - `kernel.macho.gpuaddon` SHA-256：`a1aad4b9e118d115321056691aa52fc7b7516b78f1ae5ce23eac96ddd8f60c5e`（`12,243,368` B，5 文件含 `NativeAdrenoMetal.publish` 与 `NativeAdrenoMetal.clients`）；`kernel.macho.trustcache` 原版 2 模块未动；`kernel_args` 总长 `720 / 1024` B（含 `pudding_phone_wall=1`）。
  - 反汇编与符号门禁全过：`NativeLegacyDisplay::startHardware()` 实证 `mov w2, #0x6` → `bl <_ml_io_map_unmappable>`；`NativeLegacyDisplay::kickSwapQueue()` 实证 `at s1e1r`/`par_el1` 与 `_pudding_copy_wcomb`/`_pudding_copy_dimmed`；`_native_legacy_transfer_observed` 在 `W2`/`W4` 调用 `_pudding_stall_trace_schedule`；10 项预链接字符串标记全过；`AGXAccelerator` 168 槽 vtable 与 0 `__mod_init_func` 门禁全过。
  - Runner 离线预检：返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-11 07:19:24–07:26:46，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — 未进入桌面 `swaps=0`，并 12/12 实锤定位 4.74M IPI / 101°C 风暴元凶 `com.apple.announced`）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending 'boot.img' (23260 KB) OKAY [0.604s]` / `Booting OKAY [0.141s]`），无刷写、无切槽、无 GPT 修改；`442.1 s` 后安全返回 Android `_a`（`boot_id=2b90dd7f-c5db-454f-93c3-0da9d0165162`，FIEMAP 668 行启动前后均校验通过）。
  - 持久日志：`seq=2823`、`total=277,238` B（`7,823` 行完整无回绕），`after.txt` SHA-256 `aca54b811185bd327b210639e9af0aca33c958f8b47597c1777ab91e4e9019e0`，见 [`80fdabef/boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-80fdabef-fxnda1mt/boot-transcript.txt) 与 [`80fdabef/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-80fdabef-fxnda1mt/after.txt)。用户反馈：「进不去桌面」。
  - **已实机验证无异常的部分：**
    - `ml_io_map_unmappable(VM_WIMG_WCOMB)` 未触发任何内核 panic；`L315 [PUDISP] checkpoint`、`L6924–L6925 [PUDISP-PROPS]` 实锤确认向 CoreAnimation 发布了 120 Hz 固定刷新率 `IOMFBDisplayRefresh`（`displayMinRefreshInterval=0x2222222`、`displayMinRefreshIntervalMachTime=0x270ff`、`displayMaxRefreshInterval=0x2222222`、`displayRefreshStep=0x0`）。
    - `L888–L907`：`[PULITE] disabled.plist written`（`rc=0`）；`PUGPUADDON bbpref/unpack(5 文件 0x25a4052 B 含 NativeAdrenoMetal.clients)/mount/rc=0`。
    - `L908–L930`：`PUWALL write/col mount/root mount/rc=0`、`[PUWALL] phone wallpaper collections union-mounted over /Library/Wallpaper`（9 项上下层 vnode 核验全过）。
    - `L7123–L7409`：`backboardd` 通过 `AGXAccelerator` 打开 `client 0`，编译 24 条管线 `612 ms`（`max=74 ms`）、4 库 `12 ms`、17 函数 `0 ms`，正常推进至 `C3 pid=55 calls=15`（`L7193`），全程 `alloc 46→59, import 0, submit 5, fence 8`，0 GPU 故障/挂死。
    - 全程 `[PUCRASH]=0`、`PosterBoard` 退出 `0`、`iconservicesagent` 退出 `0`（**注意：因未进入 `extensionkitservice`/`W1` 桌面阶段，两项崩溃修复尚未到达实机触发点，不提前记为已验证通过**）。
  - **未进桌面（`swaps=0`）原因与重大历史取证突破：**
    1. **与无 Metal / 无 `PUWALL` / 无 WC 改动的历史样本 `a04203e7`（2026-12-09）完全孪生**：`80fdabef` 在 `installd` (`L7425`) → `MobileInstallationHelperService` (`L7431`) → `pkd` (`L7470`) → `PosterBoard` (`L7570`) → `IMDMessageServicesAgent` (`L7611`) 后彻底停滞（`installd` 后仅 `27` 次 exec，与 `a04203e7` 的 `26` 次完全一致，对比正常进桌面的 `68299e6f` 为 `465` 次），`extensionkitservice` 与 `WidgetRenderer_Default` 从未拉起，导致 `swaps=0`；因此挂在首帧拷屏的 `[PUDISP-ATTR]` 与挂在 `W2+2s`/`W4+2s` 的 `[PUSTALL]` 均未触发。
    2. **12/12 历史实机 100% 实锤：4.74M IPI / 6 小核 50–67% / 85–101.1°C 风暴的唯一元凶是 `com.apple.announced`（`L7171/L7176 pid=154`）！**
       - `var_overlay_lite_plist` 已禁用 `com.apple.telephonyutilities.callservicesd`，却漏掉了依赖它的 `com.apple.announced`（Siri/HomePod 播报守护进程，崩溃栈见 `6cc1e142 L8219 lrimg=TelephonyUtilities`）。
       - 回扫近 12 次实机日志（`987109b0`～`80fdabef`），**12/12 零例外对应**：
         - `announced` 刚启动即崩（`b8f2ac92 L7165`）：`ipi@t3` 仅 **`410,850`**，小核 `13%`、`T=48.2°C`；
         - `announced` 中途崩溃（`3673e165 L7275`、`a93768cc L7423`、`b99480fc L7776`、`6cc1e142 L8218`、`2de425a2 L8269`、`2f7dcd7b L8774`）：无论此前 6 小核烧得多猛（`50–61%`、`83–95°C`、`1.83M–4.47M` IPI），**只要 `announced` 退出，下一拍 `[PUCPU]` 立刻骤降至 `6–11%`、`d0=384 MHz`、`T=45°C`**；
         - `announced` 未崩溃一直活着（`987109b0`、`a04203e7`、`640cf11d`、`68299e6f`、`80fdabef`）：6 个小核全程被其多核活锁打到 `48–67%` / `~77,000 SGI/s`（`80fdabef` `ipi=4,742,487`、`T=83.8/101.1°C` 触发 `43` 次 `thermal hotplug` 抖动；`a04203e7` `ipi=4,814,322`；`68299e6f` `ipi=4,111,964`）。
- **下一步离线修改建议（待用户点头后离线构建，未获新“启动”授权绝不执行 `adb`/`fastboot`）：**
  1. 在 `pudding_var_overlay_mount.c` `var_overlay_lite_plist` 加入 `<key>com.apple.announced</key><true/>`（官方 `launchd disabled.plist` 干净关停，一刀切掉 4.7M IPI/min 与 101°C 过热核热插拔风暴）。
  2. 将 `[PUDISP-ATTR]`（ARM64 `AT S1E1R` `PAR_EL1`）提前到 `NativeLegacyDisplay::startHardware()` 映射完成即打，不等首帧 swap。
  3. 扩展 `pudding_stall_trace.c`：保留 `W2+2s`/`W4+2s` 的同时，增加 **`t=95s` 与 `t=150s` 固定墙钟保底采样**，并同步抓 `backboardd`、`SpringBoard`、`PosterBoard`、`installd`、`lsd`、`pkd` 及全系统 CPU 占用前 5 进程线程栈（无论进桌面卡 5 秒还是进不去桌面 `swaps=0` 都能一枪拿证据）。

## 2026-12-11 `03a4c61f` `com.apple.announced` 修复 + `startHardware()` `[PUDISP-ATTR-INIT]` + 墙钟 `[PUSTALL]` 离线候选（未上机）

- **改动范围（纯离线构建，未触碰手机）：**
  1. `pudding_var_overlay_mount.c`：`var_overlay_lite_plist` 补齐 `<key>com.apple.announced</key><true/>`，切断 `announced` 4.74M IPI / 101.1°C 风暴。
  2. `build_pudding_display_objects.py`：`NativeLegacyDisplay::startHardware()` 完成 `ml_io_map_unmappable(VM_WIMG_WCOMB)` 后立即做一次 ARM64 `AT S1E1R` (`PAR_EL1`) 检查并打印 `[PUDISP-ATTR-INIT]`（不再依赖首帧 swap）。
  3. `pudding_stall_trace.c`：保留 `W2+2s`/`W4+2s`，新增墙钟 `t=95s` 与 `t=165s` 保底采样，覆盖 `backboardd`/`SpringBoard`/`PosterBoard`/`installd`/`lsd`/`pkd` 及全系统 Top-6 `c_switch` 进程线程栈。
- **离线产物与门禁（`device_started=false`、`runtime_qualified=false`）：**
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-03a4c61f-3p1l2vnk/`](../../device-dump/pudding-display-gop-aks-var-overlay-03a4c61f-3p1l2vnk/)（保留完整，未覆盖）
  - Tag：`03a4c61f2b3c485bb2680bfaa3151ce9`
  - 镜像：`pudding-display-gop-aks-var-overlay-03a4c61f.img`（`23,818,240` B），SHA-256 `d254c8b67eddb4b4dc909a9ba04a70d534028508322b16764eb46e889e59f0f0`
  - Prelinked kernel SHA-256：`673c57bf5099e8c9c53ead696003155ff13f3524ed599d342d144fa3d731c09b`
  - Runner 离线预检：`DRY-RUN PASS`（当时手机未连接，未写 `boot-issued-once.txt`）。

## 2026-12-11 `604026be` WCN7860 Peach v2 Wi-Fi 全栈移植离线候选（纯离线，未触碰手机）

- **上游驱动来源与小米 17 (`pudding`) 硬件 DT 逐项核验：**
  - 上游仓库：[`unixnu-wcn7860-wifidriver`](../../../unixnu-wcn7860-wifidriver/)（`https://github.com/u0er/unixnu-wcn7860-wifidriver`，rev `0452`，SM8850 + WCN7860 Peach v2 `17cb:110e`）。
  - 与小米 17 实机 [`device-dump/live.dts`](../../device-dump/live.dts) 程序化逐字节比对 **100% 一致**：
    - `pcie@1c00000`：`qcom,phy-sequence` **199/199** 三元组一致、`qcom,pcie-sm-seq` **13/13** 一致、`qcom,pcie-sm-branch-seq` **7/7** 一致、`CRM_COMMON 0x1d05e00` 一致；全部 16 个 MMIO 窗口（`GCC 0x100000`、`PARF 0x1c00000`、`PHY 0x1c06000`、`SM 0x1d07000`、`CRM 0x1d01000/0x1d05e00/0x1d03800`、`DBI 0x400000000`、`ATU 0x410000000`、`CFG 0x400100000`、`BAR 0x40400000`、`SMMU 0x15000000`、TLMM GPIO `16/18/19/102/103/104/204/205`）完全一致。
    - `qcom,cnss-peach@b0000000`：PCI ID `17cb:110e`、SMMU SID `0x1401`、7 路 PMIC VREG（`L3G_E0 1200mV`、`L3K_E1 1200mV`、`L2G_E0 1800mV`、`S2J_E1 892mV`、`S8F_E0 1876mV`、`S7F_E0 1328mV`、`S1J_E1 892mV`）+ `C1A_E0` + `lmx.lvl=384` + `apps_rsc@18900000 drv@2` (`0x18920000`) + `aop_cmd_db@81c60000` **100% 一致**。
- **21H461 内核移植与 Pudding 安全适配（全部 37 个文件纯 LF `CR=0`）：**
  1. **Vendor 协议栈（[`UniXNU-pudding/scripts/vendor/wcn7860/`](../scripts/vendor/wcn7860/)，30 文件 / 14 `.c`）**：完整引入 MHI BHI/AMSS/RDDM、MHI Host IPCR、QMI WLFW 校准与固件下发、Copy Engine、HTC、HTT、WMI 扫描/关联、SRNG、RX/TX 数据面、Station 状态机、WPA2-PSK RSN 四次握手 + CCMP/AES、BSD `en0` + Apple80211 ioctl 桥。仅 3 处最小适配：本地 `peach_etherbroadcastaddr[6]`（21H461 未导出 `_etherbroadcastaddr`）、驱动名 `"UniXNU Pudding WCN7860 Peach v2"`、以及 `PeachWlfw.c` 优先尝试 `peach/regdb_xiaomi.bin` → `peach/regdb.bin` 与 `peach/bdwlan.e<hex>` → `peach/bdwlan.elf` → `peach/bd_p1.elf`。
  2. **Pudding 平台层（[`pudding_wifi.c`](../scripts/pudding_wifi.c)）**：内建 SM8850 RPMh VRM/ARC 投票器（`0x18920000` + `0x81c60000`）、VFS 固件读取器（`/private/var/ngpu/wcn7860/<name>` → `/private/var/nfw/` → `/System/Library/Firmware/WiFi/`）、`[PUWIFI]` 日志直通 `pudding_fbcon_mark()`、不覆盖含 `_pudding_fp_boundary_return` 的 `REPLAY/sleh.o`、支持 `pudding_wifi=0|1|2`（默认 `0` 关闭；`2` 仅跑 Phase 1–4 PCIe0 Gen3 + WCN7860 `17cb:110e` + SMMU SID `0x1401` 硬件探测；`1` 完整固件加载与 `en0` 上线）。**关键安全修复**：`wifi_dma_locked()` 严格遵循 `QcomUsbDmaDomain.c` 实机验证过的 Pudding `apps_smmu` 规则——仅检查已被有效 S2CR 引用的非安全 bank（绝不碰 QHEE/TZ 低号 bank），且从 `banks - 2` 向下扫描空闲 bank（避开 UFS 顶号 bank、USB bank 79 与 GPI bank 0）。
  3. **21H461 IOKit WLAN 桥（[`pudding_wlan.cpp`](../scripts/pudding_wlan.cpp)）**：确认 21H461 prelinked 内核不含 `IONetworkingFamily`/`IO80211Family`，在该 TU 内单次定义 `IONetworkController`、`IO80211Controller`、`IONetworkInterface`、`IONetworkStack`、`IONetworkStackUserClient`（仅继承核心 XNU `IOService`/`IOUserClient`，无 prelink 冲突），且仅在 `wifi_start()` 完整成功后才发布 `IONetworkStack` 与 `PuddingPeachWLAN`（`mode=0/2` 零副作用）。通过 [`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp) 在 `pudding_adreno_uc_probe()` 后调用 `pudding_wifi_init()`。
  4. **固件拉取与自动打包管线**：新增只读 ADB 固件拉取脚本 [`pull_pudding_wcn7860_fw.py`](../../device-dump/pull_pudding_wcn7860_fw.py)（未运行）；[`audit_pudding_logram_packaging.py`](../../device-dump/audit_pudding_logram_packaging.py) 会在检测到 `device-dump/wcn7860-fw/peach/*` 时自动打进 `NGPUADD2` 的 `wcn7860/peach/<fname>`（`pudding_var_overlay_mount.c` 启动前自动解压到 `/private/var/ngpu/wcn7860/peach/`，且 `pudding_gpu_addon_memory()` 上限 64 MiB 裕度充足）；[`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py) 新增 `--wifi-mode {0,1,2}` 并在 `result.json` 记录 `wifi_mode`；[`run_pudding_watchdog_compat_once.py`](../../device-dump/run_pudding_watchdog_compat_once.py) 同步纳入 `wifi_mode` 与 `[PUWIFI]`/`PuddingPeachWLAN` 严格门禁审计。
- **离线构建、符号/反汇编审计与门禁结果（纯离线，未触碰手机，`device_started=false`、`runtime_qualified=false`）：**
  - 构建命令：`python3 -B build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay --phone-ui --gpu-metal --wifi-mode 2`
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-604026be-fr10jy0h/`](../../device-dump/pudding-display-gop-aks-var-overlay-604026be-fr10jy0h/)
  - Tag：`604026be4ea444898e6060245e816dff`
  - 镜像：`pudding-display-gop-aks-var-overlay-604026be.img`（`23,916,544` B，相对 `03a4c61f` 仅增 `98,304` B），SHA-256 `482d6b33d3c22a3868a41b1d0e04cc9b1a7a51df73d813d045d83bc69f242248`
  - Native link SHA-256：`7b1e180780cfef90c4730c88d1821b78be63551ca755c0d7f294fdf785407f16`
  - Prelinked kernel SHA-256：`f16c813a6a80e3a60af4608d0fe2b1d8a775fbe2ead9e5efe1359b5c1b93d1b5`
  - `kernel_args` 总长：`714 / 1024` B（含 `pudding_wifi=2`）；`wcn7860_fw_sha256: {}`（原厂固件待回家连机后只读拉取）。
  - 离线审计全过：0 未定义符号；5 个 IOKit WLAN 元类全部严格单定义（0 重复）；`AGXAccelerator` 168 槽 vtable + 0 `__mod_init_func` 保持完好；14 个关键符号（含 `_pudding_fp_boundary_return`）与 14 项预链接字符串标记全过；反汇编实证 `_pudding_power_services_probe → _pudding_wifi_init → _kernel_thread_start → _wifi_thread → _wifi_power/_wifi_pcie_resources/_wifi_pcie_link/_wifi_dma/_peach_net_attach → _peach_wlan_publish`；解压镜像 FAT 实证 `pudding_wifi=2`；原基线 `03a4c61f-3p1l2vnk` 保持未动且仍 `DRY-RUN PASS`；`run_pudding_watchdog_compat_once.py ... 604026be-fr10jy0h --display --var-overlay --dry-run` 返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-11 17:24:38–17:30:48，用户回复“启动”，唯一一次 RAM-only `fastboot boot` — Wi-Fi Phase 1–4 / `announced` 修复 / 真 WC 三项实机 PASS，同时抓获 `swaps=0` 元凶 `SpringBoard → chronod` 死锁）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending 'boot.img' (23356 KB) OKAY [0.601s]` / `Booting OKAY [0.135s]`），无刷写、无切槽、无 GPT 修改；`370.2 s` 后安全返回 Android `_a`（`boot_id=0a472540-0b92-49ed-b401-23fd2b93f9e1`，FIEMAP 668 行启动前后均校验通过）。
  - 持久日志：`seq=2577`、`total=283,513` B（`7,755` 行完整无回绕），`after.txt` SHA-256 `25b1b71725f6b1a8d6274160b43bedd3c7ddfee644bfd38e45bc741f6fc922b8`，见 [`604026be/boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-604026be-fr10jy0h/boot-transcript.txt) 与 [`604026be/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-604026be-fr10jy0h/after.txt)。用户反馈：「没能进桌面」。
  - **已实机验证 100% PASS 的三项里程碑：**
    1. **WCN7860 Peach v2 Wi-Fi Phase 1–4 硬件全通（`L184, L579–L582`）**：`CESTA enabled 0x1 config 0x4008a0a5` → **`PCIe Gen3 x2`** (`17cb:110e`) → **`SID 0x1401 -> bank 78 slot 7 ASID 1, IOVA 0x20000000/0x920000`** → **`Phase 1-4 hardware probe PASS`**；与 USB DWC3 (`bank 79 slot 0`, `gfsr=0 fsr=400`)、UFS (`bank 80`)、Adreno 840v2 GPU Metal (`AGXAccelerator`, `backboardd client 0`, 0 hang/fault) 全部和平共存。
    2. **`com.apple.announced` 禁用彻底消除 101°C / 4.74M IPI 风暴（`L7612–L7741`）**：`[PUSMP]` `ipi=216,169`（对比 `80fdabef` `4,742,487` **暴降 95.4% / 22×**），`[PUCPU]` 稳定 **`busy=1–3%`、`T=40.1–42.0°C`**（对比 `101.1°C` 降 61°C），电池 `30.9°C`。
    3. **真 Write-Combine 映射硬件实证（`L315`）**：`[PUDISP-ATTR-INIT] wc=1 wva=fffffff3d49d1000 wpar=44000000fc800b00(attr=0x44) mva=fffffff3d3d74000 mpar=fc800b00(attr=0x00)`，实锤新映射为真 Write-Combine (`0x44`) 而旧 `bootMapping` 为 `Device-nGnRnE (0x00)`。
  - **未进桌面（`swaps=0`）100% 根因实锤（墙钟 `[PUSTALL]` `L7558–L7693`）：**
    - 在 `+95s`（`L7585`）与 `+165s`（`L7672`）两次完整快照中，**`SpringBoard[27]` 主线程 `S#1` (`tid=120`) 整整 70 秒未发生一次上下文切换（`cs=1403 → 1403`）**，停在 `libsystem_kernel` `mach_msg2_trap` (`tr=-47`) ← `libdispatch` `_dispatch_mach_send_and_wait_for_reply` (`+0x35538`/`+0x358d4`)，**同步等待目标明确为 `p=91(chronod)`**！
    - 同期 `backboardd`、`PosterBoard[196]`（0 崩溃）、`installd[182]`、`lsd[98]`、`pkd[188]` 全部空闲、全程 `[PUCRASH]=0`。
    - 复核全历史 29 次实机：15/15 次 `chronod` 推进到 `extensionkitservice` 的均成功进桌面；14/14 次未拉起 `extensionkitservice` 的（含 `a04203e7`、`80fdabef`、`604026be`）全部卡在 `swaps=0`；且参考 `data-a-live` `post29`/`post31`，`chronod` 停用时 `SpringBoard` 同步调用立即返回错误并正常进入桌面。另注 `604026be` 构建时遗漏了 `--skip-setup`（`PUSKIP=0`），下轮一并恢复。
- **下一步可执行方案（已按用户“继续”于 2026-12-11 完成只读固件拉取与离线候选 `3ca9e520` 构建，未执行 `fastboot boot`）：**

## 2026-12-11 `3ca9e520` 解除 `chronod` 死锁 + `--skip-setup` + 原厂 WCN7860 固件全功能 Wi-Fi (`--wifi-mode 1`) — 已实机验证（2026-12-11 18:13–18:19）

- **只读拉取小米 17 原厂 WCN7860 固件（[`pull_pudding_wcn7860_fw.py`](../../device-dump/pull_pudding_wcn7860_fw.py)，零写手机、端到端设备 `sha256sum` 校验 6/6 一致）：**
  - 通过实机 Android `cnss` 内核日志确认小米 17（`pudding` / P3）加载的专属 BDF 为 **`peach/bd_p3.elf`**（`125,288` B，区别于小米 17 Ultra 的 `bd_p1.elf`），完整 6 文件保存至 [`device-dump/wcn7860-fw/peach/`](../../device-dump/wcn7860-fw/peach/)（清单见 [`manifest.json`](../../device-dump/wcn7860-fw/manifest.json)）：
    - `amss20.bin` (`7,319,616` B, SHA-256 `8d0ac09be5489393ed23c19ace3ea9e44ceff5e29c4bb75ea3d22acf26d92e8f`)
    - `bd_p3.elf` (`125,288` B, SHA-256 `e64059893d535a19c555772af8feab0e652261680335a45b8d837808623de8f4`)
    - `regdb_xiaomi.bin` (`24,278` B, SHA-256 `4145c2920063eea376f95402990d5dd9293607a4675daf3dffd176faad257739`)
    - `phy_ucode20.elf` (`290,816` B, SHA-256 `17ccd5c6c6867957f71e00b92d20a73b0129463eb2895c17d3a604abaa3b8042`)
    - `aux_ucode20.elf` (`61,440` B, SHA-256 `0bfe920400418e6339d72117f1d01c20843c09124a11e5b0cf41e94c54ac885e`)
    - `qdss_trace_config_v2.cfg` (`6,245` B, SHA-256 `4683d8683437a11172723dc5820801aaaf5eb082336875a7664142582cc90cbb`)
- **四项代码改动（全部纯 LF `CR=0`）：**
  1. [`pudding_var_overlay_mount.c`](../scripts/pudding_var_overlay_mount.c)：在 `var_overlay_lite_plist` 新增 `<key>com.apple.chronod</key><true/>`，解除 `SpringBoard[27]` 主线程在 `chronod[91]` 上的 70 秒同步死锁。
  2. [`PeachWlfw.c`](../scripts/vendor/wcn7860/PeachWlfw.c)：优先加载小米 17 实机验证过的 `peach/bd_p3.elf`（回退 `bdwlan.e<hex>` → `bdwlan.elf` → `bd_p1.elf`）；[`pudding_wifi.c`](../scripts/pudding_wifi.c) 在被动扫描完成后打印前 8 个发现的 AP（`[PUWIFI] BSS#%u`）并立即 `pudding_log_pump()`。
  3. [`replay_pudding_native_link.py`](../../device-dump/replay_pudding_native_link.py) & [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)：检测到 `wcn7860-fw/peach/amss20.bin` 时向 `ld64` 传入 `-Wl,-S` 仅剥离 `N_STAB` 调试路径（保留全部 50,635 个真实导出/本地符号，不改 `BootShim`/UEFI/冻结 64 MiB FAT 布局，释放 ~4 MiB 空间使 GPU+Wi-Fi 固件无损装入并剩余 `1,410,560` B）。
  4. 构建参数补回 **`--skip-setup`** 并启用 **`--wifi-mode 1`**。
- **离线构建、解包回读与门禁结果（构建阶段离线审计）：**
  - 构建命令：`python3 -B build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay --skip-setup --phone-ui --gpu-metal --wifi-mode 1`
  - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-3ca9e520-04fl1730/`](../../device-dump/pudding-display-gop-aks-var-overlay-3ca9e520-04fl1730/)
  - Tag：`3ca9e520995f4e53bf5a92563487899a`
  - 镜像：`pudding-display-gop-aks-var-overlay-3ca9e520.img`（`27,021,312` B），SHA-256 `4f6fdf85e920081511ac8b3b6165d14da3a8ae213942744a6e2cb64a62ea4e19`
  - Native link SHA-256：`1925e0a24145012c498f73919e82fbde4443851b04146d9ac974de467ed5ec76`
  - Prelinked kernel SHA-256：`55594243edc6c85aabb63c3a499ed9ca3de05a31f8588d5f0133738c08c98ac2`（`48,439,296` B / `46.20 MiB`）
  - `kernel.macho.gpuaddon` (`NGPUADD2`)：`16,129,320` B，SHA-256 `ec1166d0c5b2f178b55d1aa3a1ebf026c2e43a737092c82aaa9522cd09c5f7fb`（11 文件 = 5 GPU + 6 原厂 `wcn7860/peach/*`，从最终 `boot.img` 解包逐一校验 SHA-256 全部 100% 匹配，64 MiB FAT 尚余 `1,410,560` B）。
  - `kernel_args`：`735 / 1024` B（含 `pudding_skip_setup=1` 与 `pudding_wifi=1`）。
  - 离线门禁全过：0 未定义符号；5 个 IOKit WLAN 元类全严格单定义；`AGXAccelerator` 168 槽 / 0 `__mod_init_func` 完好；10 项预链接标记与反汇编调用链（含 `_peach_wlfw_calibrate` / `_peach_wmi_passive_scan` / `_peach_wlan_publish`）全过；runner 返回 **`DRY-RUN PASS`**。
- **授权与实机结果（2026-12-11 18:13:24–18:19:55，用户回复「启动」，唯一一次 RAM-only `fastboot boot` — 桌面/壁纸/设置/零崩溃/控温/11 文件解压全通，且 3 个剩余根因 100% 实锤）：**
  - 经 runner 提交唯一一次 RAM-only `fastboot boot`（`Sending 'boot.img' (26388 KB) OKAY [0.681s]` / `Booting OKAY [0.145s]`），无刷写、无切槽、无 GPT 修改；`391.1 s` 后安全返回 Android `_a`（`boot_id=46eb1530-6e45-4c07-af98-ab5de1214c25`，FIEMAP 668 行启动前后均校验通过）。
  - 持久日志：`seq=2934`、`total=335,426` B（`8,596` 行完整无回绕），`after.txt` SHA-256 `dbb75c46bc92c2640c7b4792bac377e8a48720629009292023b82f7e01b258b5`，见 [`3ca9e520/boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-3ca9e520-04fl1730/boot-transcript.txt) 与 [`3ca9e520/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-3ca9e520-04fl1730/after.txt)。用户反馈：「我发现壁纸有了也能进设置了，但是帧率没变化，依旧一样卡」。
  - **已实机验证 100% PASS 的五项里程碑：**
    1. **`chronod` 死锁修复 + 壁纸/设置实机可用**：`27 swaps`、`0` 拒绝、Adreno 840v2 `backboardd client 0`（`alloc 486 / import 120 / submit 47 / fence 100`）与 `iconservicesagent client 1`（`alloc 54 / submit 50 / fence 77`）均 0 GPU 故障/挂死；壁纸正常显示、设置正常打开。
    2. **用户态崩溃全面清零**：`PosterBoard` 退出 **`0` 次**（此前 25× 崩溃循环），`iconservicesagent` 退出 **`0` 次**（此前 6× SIGSEGV），6.5 分钟完整桌面会话 **`[PUCRASH]=0`**。
    3. **`announced` 控温稳定验证**：`[PUCPU]` 稳态 **`busy=2–4%`、`T=35.9/36.3°C`**，`[PUSMP]` `ipi=351,870`（8 核全在线稳定运行 6.5 分钟）。
    4. **`NGPUADD2` 11 文件无损解压（`L902–L904`）**：`PUGPUADDON unpack rc=0, files=0xb (11), bytes=0x2d1b135 (47,296,821)`，全部 5 个 GPU Metal 文件 + 6 个小米 17 原厂 WCN7860 固件均落盘 `/private/var/ngpu/`。
    5. **真 Write-Combine 硬件页表验证（`L315`, `L7882`）**：`dst=fffffffa6cef2000 par=44000000fc800b00 (attr=0x44)`。
  - **一次抓获全部 3 个剩余根因（含二进制反汇编交叉印证）：**
    1. **5.000 秒/帧（0.200 FPS）卡顿唯一元凶——`libEDR+0xf9ec` 5000 ms `_ipc_mqueue_full` 阻塞**：`[PUSTALL]` 在 `W2+2.0s`（`L7940, L7944–L7945, L7968`）与 `W4+2.0s`（`L8104–L8105, L8124, L8128`）均抓到 `backboardd[55]` 线程（`B#2`/`B#25`）死等在 `ev=fffffff007b30320 (_ipc_mqueue_full)`, `tr=-47 (mach_msg2_trap)`, `p=1(launchd)`，调用栈 `libEDR+0xf9ec ← libEDR+0xdf60`。反汇编 `libEDR+0xf9cc..0xf9ec` 实证为 `mach_msg(option=0x03000113, timeout=5000 ms)` 向未被认领的 `com.apple.libEDR` 端口发消息；持锁期间阻塞 `QuartzCore`（`B#5`/`B#6` `psynch_mtxwait`）和 `SpringBoard` 主线程（`S#1` `_ipc_mqueue_full -> p=55(backboardd)`）。`[PUDISP-TIMELINE]`（`L8580–L8591`）中 `W15→W16` 队列有空位时瞬时跑出 **`+97 ms`（10+ FPS）**，随后 `W17..W26` 帧帧精确卡死 **`+5002..+5032 ms`**。反汇编 `CoreBrightness` 实锤为何 `com.apple.libEDR` 未被认领：`CoreBrightness` 虽通过 `IOService.cpp` 映射收到 `PuddingBacklight`，但随即在 `0x134ddc`/`0x136888`/`0x1368dc`/`0x138e94` 检查 `IOObjectConformsTo(service, "AppleARMBacklight")` 失败将其拒收（`L169` 注册后全程 0 次 `setProperties`），从而从未调用 `CBEDRServerStartServer` (`0xebfd4`/`0xec060`) → `EDRServerStartService()` (`0xeba04`) → `bootstrap_check_in("com.apple.libEDR")` (`libEDR+0x4e0c`)。`nm` 核实 `3ca9e520/kernel.prelinked.macho` 运行态含 **0** 个 `AppleARMBacklight` 符号（预链接 `AppleARMPlatform` 在 SM8850 ADT 上从不加载），故直接将 `PuddingBacklight` 改名为 `class AppleARMBacklight : public IOService` 并设置 `NativeSandboxGrantProcess = "backboardd,SpringBoard"`（`IOUserClient.cpp:4092` 已有 `native_sandbox_grant` 放行 `setProperties`）即可零冲突彻底消除 5 秒卡顿，同时点亮 iOS 亮度滑块。
    2. **`copy_us = 91–99 ms`（即便 `dst attr=0x44` 且 `scanBudget=0`）根因——每帧 3,164 次内核态 L3 缺页与 TLB 拆表**：`L7882` 记录 `src=fffffff762004000 par=80f`（ARMv8 `PAR_EL1` 解码为 **`F=1, FST=0x07` = Level-3 Translation Fault**）。`NativeLegacyDisplay::kickOnce()` 每帧反复调用 `memory->map(kIOMapAnywhere|kIOMapReadOnly)` 与 `OSSafeReleaseNULL(source)`，新映射未预填 PTE，导致每次 `memcpy` 触发 3,164 次内核 `vm_fault` 缺页异常并在释放时对 8 核广播 TLB 失效。改用 `memory->getPhysicalSegment()` + `phystokv(pa)` 直读已锁定的物理页线性映射（回退 `kIOMapReadOnly`）并记录源页属性即可彻底消除按帧缺页开销。
    3. **WCN7860 停在 Phase 4 根因——启动竞态差 1 行**：`wifi_thread` 在 `L583`（`t=20s`）探测 `peach/amss20.bin` 时早于 `L902` 的 `NGPUADD2` 解压完成（Phase 1–4 硬件再次 100% PASS：`CESTA 0x1/0x4008a0a5`, `PCIe Gen3 x2`, `SID 0x1401 -> bank 78 slot 7`）。在 `pudding_wifi.c` `wifi_start()` 对 `wifi_boot_mode == 1` 增加最长 90 秒（1 秒间隔）等待 `peach/amss20.bin` 就绪的循环，即可立即进入 Phase 5–16 固件下载、冷校准、被动扫描与 `en0` 注册。
  - **下一步**：已按用户「继续，然后直接启动」完成 `4550ee77` 实机排查与 `d9f36b8a` 零冲突离线重建，详见下节。

## 2026-12-11 `4550ee77` 早期启动冲突排查 & `d9f36b8a` 零冲突实机大突破（2026-12-11 19:19–19:25）

- **`4550ee77-5kw0osgo` 实机排查记录（2026-12-11 18:59:28–19:03:45，257.4 s 安全返回 Android `_a`，`boot_id=9d1e077e-e2d9-44f6-b70c-8c241bf41d60`，FIEMAP 668 OK，`device_started=true`、`runtime_qualified=false`，已作废）：**
  - 镜像 `pudding-display-gop-aks-var-overlay-4550ee77.img`（`27,021,312` B，SHA-256 `139a760a6ef71eb229b7e8cd2c4fbbdae58ae8150148f2651e5d56b63601e0a0`）在 UFS 首次刷盘前卡死于屏幕提示 **`[S] mac_policy_initmach`**（未写入新 tag 日志，FIEMAP/旧日志完整无损）。
  - 精确根因：检查 21H461 `kernel.prelinked.macho` `__PRELINK_INFO` 实证 `com.apple.driver.AppleARMPlatform` 是 `OSBundleRequired = Root` 预链接基础平台 kext（`AMFI`/`Sandbox`/`IOGPUFamily`/`IOMobileGraphicsFamily` 均依赖它），其内部自带 `AppleARMBacklight` 类。在 `pudding_power_services.cpp` 中直接定义 `class AppleARMBacklight` 导致 `mac_policy_initmach()` 加载 `AppleARMPlatform` 时触发 `OSMetaClass` 重复类冲突（`kOSMetaClassDuplicateClass`），平台 kext 加载失败进而阻塞早期启动。
- **`d9f36b8a-btq_7kau` 零冲突候选与实机结果（2026-12-11 19:19:50–19:25:00，用户回复「启动」，唯一一次 RAM-only `fastboot boot` — `309.9 s` 安全返回 Android `_a`，FIEMAP 668 OK）：**
  - **三项最终修复（全部纯 LF `CR=0`）：**
    1. **零冲突 `AppleARMBacklight` 桥接**（[`pudding_power_services.cpp`](../scripts/pudding_power_services.cpp) + [`build_pudding_watchdog_compat_candidate.py`](../../device-dump/build_pudding_watchdog_compat_candidate.py)）：内核内恢复 `class PuddingBacklight : public IOService`（原生内核含 **0** 个 `AppleARMBacklight` 符号，与预链接 `AppleARMPlatform` 零冲突），设置 `NativeSandboxGrantProcess = "backboardd,SpringBoard"` 与仅响应顶层 `brightness`（下限 `dim >= 32` 防黑屏）；并在 `IOService.cpp`（`getMatchingServices` + `matchInternal`）和 `IOUserClient.cpp`（`is_io_object_get_class` + `is_io_object_conforms_to`）四处将 `PuddingBacklight` 对 `CoreBrightness` 无缝呈现为 `AppleARMBacklight`，从而触发 `EDRServerStartService()` 认领 `com.apple.libEDR` 消除 5 秒卡顿。
    2. **零缺页 physmap 直拷 WC 帧缓冲**（[`build_pudding_display_objects.py`](../../device-dump/build_pudding_display_objects.py)）：新增 `pudding_copy_phys_wcomb()` 通过 `memory->getPhysicalSegment(..., kIOMemoryMapperNone)` + `copypv(cppvPsrc|cppvNoRefSrc|cppvKmap)` 直接写入 `wcBase`（绕开每帧 `memory->map(kIOMapReadOnly)` 的 3,164 次内核 L3 缺页与 8 核 TLB shootdown；`dim < 256` 使用单行可复用 L1 缓存缓冲调光；保留 `memory->map()` 回退）。
    3. **Wi-Fi 固件解压等待循环**（[`pudding_wifi.c`](../scripts/pudding_wifi.c)）：`wifi_start()` 在 `wifi_boot_mode == 1` 且给 PCIe0/WCN7860 供电前，先按 1 秒间隔最长轮询 90 秒等待 `peach/amss20.bin` 落盘，消除 `L583` vs `L902` 竞态并避免等待期间触发 BHI 超时。
  - **产物与离线审计：**
    - 构建命令：`python3 -B build_pudding_watchdog_compat_candidate.py --display --keystore --var-overlay --skip-setup --phone-ui --gpu-metal --wifi-mode 1`
    - 候选目录：[`device-dump/pudding-display-gop-aks-var-overlay-d9f36b8a-btq_7kau/`](../../device-dump/pudding-display-gop-aks-var-overlay-d9f36b8a-btq_7kau/)
    - Tag：`d9f36b8a4ffd4d90a19cd07063464ab6`
    - 镜像：`pudding-display-gop-aks-var-overlay-d9f36b8a.img`（`27,021,312` B），SHA-256 `4f438ef9a6f5425be6723e42eeaeca20f1d0440824122a45fdc5e18d1a1c98c6`
    - Native link SHA-256：`083ccd59719880fbe73fb4279ca15b993db264699cc9d2ebc68816ca8fb01237`
    - Prelinked kernel SHA-256：`cce6f937d686d8449cd15629fa99ec995c24492a97e74f3c2ba2c5cfc3ff08d6`
    - `NGPUADD2`：`16,129,320` B（11 文件 = 5 GPU + 6 原厂 `wcn7860/peach/*`，SHA-256 `ec1166d0...`）
    - 离线审计全过：0 未定义符号；**原生内核 `AppleARMBacklight` 符号数 = 0**；`PuddingBacklight::gMetaClass` 单定义；`IOUserClient.cpo` 与 `IOService.cpo` 均含完整 `AppleARMBacklight`/`PuddingBacklight` 桥接；5 个 WLAN 元类单定义；`AGXAccelerator` 168 槽 / 0 `__mod_init_func` 完好；`pudding_copy_phys_wcomb`/`_copypv`/`_phystokv`/`_pmap_valid_address` 及 5 项预链接字符串标记全过；runner 返回 **`DRY-RUN PASS`**。
  - **实机验证结果（`boot_id=7d691c02-526b-46f2-b67d-3c54021851b6`，持久日志 `seq=3290`、`total=365,433` B / `9,443` 行，[`d9f36b8a/after.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-d9f36b8a-btq_7kau/after.txt) SHA-256 `158fa2fb1c01ef24182775875aff966ea2052f6f6a1098e3eb4232a99fe514f6`，[`d9f36b8a/boot-transcript.txt`](../../device-dump/pudding-display-gop-aks-var-overlay-d9f36b8a-btq_7kau/boot-transcript.txt)）：**
    - **用户目视反馈**：「这次有进展，没以前那么卡了，亮度可用。但是还是比较卡，果冻感严重，帧数目测10帧」。
    - **实机 PASS #1（零冲突启动 + 亮度可用 + 5 秒卡顿墙彻底消除，帧率暴涨 ~40×）**：顺利越过 `mac_policy_initmach()` 进入桌面；`[PUBL]` 捕获 **223 次** `CoreBrightness` 写入（首帧 `brightness=32768 -> dim=181/256`，拖动滑块实时响应 `178→173→171→172`），成功认领 `com.apple.libEDR`；`[PUDISP-HB]` 在 2.5 分钟内跑出 **`689 swaps` / `0` 拒绝**（对比 `3ca9e520` 6.5 分钟仅 `27 swaps`），`[PUDISP-TIMELINE]` 帧间隔 **`+105–150 ms`**（**~8.5–9.5 FPS**，彻底告别 `+5004 ms` 墙）；Adreno 840v2 `backboardd` 完成 **1,075 次 GPU 提交（`avg 24 us`）/ 1,145 个 fence**（`DCVS` 正常动态升频至 `578–1200 MHz`），0 GPU 挂死/故障，**`[PUCRASH]=0`**，稳态温度 `44.4°C`。
    - **实机 PASS #2（WCN7860 Peach v2 Wi-Fi 16/16 阶段首次全通）**：`L1163` 等待 17 s 后读到 `peach/amss20.bin`（`7,319,616` B）→ CESTA v3 + `PCIe Gen3 x2` + `SID 0x1401 -> bank 78 slot 7` → 下载 6 个原厂固件（含小米 17 专属 `bd_p3.elf` `0x1e968`）→ `WLFW FW_INIT_DONE` → `WLFW CAL_DONE`（冷校准 `8.3 s`）→ Mission 模式 → **WMI 被动扫描真实发现 18 个周边 AP（0 丢弃：`Chinanet-2.4G-402`、`zhangjh`、`HaoSHengYin`、`ChinaNet-301`、`ChinaNet-s9XW` 等）** → **`Apple80211 interface en0 published (mac 02:50:55:44:78:60)`** → `IONetworkStack opened by configd`。
    - **剩余瓶颈与冲刺 60–120 FPS 路线**：
      1. **114 ms 拷屏与“果冻感”根因**：`L8045` 证实 `wc=1 phys=1` 且 `src` 已为真缓存 `attr=0xff`（0 缺页），但因 `CoreBrightness` 首帧即写入 `dim=181 < 256`，全部 689 帧全走 `dim < 256` 逐行标量软件调光路径（每帧 5,312 次 `copypv` + 324 万次标量乘法 + 2,656 次 `memcpy`），令 `copy_us = 106–119 ms`（直接决定 8.8 FPS 与 114 ms 慢速从上到下刷屏导致的“果冻感”）。
      2. **GPU 池上限提醒**：高帧率连跑 500+ 帧后（`t=215 s`，`pool 398/512 MiB`）出现 `[PUGPU-UC] client 0 method 2 -> 0xe00002bd`（`ENOMEM`，`GPU_POOL_EXTENTS=512` 碎片/容量逼近上限）。
      3. **下一里程碑（待用户确认方向）**：① 优先提速到 **60–120 FPS、彻底消除果冻感**——A) **快路径（1 次迭代立即见效）**：绕开标量 `dim<256`（测试 DSI0 BLLP 硬件背光 `pudding_dsi_bl=2` 或 `phystokv`+NEON 矢量化直写 `wcBase`）实测纯 `dim=256 phys=1` 极限拷屏速度（目标 ~2–5 ms），并扩容 GPU `pool`/extent 表；B) **终极零拷贝路径**：移植 `data-a-live` `0217-pandora-scanout.patch`（SM8850 `qcom,mdss_mdp@9800000` + `apps_smmu SID 0x800` + `VIG0/VIG1` DPU 硬件直扫 `IOSurface`，`0 ms` CPU 拷屏 + 硬件帧同步彻底根除果冻感，先核实小米 17 `DSI0` Video Mode 下 DPU CTL0 flush 行为）。
