# Pudding / SM8850 核心组件升级评估、合并方案与存储提速分析

更新：2026-12-07。基于上游 `UniXNU` (`origin/main` `f383c9f`，较本地 `HEAD` 新增 834 个提交)、`ShengUfs` (`8f7ea0f`，新增 25 个提交)、`ArmCpu` (`7620b651`)、`AppleKeyStoreState` (`309cf585`)、`GopFramebuffer` (`2bb3503f`)、`QcomDwc3` (`f5edd26`)，以及同类 SM8850 移植 `zg7681/NativeUfs-myron` (`myron` 分支 `cc33d26`) 的离线代码与 21H461 预链接符号审计。

---

## 一、核心组件全面升级评估与合并方案

### 1. 组件逐项评估矩阵

| 核心组件 | 本地版本 → 上游最新 | 核心改动摘要 | 21H461 隔离重链兼容性 | 本轮决策 |
| --- | --- | --- | --- | --- |
| **`ArmCpu`** | `9066b53b` → `7620b651` | ① 上游修复 Darwin 内联汇编 `;` 注释 Bug (`4168c17`)；② 提升计时器 PPI 优先级并串行化 SPI IPI 建立 (`60d4145`)；③ 新增直接 GIC SPI 分发 (`armcpu_spi_share`/`armcpu_spi_mask`, `ca5f763`)；④ 新增 `armcpu-idle-latency-us` (`b8829e2`，消除 `IODelay` 阻塞计时器陷阱)；⑤ 失败从核 WFI 驻留与清 IPI pending (`eb0f053`)；⑥ 平台休眠/GIC 恢复接口 (`ArmCpuSleep.h`) | **完全兼容**：仅引入 1 个弱符号 `arm64_platform_sleep_hook`（静态内核链接置空桩即可），`ml_is_quiescing`/`ml_arm_sleep` 均在 21H461 已导出 | **本轮直接全量合入**（叠加 SM8850 Aff2 `0xffffff`、PoC `dc civac`、SGI 1 `1ULL<<24` 与 `smp`/`sheng-smp` 双参数兼容） |
| **`AppleKeyStoreState`** | `42ff83e0` → `309cf585` | ① 自包含 SHA-256 软件密钥包装 (`aks_wrap_key` sel 10、`aks_unwrap_key` sel 11、`aks_get_bag_uuid` sel 23、`aks_generation` sel 40、`aks_enable_cache_flow` sel 160)；② per-user 会话句柄返回 `kIOReturnNotFound` (`a6f1434`) | **完全兼容**：仅需板级提供 `native_aks_device_id(out, cap)`（返回稳定 16 字节平台 ID） | **本轮直接全量合入**（同时更新 `PuddingAksCallbacks.cpp` 兼容 `aks=1` 与 `sheng-aks=1`） |
| **`GopFramebuffer`** | `cf3b4297` → `2bb3503f` | 17 文件 `+5130/-95`：新增 macOS 27 / iPadOS 27 (`XNU 12377`) IOAV 色彩/时序/热插拔回调 (`native_legacy_ioav_*`、`native_legacy_hotplug_notify`)、Adreno 740 直扫流水线与 fence 监听 (`native_adreno_*`)、`gSnapshotLock`、`bf854d2` 缓存表面映射、`e9ed763` 首帧停进度条 (`vc_progress_set`) | **部分耦合新系统/GPU**：全量替换会引入 8 个 macOS 27 / Adreno740 未定义符号；而 `e9ed763` 首帧停进度条与软件亮度缩放可直接剥离合入 | **本轮精准樱桃摘取（Cherry-pick）**：合入 `vc_progress_set(FALSE, 0)` 首帧停进度条 + Batch 3C `pudding_fb_dim` 像素亮度缩放；GPU 直扫部分留待 Batch 4 Adreno 840 同步接入 |
| **`21H461` Profile / ADT** | 旧版 → `origin/main` | `/product` 新增 20 字节 `product-id`（J120 查表 ID）、`/product/audio/wireless-splitter=1`、`compatible="J120AP"` | **完全兼容** | **本轮合入**：方案 B (`iPhone11,2`) 注入 `/product/audio/wireless-splitter=1`（保持 `iPhone11,2` 一致性，不混入 J120 `product-id`） |
| **`RamBlock` / `DarwinBoot` / `XnuPrelink`** | 已有升级 | `RamBlock` (`00a6e5dd`) 一次写位图重置；`DarwinBoot` (`59fcf5d4`) 密集 RAMDisk 改进；`XnuPrelink` (`34c80648`) FairPlay 内部绑定与 arm64e 迁移 | 当前 RAM-only 路线采用只读 UFS 固定文件根 + tmpfs `/private/var`，不经过 `RamBlock` | **第二阶段（Clean Build）合并**：等发布 `UniXNU-sm8850-common` 并重建持久化 APFS Data 时统一切至最新 `UniXNU` 主干 |
| **`QcomDwc3`** | 全新组件 (`f5edd26`) | 高通 DWC3 控制器与 UCSI/PHY 驱动（面向上游 `XNU 12377` / `macOS`） | 需要完整 `IOUSBHostFamily` 生态与 `XNU 12377` | **Batch 3 选用 SM8850 实证轻量化路线**：先用 `pudding_usb.c` 对 `GCC @ 0x00100000` / `SMMU SID 0x40` / `DWC3 @ 0x0a600000` 做只读审计，随后直接接入 `data-a-live` 的 SM8850 `qcomusb` CDC 实时串口 |

### 2. 分阶段合并路线
1. **本轮（隔离重链，零破坏基线）**：完成 `ArmCpu 7620b651`、`AppleKeyStoreState 309cf585`、`GopFramebuffer` 21H461 安全补丁、方案 B 精简降噪（禁用缺失 `MomentsOnboardingAndSettings.framework` 的 `com.apple.routined` + `/product/audio/wireless-splitter=1`）、Batch 3 四套外设（RTC / BQ27z561 电量 / `AppleARMBacklight`+DSI0 / DWC3 审计）与 UFS 存储提速。
2. **下一阶段（Clean Build 主干合流）**：将本地 `UniXNU` 的 24 个工作补丁整理为独立分支并 rebase 到 `UniXNU origin/main`，配合 `UniXNU-sm8850-common` 正式提交，统一接入 Batch 4（Adreno 840 GPU + `GopFramebuffer` 直扫 + 双 `CS35L43` ADSP 音频）。

---

## 二、为什么当年不用 `ShengUfs`（根因实证）与存储提速双方案结合

### 1. 当年未能直接使用 `ShengUfs` 的三大根因（经 21H461 符号表与 SM8850 硬件双实证）

1. **根因一：21H461 内核不导出 `IOStorageFamily` 私有符号（静态链接失败）**
   - 对实机预链接内核 `eec46e74/kernel.prelinked.macho` 执行 `llvm-nm` 审计证实：
     - `IOBlockStorageDevice` 导出符号数 = **`0`**；`IOStorage` 导出符号数 = **`0`**。
   - 这些类位于预链接的 `com.apple.iokit.IOStorageFamily` kext 内部。`ShengUfs/NativeUfs.cpp` 在 C++ 层直接继承 `IOBlockStorageDevice`，静态链接进 XNU 必然报未定义符号。
   - **上游解法已明确**：最新 `UniXNU` (`scripts/build-sheng-source-storage.py`) 通过 **延迟注册公开源码 `IOBlockStorageDevice` 元类适配器（Deferred Public-Source Metaclass Adapter）** 绕过静态导出缺失——编译公开 `IOStorageFamily` 的 `IOBlockStorageDevice`，在预链接 `IOStorageFamily` 加载后再把源驱动元类挂到原始基类下方（或仿照我们 `pudding_hid_input.cpp` 绑定 `IOHIDDevice` 的方式，为 21H461 的 `IOBlockStorageDevice` 生成预链接虚表绑定）。
2. **根因二：SM8850 SMMU 窗口与 GRS1 EL1 硬件异常（已由 `NativeUfs-myron` `cc33d26` 独立证实）**
   - 原版 `ShengUfs` 面向 SM8550（70 个 context bank，映射 `0xd0000`），启动时会读写 SMMU Global Register Space 1（`+0x1000` CBAR / `+0x1800` CBA2R）来接管最高号 context bank。
   - 在 SM8850 上，`apps-smmu@15000000` 有 **81 个 context bank（占至 `0xd1000`，需 `0x100000` 1 MiB 窗口）**，且 **EL1 读写 GRS1 会触发 External Abort**。`NativeUfs-myron` 通过 `native-ufs-smmu=1` + `planUfsFirmwareStream()` 只读 Page 0（SMR0 → CB0）原样复用 ABL 映射解决了该问题。
3. **根因三：无损固定文件（668 FIEMAP Extents） vs 裸 GPT 分区**
   - 原版 `ShengUfs` 与 `NativeUfs-myron`（`native-ufs-partition=<name>`）都假定 iOS 根镜像占据一整块连续 GPT 分区（从 LBA 0 起存放 `SHNGROOT` 清单）。
   - Pudding 为保证**零刷写、零改 GPT、安卓 100% 完好**，将 `iosroot.img` 钉在安卓 `userdata` 内部 668 个非连续物理区段（`pudding_ufs_extents.h`），并复用尾部 257 个未用块作持久日志环。

### 2. 原先 `pudding_ufs.c` 性能瓶颈定位（4 处实锤）
1. **单次 DMA 被锁死在 2 块（8 KiB）**：`pudding_ufs_adopt()` 因早期规避问题直接复用 ABL 的 16 KiB `fw_list`，将 `pudding_ufs.dma_blocks` 压死为 `2`（读取 128 KiB 数据需发 **16 次** UFS SCSI 命令）。
2. **每次轮询空跑 2000 条 `isb` 流水线冲刷指令**：`ufs_spin(2000)` 在 Oryon 核心上造成巨量微架构停顿。
3. **冗余缓存维护**：读命令前白白 `dc cvac` 清理整个旧数据缓冲，写命令后白白 `dc civac` 失效源缓冲，缓存维护耗时翻倍。
4. **块设备 ioctl 告知 XNU 这是“1 字节段机械盘”**：`DKIOCGETMAXSEGMENTBYTECOUNTREAD` 错返回了 `1`（应为 `131072`），且未实现 `DKIOCISSOLIDSTATE`（返回 `ENOTTY`，导致 XNU 关闭固态盘预读与大页簇优化）。

### 3. 本轮落地的结合提速方案（零风险、立即生效 + 原生 `ShengUfs` 演进路径）
- **本轮已直接合入 `pudding_ufs.o` 的 4 项提速（吸纳最新 `ShengUfs 8f7ea0f` 与 `NativeUfs-myron cc33d26` 精华，100% 保留 668-extent 与日志环安全边界）**：
  1. **方向感知缓存维护**（对齐 `ShengUfs c1ec2b5`）：仅写前 `dc cvac`、仅读后 `dc civac`，直接砍半 DMA 缓存开销；
  2. **轻量 `yield` 门铃轮询**（对齐 `ShengUfs CompletionWait.h`）：消除每次轮询 `2000× isb` 停顿，配合 `ArmCpu 7620b651` 的 `armcpu-idle-latency-us=50`；
  3. **固态盘声明与段长修复**（对齐 `ShengUfs 2f6c7b0`）：新增 `DKIOCISSOLIDSTATE = 1`，并将 `DKIOCGETMAXSEGMENTBYTECOUNTREAD` 从 `1` 修正为 `DATA_BYTES` (`131072`)；
  4. **带开机自检的 128 KiB 高速 DMA 缓冲（`pudding_ufs_fast=1`，单次命令吞吐 ×16）**：在 `ufs: gpt ok` 后分配 128 KiB 连续物理缓冲，核验落入 SM8850 CB0 VA64 36 位直通区间（`< 64 GiB`），先实读 GPT LBA 1 与 `fw_list` 读出的 4096 字节逐字节 `memcmp` 校验；一致才将 `dma_blocks` 从 `2` 提升到 `32`（128 KiB）并打 `[PUUFS] fast128k verified dma_blocks=32 ssd=1`，任何异常自动无损回退 `fw_list`（`dma_blocks=2`）。
- **在原版 `ShengUfs` 上适配钉住文件的完整演进蓝图（供后续 Clean Build / 32 槽中断并发使用）**：
  1. 合入 `NativeUfs-myron cc33d26` 的 `kUfsSmmuWindow = 0x100000` + `planUfsFirmwareStream()`（仅读 Page 0、绝不碰 GRS1）；
  2. 在 `ShengUfs` 的 `RootWindowRead.h` 物理 LBA 翻译层前插入 `pudding_ufs_extent_translate(file_lba)`（二分查表 668 区段，跨区段自动拆分 PRDT）；
  3. 利用 `ArmCpu 7620b651` 已合入的 `armcpu_spi_share(265 + 32, ...)` 接通 UFS 完成中断（GIC SPI 265），开启 32 槽并发 + `VerifiedTableCache.h` 8 MiB 哈希页缓存；
  4. 通过 21H461 `IOBlockStorageDevice` 延迟元类适配器（仿 `build-sheng-source-storage.py` / `pudding_hid_input.cpp`）完成与预链接 `IOStorageFamily` 的对接。
