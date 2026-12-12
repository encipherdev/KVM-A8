# Reproducing KVM-A8 (Alpine + `/dev/kvm` + Windows 11 ARM64)

## Hardware & Environment
- **Device:** Samsung Galaxy Tab A8 (`SM-X205`, Unisoc T618 `ums512_25c10`, 2x Cortex-A75 + 6x Cortex-A55, ~2.4 GiB usable RAM)
- **Boot state:** All CPUs start at `EL2` (`CPU: All CPU(s) started at EL2`), no Samsung RKP hypervisor.
- **Storage layout:** `/dev/mmcblk0p40` = `boot`, `/dev/mmcblk0p56` = `userdata` (formatted `ext4`, mounted at `/mnt/userdata`).
- **Important:** `boot.img` **must** be repacked with `magiskboot` using the original `boot_backup.img` header/DTB; AOSP `mkbootimg` drops the tablet into Odin mode (`04e8:685d`).

---

## 1. Build the Kernel

```bash
cd /path/to/KVM-A8
export ARCH=arm64
export CROSS_COMPILE=/path/to/aarch64-linux-android-4.9/bin/aarch64-linux-android-
export PATH=/path/to/clang-r487747c/bin:${PATH}
export BSP_BUILD_FAMILY=sharkl5Pro BSP_BUILD_ANDROID_OS=y

make -C "$(pwd)" O="$(pwd)/out" BSP_BUILD_DT_OVERLAY=y \
  LLVM=1 HOSTCC=gcc HOSTLD=ld ARCH=arm64 \
  CLANG_TRIPLE=aarch64-linux-gnu- HOSTLDFLAGS="-lyaml" \
  KCFLAGS="-Wno-error" KBUILD_SYMTYPES=1 -j$(nproc) Image
```

## 2. Build Alpine Initramfs & Repack `boot.img`

1. Extract `alpine-minirootfs-3.21.10-aarch64.tar.gz` into `initramfs/`.
2. Include `busybox-extras` (for `telnetd`) and copy `alpine_kvm/init` to `initramfs/init` (`chmod +x`).
3. Pack `initramfs.cpio.gz`:
   ```bash
   cd initramfs && find . | cpio -H newc -o | gzip -9 > ../initramfs.cpio.gz
   ```
4. Repack `boot.img` using `magiskboot`:
   ```bash
   magiskboot unpack boot_backup.img
   cp out/arch/arm64/boot/Image kernel
   cp initramfs.cpio.gz ramdisk.cpio
   magiskboot repack boot_backup.img boot_alpine_kvm.img
   gzip -1 -c boot_alpine_kvm.img > boot_alpine_kvm.img.gz
   ```
5. Flash to `/dev/mmcblk0p40` (via OrangeFox/TWRP `adb` or existing telnet session) and reboot (`echo 1 > /proc/sys/kernel/sysrq && echo b > /proc/sysrq-trigger`).

## 3. Host Networking (Arch Linux PC)

When the tablet boots, USB RNDIS enumerates (`idVendor=18d1, idProduct=4ee2, Product=TabA8-KVM`). Configure the host interface and NAT:

```bash
sudo nmcli device set enp6s0f3u1 managed no
sudo ip addr add 192.168.77.1/24 dev enp6s0f3u1
sudo ip link set enp6s0f3u1 up
sudo sysctl -w net.ipv4.ip_forward=1
```

Connect to the tablet via:
```bash
telnet 192.168.77.2 23
```

## 4. Alpine Chroot + QEMU + Swap on `/mnt/userdata`

On the tablet (`telnet 192.168.77.2`):
1. Extract `alpine-minirootfs-3.21.10-aarch64` to `/mnt/userdata/alpine_root`, bind-mount `/proc`, `/sys`, `/dev`, `/dev/pts`, and `/mnt/userdata` -> `/mnt/userdata/alpine_root/mnt`.
2. Inside chroot, install packages:
   ```sh
   apk update
   apk add qemu-system-aarch64 qemu-img aavmf wimlib gcc musl-dev libdrm-dev
   ```
3. Create 2 GB swapfile + 12 GB disk:
   ```sh
   dd if=/dev/zero of=/mnt/userdata/swapfile bs=1M count=2048
   chmod 600 /mnt/userdata/swapfile && mkswap /mnt/userdata/swapfile && swapon /mnt/userdata/swapfile
   chroot /mnt/userdata/alpine_root qemu-img create -f qcow2 /mnt/win11.qcow2 12G
   ```

## 5. Preparing Windows 11 ARM64 (`tiny11a64`) Boot Disk

`AAVMF`'s `UdfDxe` exposes ISO9660/UDF CDs with `VenMedia(UDF)`, which `cdboot.efi` fails on with `0xc0000225`. Instead, extract `efi/`, `boot/`, `bootmgr.efi`, and `sources/boot.wim` onto a 700 MB MBR FAT32 disk image (`/mnt/userdata/bootdisk.img` with a non-zero 4-byte MBR disk signature at offset `440`), and extract `bootmgfw.efi` from `boot.wim` (`wimextract boot.wim 1 /Windows/Boot/EFI/bootmgfw.efi`) to `/efi/boot/bootaa64.efi`.

## 6. Running QEMU + KVM + `drm_vnc`

Important flags:
- `-M virt,gic-version=3,its=off` (required by host GICv3 without ITS)
- `-cpu host` (**do NOT pass `pmu=off`**, as Windows `bootmgfw.efi` executes `mrs x8, pmccntr_el0`)
- `-device ich9-ahci,id=ahci` + `-device ide-hd` for `win11.qcow2` during **Phase 1 Setup** (`boot.wim` has native `storahci.sys`; NVMe hangs on `stornvme.sys` without MSI-X when `its=off`)
- `-device usb-storage,drive=hd0,removable=off,bootindex=1` for `win11.qcow2` in **Phase 2+ / OOBE / Desktop** (`AAVMF` lacks an AHCI DXE driver, so UEFI boots installed `win11.qcow2` via `usb-storage`)
- `-netdev user,id=net0 -device e1000e,netdev=net0` for native Windows 11 ARM64 internet access (use `set_link e1000e.0 off` in QEMU monitor during OOBE to skip Windows Update/MSA)
- `-display vnc=0.0.0.0:0,share=force-shared`
- Touchscreen (`NVT-ts` / `sec_touchscreen` on `/dev/input/event1`): extract `nt36523b_qc_inx_fw.bin` from `super` (`vendor` partition) into `/lib/firmware/` and symlink `/vendor/firmware -> /lib/firmware`; `drm_vnc` forwards touch events via VNC `PointerEvent`.

```sh
cp -n /usr/share/AAVMF/AAVMF_VARS.fd /mnt/AAVMF_VARS.fd
chroot /mnt/userdata/alpine_root sh -c "
  nohup qemu-system-aarch64 \
    -M virt,gic-version=3,its=off -accel kvm -cpu host \
    -m 1536 -smp 4 \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/AAVMF/AAVMF_CODE.fd \
    -drive if=pflash,format=raw,file=/mnt/AAVMF_VARS.fd \
    -device ramfb \
    -device qemu-xhci -device usb-kbd -device usb-tablet \
    -drive file=/mnt/bootdisk.img,if=none,id=bd0,format=raw \
    -device virtio-blk-pci,drive=bd0,bootindex=1 \
    -device ich9-ahci,id=ahci \
    -drive file=/mnt/win11.qcow2,if=none,id=hd0,format=qcow2 \
    -device ide-hd,drive=hd0,bus=ahci.0 \
    -drive file=/mnt/tiny11a64.iso,media=cdrom,if=none,id=cd0 \
    -device usb-storage,drive=cd0 \
    -display vnc=0.0.0.0:0,share=force-shared \
    -monitor tcp:0.0.0.0:4444,server,nowait \
    -serial tcp:0.0.0.0:4445,server,nowait \
    >/mnt/qemu_stdout.log 2>&1 &
"
```

Compile and run `drm_vnc` to display QEMU on the tablet screen (`/dev/dri/card0`):
```sh
chroot /mnt/userdata/alpine_root sh -c "
  gcc -O2 /root/drm_vnc.c -I/usr/include/libdrm -ldrm -o /root/drm_vnc
  nohup /root/drm_vnc 127.0.0.1 5900 >/mnt/drm_vnc.log 2>&1 &
"
```

From the PC:
```bash
vncviewer 192.168.77.2:5900
```
