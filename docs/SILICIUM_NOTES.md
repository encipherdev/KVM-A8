# Mu-Silicium Porting Notes for Samsung Galaxy Tab A8 (`SM-X205`)

Notes collected during KVM bringup for future bare-metal UEFI (`Project-Silicium/Mu-Silicium`) porting on `SM-X205`.

## SoC & Boot Facts
- **Model:** Samsung Galaxy Tab A8 (`SM-X205`, codename `gta8`)
- **SoC:** Unisoc Tiger T618 (`ums512_25c10`)
  - 2x ARM Cortex-A75 (`r3p1`) + 6x ARM Cortex-A55 (`r1p0`)
  - ARMv8.2-A, GICv3
- **Boot Exception Level:** `EL2` (`CPU: All CPU(s) started at EL2`)
- **Samsung RKP / Hypervisor:** None present.
- **Boot Image Format:** Android `boot.img` header v2, `PAGESIZE=2048`, `NAME=SRPUI28B006`, `CMDLINE="console=ttyS1,115200n8"`, `DTB_SZ=163537`.
  - Must be packed with `magiskboot` (or exact Samsung/Spreadtrum `mkbootimg` + AVB/VBMETA layout); standard AOSP `mkbootimg` drops to Odin (`04e8:685d`).

## Display & Backlight
- **DRM Driver:** `sprd_drm` / `sprd_dpu` + `sprd_dsi`
- **Panel Resolution:** `1200x1920` (portrait, 60 Hz, `pclk=169956`, `hfront=48`, `hsync=16`, `hback=48`, `vfront=205`, `vsync=2`, `vback=32`)
- **Bootloader Logo Framebuffer:** Reserved at `0x9e000000` (`size=0x9e4000`, freed by `sprd_drm` on first modeset). This is the pre-initialized simple-framebuffer address usable for early UEFI `RamFb`/SimpleFb GOP before native DPU init.
- **Backlight:** `sprd_backlight` under `20400000.dsi` (`0..255`).

## Storage & Peripherals
- **eMMC:** `mmcblk0` (`userdata` = `mmcblk0p56`, `boot` = `mmcblk0p40`).
- **USB:** `musb-hdrc.0.auto` (Mentor Graphics MUSB).
- **Touchscreen:** Novatek `NVT-ts` on `spi2.1` (`nt36523b_qc_inx_fw.bin`).
- **Audio:** Awinic `aw882xx` (`i2c 3-0034..0037`).
- **PMIC / Fuel Gauge:** `sc27xx-fgu` / `sprd_wdt` (hardware watchdog `timeout=40s`).

## Main Challenges for Native Windows on ARM
1. **No Unisoc T618 Windows ARM64 Drivers:** No `.sys` drivers exist for Unisoc eMMC/SDHCI, `sprd_dpu`, `musb`, `NVT-ts`, or Mali-G52.
2. **ACPI Tables Required:** Must author `MADT` (GICv3), `GTDT`, `FADT`, `MCFG`/`DSDT` for `ums512` from scratch in `Mu-Silicium`.
3. **Watchdog (`sprd_wdt`):** Hardware watchdog resets the tablet if not petted or disabled during UEFI/early boot.
