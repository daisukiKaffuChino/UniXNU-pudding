# pudding 存储移植清单：原生 APFS + pinfile 窗口

目标：在不触碰安卓数据的前提下，让 XNU 用**苹果原生 APFS 卷**当根，而不是内存盘 + mockfs，
也不是重新打包 HFSX。载体是 `/data` 里的一个**钉住文件**（f2fs pin），内核按 extent 表只读
访问该文件自己的物理块。

参考实现：
- `UniXNU/ShengUfs`（官方参考机型 sheng，SM8550）——控制器接管 + 窗口发布
- `data-a-live/tools/pinfile` + `xnu/patches/0088-fuxi-extent-root.patch`——钉住文件与 /chosen extent 协议
- `UniXNU/scripts/unixnu/{udif,userdata}.py`——UDIF 解码与 SHNGROOT 镜像拼装（官方已有）

## 1. SM8850 实测硬件事实（来自 device-dump/live.dts）

| 资源 | 值 | 出处 |
| --- | --- | --- |
| UFS 控制器 | `ufshc@1d84000`：`ufs_mem 0x1d84000/0x3000`、`ice 0x1d88000/0x18000`、`mcq_sqd 0x1da5000/0x2000`、`mcq_vs 0x1da4000/0x10` | live.dts:13286 |
| UFS PHY | `ufsphy_mem@1d80000`：`0x1d80000/0x2000` | live.dts:12327 |
| GCC | `clock-controller@100000` → `0x00100000` | live.dts:10324 |
| apps SMMU | `apps-smmu@15000000`，UFS stream **0x60** | live.dts:47012、`iommus = <0x6b 0x60 0x00>` |
| 中断 | DT `interrupts = <0 0x109 4>`（265）；`/proc/interrupts` 曾读到 297 | live.dts:13291，待复核 |
| 时钟名 | core_clk 0x9b、bus_aggr_clk 0x01、iface_clk 0x9a、core_clk_unipro 0xaa、core_clk_ice 0x9e、ref_clk 0x34/0x04、tx_lane0 0xa8、rx_lane0 0xa4、rx_lane1 0xa6 | live.dts:13296 |
| 复位/电源 | `resets = <0x47 0x19>`、`power-domains = <0x47 0x03>` | live.dts |
| 已观测 | bootloader 已把 UFS 链路拉好；SMMU SID 0x60 直通；`boot_b` = sde57（LUN 4） | 早前真机探测 |

## 2. ShengUfs 与 SM8850 的差异（移植项）

`tree/scripts/vendor/ShengUfs/GccUfs.h` 里已有：

```c
#define GCC_BASE     0x00100000ULL
#define UFS_HC_BASE  0x01d84000ULL
#define UFS_HC_SIZE  0x3000ULL
```

与 SM8850 实测**基址一致**（控制器/PHY/GCC/SMMU 全部对上）。需要核对的是寄存器偏移：

- [ ] **MCQ**：SM8850 的 `ufshc` 节点带 `mcq_sqd`/`mcq_vs`（UFSHCI 4.0 multi-circular queue）。
      ShengUfs 走 legacy UTRL/UTRD（轮询读 `0x58` doorbell）。必须先确认 bootloader 留下的
      是 legacy 还是 MCQ 模式：读 `HCS`(0x30)/`HCE`(0x34)/`CAP`(0x00) 与 `MCQ` 相关寄存器。
      若是 MCQ，要么在驱动里切回 legacy（写 HCE → 重置 → 重新初始化），要么实现 MCQ 队列。
- [ ] **GCC 偏移**：`0x77004/0x77018/0x77024/0x7709c…` 这些来自 `gcc-sm8550.c`；SM8850 的
      分支/门控偏移不同，需要按 SM8850 时钟驱动逐项核对（core/ice/unipro/aggre_ufs_phy_axi）。
- [ ] **ICE**（inline crypto，0x1d88000）：我们**不碰**——按原始块读，绕过加密层。
- [ ] **中断**：ShengUfs 是轮询实现，不依赖 GIC；IRQ 号仅用于诊断。

## 3. 载体设计：manifest 放在钉住文件里

复用官方 `./unixnu build userdata`（`scripts/unixnu/userdata.py`）生成的 SHNGROOT 镜像：

```
0x000000  manifest（"SHNGROOT", u32 version=1, u32 count, u64 image_bytes,
           count × {char name[32], u64 offset, u64 size, u32 block_size=512,
                    u32 flags(1=只读), u8 sha256[32], 40 reserved}
           + 0..4063 的 SHA-256），零填充到 1 MiB
0x100000  窗口 "OS"        = OS 磁盘镜像原始字节（udif 解码后的 os_disk.img）
....      窗口 "SystemOS"  = Cryptex1,SystemOS 原始 APFS 镜像
```

把这个整文件写进 f2fs 的钉住文件，于是**窗口偏移就是文件偏移**，驱动只需把
「文件偏移 → 分区物理字节」按 extent 表换算：

```
physical(off) = extent[i].physical + (off - extent[i].logical)     // off 落在 extent i 内
```

pinfile 的 JSON 正好给出这个表（字节、分区相对）：

```json
{"file": "...", "size": N, "extents": [[logical, physical, length, flags], ...]}
```

转成 data-a-live 已验证的 `/chosen` 协议（u64 三元组，4 KiB 单位）：

```
/chosen/pudding-root-extents = [文件块, 分区块, 块数] × N
/chosen/pudding-root-blocks  = 文件块总数
```

## 4. 内核侧改动清单

- [ ] `NativeUfs` 移植到 SM8850：改 `GccUfs.h` 偏移、确认 legacy/MCQ、保留 SMMU 0x60 接管。
- [ ] 新增 extent 根：读 `/chosen/pudding-root-extents`，把文件偏移翻译成物理块
      （参考 `0088-fuxi-extent-root.patch` 与 ShengUfs 的 `RootWindowRead.h`）。
- [ ] `RootLayout` 变体：从**文件偏移 0** 读 SHNGROOT manifest，而不是 userdata 分区首块；
      窗口 offset 视为文件内偏移，读取时经 extent 翻译。
- [ ] 发布 `IOMedia`：每个窗口一个 IOMedia（`OS`、`SystemOS`），带卷 UUID 供 `root-matching`。
- [ ] 根卷匹配：`[payload.adt] root_match_volume_uuid = "04769D26-2CA0-4825-B443-E2E5F88300F2"`
      （= OS 卷 `DawnUpdate21H461.J120J121J207J208OS` 的 UUID，sheng 用的也是它）。
- [ ] Data 卷：`packed_data_ramdisk = true`（负载里带 Data 种子）+ `persistent_data`，
      持久窗口放在钉住文件末尾（写路径只能用 `hostWrite4k`，且被 extent 表限制）。
- [ ] 启动参数：`native-ufs-root=1`、`-apfs_shared_datavolume`，去掉现在的 `rd=puddingrd0`。
- [ ] 安全边界：驱动任何写操作前必须校验目标落在 extent 表内（pinfile `inside_one_extent` 的同款检查）。

## 5. 作业顺序

1. 本地生成 SHNGROOT 镜像（`./unixnu build userdata`，Linux 上走 `udif.py`，不需要 macOS）。
2. 真机：`pinfile create … 16384` → `pinfile rawwrite` → `pinfile extents --json`。
3. `/chosen` 注入 extent 三元组（改 ADT 生成，或在设备脚本里注入）。
4. 内核编入 extent 根 + SM8850 的 ShengUfs，`rd` 去掉，观察根卷挂载。
5. 失败回滚：`rm /data/local/tmp/iosroot.img`，安卓无感。
