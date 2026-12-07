# UniXNU pudding

English | [简体中文](README.zh.md)

Device support for Xiaomi 17, codename `pudding` (p11u family), with Qualcomm
SM8850 (Snapdragon 8 Elite Gen 5). The device profile selects the
`ipados-17.7.11-21H461` OS profile in [UniXNU](https://github.com/UniXNU/UniXNU).

> **Status: active bring-up milestone (2026-12-07).** RAM-only `fastboot boot`
> on a live Xiaomi 17 (`pudding`) reaches **iPadOS 17.7.11 (`21H461`) "Hello"
> and directly into `SpringBoard` (Skip Setup)** with **8-core Oryon SMP + SGI 1
> IPI**, **SCMI PDP0/PDP1 CPUFreq + 85°C TSENS thermal cap**, **Synaptics S3910P
> SPI/GPI touch + edge swipe**, and **PMK8850/TLMM physical buttons** all
> hardware-verified. No partitions, slots, or GPT are modified.

The layout follows [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) and
[UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common).

## Device

| Item | Value |
| --- | --- |
| Device | Xiaomi 17, codename `pudding`, p11u family |
| SoC | Qualcomm SM8850, eight Oryon cores (`6 perf + 2 prime`) |
| Memory | 16 GB (live `MemTotal` 15,447,504 kB) |
| Display | 1220x2656, DSC video mode (`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`), 60/90/120 Hz |
| Storage | UFS (read-only 668-extent pinned root + pinned-tail persistent log ring) |
| Touch | Synaptics S3910P (`S3910VA0A0-15.20`) on QUP4 SE0 SPI/GPI DMA (multi-sourced family) |
| Buttons | PMK8850 SPMI v8 PON (`power`, `vol-`) + TLMM GPIO 101 (`vol+`) |
| GPU | Adreno 840v2, chip ID `0x44050a01` |
| OS profile | `ipados-17.7.11-21H461` |

## Hardware Milestones (2026-12-06 — 2026-12-07)

All tests were executed as single RAM-only `fastboot boot` runs with clean return
to Android `_a` and zero-wrap persistent logs (details and SHA-256 ledger in
[docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)):

| Milestone | Candidate | Verified Hardware Result |
| --- | --- | --- |
| 1. Zero-crash iPadOS 17.7.11 "Hello" | `e572dbba` | 0 crashes OS-wide (`[PUCRASH-*]=0`), `94` accepted display swaps (`rej=0`), user confirmed "Hello" screen |
| 2. Batch 1+2 Full Peripheral Pass | `eec46e74` | 8-core Oryon SMP (`online=8`, `fail=0`, `ipi=4746/4744` via SGI 1), SCMI PDP0/PDP1 Method 2 CPUFreq + 85°C TSENS cap (`54.0°C` steady), Synaptics S3910P touch + `FromEdgeTip` edge swipe + PMK8850/TLMM buttons interactively verified |
| 3. Skip Setup + `@3x` SpringBoard | `a0ad1296` | `pudding_skip_setup=1` writes UniXNU's 5 XML plists + no-auto-dim (`0` `Setup.app` launches, straight into `SpringBoard[27]`), 85°C cap (`80.3–83.0°C` under load), single-line touch logs (`4129 reports, 0 errors`), RAM-only `iPhone11,2` ADT boundary characterized |

## Structure

| Path | Contents |
| --- | --- |
| `board.toml` | Device configuration and component selection |
| `porting.toml` | Subsystem inputs, findings, evidence and completion criteria |
| `feeds.toml` | Pinned SoC source |
| `configs/pudding_defconfig` | Device kernel settings |
| `dts/pudding.dts` | Memory, CPU selection, and peripheral configuration |
| `patches/xnu/series` | Board XNU patches (`0001`–`0005`) |
| `proprietary-files.txt` | Firmware input paths |
| `package/` | Device policy, display, input, and diagnostics |
| `drivers/` | Board drivers (`PuddingWatchdog`, `PuddingAksCallbacks`) |
| `device-dump/` | Captured validation fixtures and test notes |
| `scripts/` | UFS/APFS, verified-root, `/private/var` overlay & Skip Setup, Legacy display probe, 8-core SCMI CPUFreq, Synaptics touch, buttons, and 21H461 HID tooling |
| `docs/` | Live bring-up ledger ([BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)), storage, and Caches/tmpfs notes |
| `unixnu.lock` | Resolved source revisions |
| `AGENTS.md` | Agent and maintainer instructions |
| `local.toml.example` | Local path overrides template |

## Current State & Roadmap

- **Verified working (RAM-only)**:
  - **Storage & `/private/var`**: Read-only BSD UFS pinned-file root (`bsd/dev/pudding_ufs.c`), zero-wrap pinned-tail log ring, writable tmpfs `/private/var` overlay (`scripts/pudding_var_overlay_mount.c`) with `/private/var/mobile/tmp` `501:501 01777`, lite `disabled.plist`, and opt-in `pudding_skip_setup=1`.
  - **Display**: `GopFramebuffer` + `scripts/pudding_legacy_display_probe.cpp` (`1220x2656`, `@2x` or `@3x` unit scale, continuous userland swaps).
  - **CPU / SMP / Thermal**: 8-core Oryon SMP (`Aff2` mask `0xffffff`, PoC `dc civac`, GICv3 SGI 1 IPI) + `scripts/pudding_cpu.c` / `scripts/pudding_cpu_idle.c` (SM8850 SCMI PDP0/PDP1 Method 2 fast-channel governor + 85/95/100°C TSENS cap + 600ms input boost).
  - **Input**: `scripts/pudding_hid_input.cpp` (21H461 `IOHIDDevice` + `FromEdgeTip` edge swipe) + `scripts/pudding_touch.c` (Synaptics S3910P QUP4 SE0 GPI DMA SPI + RPMh v4.3 `L4I_E0`) + `scripts/pudding_keys.c` (PMK8850 SPMI v8 PON + TLMM GPIO 101).
  - **KeyStore**: `drivers/PuddingAksCallbacks.cpp` (`sheng-aks=1`, `offline-key-events=1`, `offline-keystore=0`).
- **Next — Batch 3 (planned)**:
  - PMK8850 SPMI RTC (`rtc@6100`), `BQ27z561@55` fuel gauge (`QUP1 I2C @ 0x0a94000`) + `IOPMPowerSource`, `AppleARMBacklight` + DSI0 Video Mode (`p3_42_02_0a_mp_dsc_vhm`) DCS `0x51` brightness, and optional DWC3 (`0x0a600000`) USB CDC live serial log.
- **Later — Batch 4 (planned)**:
  - Adreno 840 GPU / Metal acceleration, dual `CS35L43` (`0x40`/`0x42`) ADSP speaker audio, Wi-Fi, and persistent paired APFS Data volume.
- **Packaging notes**:
  - `feeds.toml` still carries `REQUIRED_SOC_COMMIT` until `UniXNU-sm8850-common` is published; the pudding UEFI fork (`Platforms/Xiaomi/puddingPkg`) is also not published yet.

## Hardware Notes

- TLMM real base is `0x0f100000`; the vendor DT value `0x0f000000` hangs the bus.
- GIC redistributor base is `0x17080000` (stride `0x40000`); SM8850 cross-CPU IPI uses SGI 1 (`1ULL << 24`).
- SM8850 CPUFreq uses SCMI-over-PDP (`0x19980000` / `0x1a980000`, SRAM `0x81f08000`), not SM8550 EPSS.
- UFS `sdX` indices swap between boots; match partitions by GPT label.
- MDSS register reads without clocks reset the block; live panel is `1220x2656` DSC video mode (`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`).

Details and evidence live in [porting.toml](porting.toml) and [docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md).

## Development Record

Maintain [porting.toml](porting.toml) with every subsystem change. It records
hardware, configuration, procedures, findings, evidence and completion criteria.
The documentation site renders it once the device is published. Maintainers and
agents follow the [same guide](https://unixnu.com/porting/records). The required
`Porting record` CI check validates structure, component coverage and updates to
findings or evidence for changed code.

## Build

Run these commands from the UniXNU checkout:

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

Outputs are under `out/pudding/ipados-17.7.11-21H461/pudding/`. Clean release
builds still require publishing the SM8850 SoC feed and pudding UEFI fork.

## Documentation

- [Live bring-up ledger](docs/BRINGUP_STATUS.md)
- [Porting](https://unixnu.com/porting/)
- [Device repository specification](https://unixnu.com/porting/device-repository)
- [Device tree specification](https://unixnu.com/porting/device-tree)
- [Component catalog](https://unixnu.com/reference/components)
- [Migration](https://unixnu.com/porting/migration)
- [Building](https://unixnu.com/building)

Report build results and device boot, storage, display, input, and GPU
observations separately, with source revisions and commands.

## License

[BSD-2-Clause-Patent](LICENSE).
