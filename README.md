# KVM-A8: Samsung Galaxy Tab A8 (`SM-X205`) `/dev/kvm` + Alpine Linux + Windows 11 ARM64

Hardware-accelerated KVM virtualization (`EL2`) on the **Samsung Galaxy Tab A8 (`SM-X205`, Unisoc T618 `ums512_25c10`)**, booting **Alpine Linux aarch64** from `boot.img` initramfs and running **Windows 11 ARM64 (`tiny11a64`)** inside **QEMU 9.1.2 + KVM**, rendered directly to the tablet's DSI display (`/dev/dri/card0`) via a custom double-buffered DRM dumb-buffer VNC client (`drm_vnc`).

Based on [TabA8-Extended-Kernel](https://github.com/ismail-demirbas/TabA8-Extended-Kernel) (`gta8xx_eur_open_defconfig`, Linux `4.14.199` / `uname -r` `5.10.200`).

---

## Key Kernel Fixes Implemented

1. **Fixed `kvm_ksym_ref` stack-address bug ([`arch/arm64/include/asm/kvm_asm.h`](arch/arm64/include/asm/kvm_asm.h)):**
   - Changed `val = phys_to_virt((u64)&val - kimage_voffset);` to `val = phys_to_virt((u64)val - kimage_voffset);`.
   - Without this fix, `__kvm_hyp_vector` resolved to a stack pointer instead of the aligned hyp vector table, preventing `Hyp mode initialized successfully` and `/dev/kvm` creation.
2. **Fixed `S1PTW` on Read-Only Memslots ([`virt/kvm/arm/mmu.c`](virt/kvm/arm/mmu.c)):**
   - On ARMv8, a Stage-2 translation fault during a Stage-1 page table walk (`S1PTW=1`) sets `WnR=1` if the triggering guest instruction was a store (e.g. `stp` in `AAVMF_CODE.fd`).
   - Linux 4.14 `kvm_handle_guest_abort()` and `user_mem_abort()` treated `S1PTW` on `KVM_MEM_READONLY` (`AAVMF_CODE.fd` flash) as a write fault and sent it to `io_mem_abort()`, causing QEMU to abort with `Function not implemented` (`ISV=0`).
   - Updated both functions so `kvm_vcpu_dabt_iss1tw(vcpu) && fault_status == FSC_FAULT` on `KVM_MEM_READONLY` maps the page read-only in Stage-2 instead of trapping to `io_mem_abort()`.
3. **Bypassed Samsung U-Boot `skip_initramfs` ([`init/initramfs.c`](init/initramfs.c)):**
   - Allows booting an Alpine Linux `initramfs` directly from `boot.img` without mounting Android `/vendor` (avoiding prebuilt `mali_gondul.ko` struct `mm_struct` ABI panics when `CONFIG_KVM=y` is enabled).
4. **KVM & Virtualization Config ([`arch/arm64/configs/gta8xx_eur_open_defconfig`](arch/arm64/configs/gta8xx_eur_open_defconfig)):**
   - Enabled `CONFIG_VIRTUALIZATION=y`, `CONFIG_KVM=y`, `CONFIG_VHOST_NET=y`.

---

## Repository Additions

- [`alpine_kvm/init`](alpine_kvm/init): Alpine `initramfs` PID 1 script (mounts `/proc`, `/sys`, `/dev`, `/dev/pts`, `configfs`, `/dev/mmcblk0p56` -> `/mnt/userdata`, brings up USB RNDIS gadget `192.168.77.2/24`, starts `telnetd` on port `23`).
- [`alpine_kvm/drm_vnc.c`](alpine_kvm/drm_vnc.c): Lightweight double-buffered Linux DRM dumb-buffer VNC client for `/dev/dri/card0` (`1200x1920`, rotated 90° CW for landscape QEMU output, forces `0xff` alpha for Unisoc `sprd_dpu`).
- [`docs/REPRODUCE.md`](docs/REPRODUCE.md): Full step-by-step reproduction guide (kernel build, `magiskboot` repack, Alpine rootfs, Windows 11 ARM64 boot disk & QEMU flags).
- [`docs/SILICIUM_NOTES.md`](docs/SILICIUM_NOTES.md): Hardware & bringup notes for future `Mu-Silicium` UEFI porting on `SM-X205` (Unisoc T618).
