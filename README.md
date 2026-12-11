# UniXNU pudding

English | [简体中文](README.zh.md)

Device support for Xiaomi 17, codename `pudding` (p11u family), with Qualcomm
SM8850 (Snapdragon 8 Elite Gen 5). The device profile selects the
`ipados-17.7.11-21H461` OS profile in [UniXNU](https://github.com/UniXNU/UniXNU).

> **Status: major hardware milestones achieved (2026-12-11).** Single RAM-only
> `fastboot boot` on a retail Xiaomi 17 (`pudding`) reaches **iPadOS 17.7.11
> (`21H461`) `SpringBoard` desktop (Simplified Chinese default)** with
> **Adreno 840v2 GPU Metal hardware acceleration** (live frosted glass, 1024 MiB
> buffer pool, DCVS `160–1200 MHz`), **SM8850 DPU v13.0 zero-copy 120.0 FPS
> hardware scanout with GPU→DPU fence synchronization** (zero flicker, zero CPU
> copies, zero SMMU faults), **real DSI0 OLED hardware brightness**, **BQ27z561
> battery + PMK8850 RTC**, **8-core Oryon SMP + SCMI CPUFreq**, **Synaptics
> S3910P SPI/GPI touch + PMK8850/TLMM buttons**, and **WCN7860 Peach v2 Wi-Fi
> full 16-phase bring-up + live iOS 17 `wifid` scanning**. No partitions, slots,
> or GPT are modified.

The layout follows [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) and
[UniXNU-sm8550-common](https://github.com/UniXNU/UniXNU-sm8550-common).

## Device

| Item | Value |
| --- | --- |
| Device | Xiaomi 17, codename `pudding`, p11u family |
| SoC | Qualcomm SM8850, eight Oryon cores (`6 perf + 2 prime`) |
| Memory | 16 GB (live `MemTotal` 15,447,504 kB) |
| Display | 1220x2656 OLED, DSC video mode (`qcom,mdss_dsi_p3_42_02_0a_mp_dsc_vhm`), **120.0 Hz DPU zero-copy scanout + DSI0 DCS `0x51` brightness** |
| Storage | UFS (read-only 668-extent pinned root + pinned-tail persistent log ring) |
| Touch | Synaptics S3910P (`S3910VA0A0-15.20`) on QUP4 SE0 SPI/GPI DMA (multi-sourced family) |
| Buttons | PMK8850 SPMI v8 PON (`power`, `vol-`) + TLMM GPIO 101 (`vol+`) |
| Power / Clock | BQ27z561 (`QUP1 I2C @ 0x0a94000`) + `IOPMPowerSource`, PMK8850 SPMI RTC (`0x6100`) |
| GPU | Adreno 840v2 (`0x44050a31`, Gen8.2.1, UBWC 6.0, GMU + HFI + ZAP PAS 13 + Metal/Turnip) |
| Wi-Fi | Qualcomm WCN7860 Peach v2 (`PCIe0 17cb:110e`, SMMU `SID 0x1401`) |
| OS profile | `ipados-17.7.11-21H461` |

## Hardware Milestones (2026-12-06 — 2026-12-11)

All tests were executed as single RAM-only `fastboot boot` runs with clean return
to Android `_a` and zero-wrap persistent logs (details and SHA-256 ledger in
[docs/BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)):

| Milestone | Candidate | Verified Hardware Result |
| --- | --- | --- |
| 1. Zero-crash iPadOS 17.7.11 "Hello" | `e572dbba` | 0 crashes OS-wide (`[PUCRASH-*]=0`), `94` accepted display swaps (`rej=0`), user confirmed "Hello" screen |
| 2. Batch 1+2 Full Peripheral Pass | `eec46e74` | 8-core Oryon SMP (`online=8`, `fail=0`, SGI 1 IPI `4746/4744`), SCMI PDP0/PDP1 CPUFreq + 85°C TSENS cap (`54.0°C` steady), Synaptics S3910P touch + `FromEdgeTip` edge swipe + PMK8850/TLMM buttons |
| 3. Skip Setup + `@3x` SpringBoard | `a0ad1296` | `pudding_skip_setup=1` boots directly into `SpringBoard[27]` (`0` `Setup.app` launches), `4129` touch reports (`0` errors) |
| 4. Adreno 840v2 Metal Live | `640cf11d` | Late-staged `AGXAccelerator` (`21H461 IOAcceleratorES`) + `NGPUADD2` Turnip/Metal bundle + ZAP PAS 13 (`chip 44050a31`); `backboardd` renders live frosted glass (毛玻璃), 0 GPU hangs/faults |
| 5. Break 5s Wall + WCN7860 16-Phase Scan | `d9f36b8a` | Zero-collision `PuddingBacklight <-> AppleARMBacklight` claims `com.apple.libEDR` (ending 5.000 s/frame stall); WCN7860 passes cold calibration + all 16 phases, scanning 18 live APs and publishing `en0` |
| 6. Native 120.0 FPS DPU Zero-Copy + DSI0 Brightness | `de36a16e` | SM8850 DPU v13.0 (`MDSS 0xd0000000`, `ctl0 -> intf1`, `vig0+vig1`, `apps_smmu` bank 2): `3,851` swaps / `0` CPU copies / `0` faults / locked `+8 ms` (120.0 FPS), real DSI0 DCS `0x51` OLED brightness, 1024 MiB GPU pool (`0 ENOMEM`) |
| 7. Flicker-Free 120 FPS + Simplified Chinese | `ebd231e6` | GPU→DPU fence sync (`pandora_gpu_wait(pandora_gpu_issued())`) waited on `6,680 / 6,900` frames (`gmax=11.6 ms`, `gto=0`), eliminating top-of-screen motion flicker (`7,153` swaps, 0 faults); Simplified Chinese default locale verified |
| 8. Live iOS 17 `wifid` + 19 On-Demand Scans | `4e735228` | ADT `/arm-io/wlan` + `/chosen/mac-address-wifi0` + `IO80211Interface` + iOS 17 `Apple80211` ioctls launch `wifid` (`pid=43`) and `wifip2pd` (`pid=207`) with `0` crashes for 8.3 min; `wifid` drives 19 live WCN7860 scans (`20–32` APs each) and reads results via `SIOCGA80211`; `15,000+` zero-copy frames / `19,344` GPU fences |

## Structure

| Path | Contents |
| --- | --- |
| `board.toml` | Device configuration and component selection |
| `porting.toml` | Subsystem inputs, findings, evidence and completion criteria |
| `feeds.toml` | Pinned SoC source |
| `configs/pudding_defconfig` | Device kernel settings |
| `dts/pudding.dts` | Memory, CPU selection, and peripheral configuration |
| `patches/xnu/series` | Board XNU patches (`0001`–`0005`) |
| `proprietary-files.txt` | Firmware input paths & SHA-256 hashes (no blobs redistributed) |
| `package/` | Device policy, display, input, and diagnostics |
| `drivers/` | Board drivers (`PuddingWatchdog`, `PuddingAksCallbacks`) |
| `device-dump/` | Captured validation fixtures and test notes |
| `scripts/` | UFS/APFS, `/private/var` overlay & Chinese/Skip-Setup seeding, SM8850 DPU v13.0 zero-copy scanout, Adreno 840v2 GPU + Metal `AGXAccelerator`, WCN7860 Peach v2 Wi-Fi + `IO80211Interface`, DSI0 backlight + BQ27z561 battery + PMK8850 RTC, DWC3 USB, 8-core SCMI CPUFreq, Synaptics touch, buttons, and 21H461 HID tooling |
| `docs/` | Live bring-up ledger ([BRINGUP_STATUS.md](docs/BRINGUP_STATUS.md)), [Adreno 840v2 porting plan](docs/ADRENO840_PORTING_PLAN.md), storage, and Caches/tmpfs notes |
| `unixnu.lock` | Resolved source revisions |
| `AGENTS.md` | Agent and maintainer instructions |
| `local.toml.example` | Local path overrides template |

## Current State & Roadmap

- **Verified working (RAM-only)**:
  - **Display & Backlight (120.0 FPS Zero-Copy)**: `scripts/pudding_dpu.c` (SM8850 DPU v13.0 `MDSS 0xd0000000`, `apps_smmu SMR 2 -> bank 2`, zero CPU copies, GPU→DPU fence sync eliminating motion flicker) + `scripts/pudding_power_services.cpp` (real DSI0 DCS `0x51` OLED brightness + `PuddingBacklight <-> AppleARMBacklight` `CoreBrightness`/`libEDR` bridge) + `scripts/pudding_legacy_display_probe.cpp`.
  - **GPU / Metal**: `scripts/pudding_gpu.c` (Adreno 840v2 Gen8.2.1 Levels 1–15, GMU/HFI/GX/SQE/AQE/ZAP PAS 13, 1024 MiB pool, 4096 extents, DCVS `160–1200 MHz`), `scripts/pudding_adreno_uc.cpp`, `scripts/pudding_adreno_accel.cpp` (late-staged `AGXAccelerator : IOAcceleratorES`), and vendored MIT `scripts/vendor/adreno/` (`ArmSmmu4K` + `NativeAdrenoABI.h`).
  - **Wi-Fi (`wifid` + WCN7860 Peach v2)**: `scripts/pudding_wifi.c`, `scripts/pudding_wlan.cpp` (`IO80211Interface`, `IO80211Controller`, `IONetworkStack`), and `scripts/vendor/wcn7860/` (ported from [u0er/unixnu-wcn7860-wifidriver](https://github.com/u0er/unixnu-wcn7860-wifidriver) rev 0452 with iOS 17 `Apple80211` ioctl extensions); `wifid` launches cleanly and drives live scans on `en0`.
  - **Power / Clock / USB**: `scripts/pudding_battery.c` (`BQ27z561@55` fuel gauge + PMK8850 SPMI RTC `0x6100` + `PuddingBattery` `IOPMPowerSource`), `scripts/pudding_gpi.{c,h}`, `scripts/pudding_usb.c` + `scripts/vendor/qcomusb/`.
  - **Storage & `/private/var`**: Read-only BSD UFS pinned-file root (`bsd/dev/pudding_ufs.c`), zero-wrap pinned-tail log ring, writable tmpfs `/private/var` overlay (`scripts/pudding_var_overlay_mount.c`) with `zh-Hans-CN` default locale, lite `disabled.plist` (`com.apple.announced`/`com.apple.chronod` fixed), and `pudding_skip_setup=1`.
  - **CPU / SMP / Thermal**: 8-core Oryon SMP (`scripts/vendor/ArmCpu/ArmCpu.cpp`) + `scripts/pudding_cpu.c` / `scripts/pudding_cpu_idle.c` (SM8850 SCMI PDP0/PDP1 Method 2 + TSENS cap + 600 ms input boost).
  - **Input & KeyStore**: `scripts/pudding_hid_input.cpp` + `scripts/pudding_touch.c` (Synaptics S3910P) + `scripts/pudding_keys.c` (PMK8850 PON + GPIO 101) + `drivers/PuddingAksCallbacks.cpp` + `scripts/vendor/AppleKeyStoreState/`.
- **In progress / Next**:
  - Complete end-to-end Wi-Fi Settings SSID rendering, WPA2 association, and DHCP (auditing 21H461's 1228-byte `AppleScanResult` layout).
  - Dual `CS35L43` (`0x40`/`0x42`) ADSP speaker audio and persistent paired APFS Data volume.
- **Packaging notes**:
  - Proprietary Qualcomm GPU & WCN7860 firmware binaries (and generated `scripts/pudding_adreno840_*_fw.h` headers) are intentionally excluded and gitignored; see [proprietary-files.txt](proprietary-files.txt).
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
