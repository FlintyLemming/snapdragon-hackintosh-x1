# Install guide

[简体中文](../zh-CN/install.md) · [繁體中文](../zh-TW/install.md) · **English**

This guide takes you from nothing to a working macOS 27 boot on a Lenovo Yoga Slim 7x. If you're comfortable on the Linux command line, the first full run takes about half a day, mostly spent downloading and compiling.

> [!WARNING]
> - **Only experiment on a spare machine.** These steps modify the partition table and the EFI System Partition (ESP); a mistake can leave the laptop unbootable or lose data.
> - Nothing here writes to firmware partitions or changes **BootOrder**. macOS is started only through a one-time `BootNext`, so the next reboot goes back to your usual OS.
> - The project ships no Apple system files and no vendor firmware. You get the IPSW from Apple yourself; firmware is read from your own Linux / Windows install.

## Contents

1. [Prerequisites](#1-prerequisites)
2. [Backup and a recovery path](#2-backup-and-a-recovery-path)
3. [Partition for macOS](#3-partition-for-macos)
4. [Toolchain, kernelcache and system disk](#4-toolchain-kernelcache-and-system-disk)
5. [Per-machine config (serial and disk)](#5-per-machine-config-serial-and-disk)
6. [Build the bootloader and kernel](#6-build-the-bootloader-and-kernel)
7. [Deploy and boot](#7-deploy-and-boot)
8. [After you reach the desktop](#8-after-you-reach-the-desktop)
9. [Recovery and troubleshooting](#9-recovery-and-troubleshooting)

---

## 1. Prerequisites

### Hardware

| Item | Requirement |
| --- | --- |
| Laptop | Lenovo Yoga Slim 7x Gen 9 (type **83ED**; sold in China as YOGA Air 14s Snapdragon), X1E-78-100. Only the 32 GB model has been tested |
| Storage | At least **100 GB** of unallocated NVMe space for macOS, plus about **60 GB** on the Linux side for build output |
| Optional | An Apple Silicon Mac (to build the GPU Metal plugin, the audio HAL plugin and the video daemon); a USB-C Ethernet adapter (handy for debugging) |

### Software

- Keep **Windows 11** on the Yoga and install an **aarch64 Linux** alongside it (Arch / Omarchy, Ubuntu and Fedora all work), booted by Limine, systemd-boot or GRUB. Every command below runs in that Linux.
- Linux packages: `git`, `clang`, `lld`, `llvm`, `python3`, `make`, `patch`, `gptfdisk` (for `sgdisk`), `efibootmgr`, `rsync`, plus the `uuid` development headers.
- Your machine's firmware in `/lib/firmware` (read locally, never redistributed):
  - `qcom/gen70500_gmu.bin`, `qcom/gen70500_sqe.fw` (GPU, from linux-firmware)
  - `qcom/x1e80100/LENOVO/83ED/` (GPU ZAP, ADSP, CDSP, …, from your distro's X1E support package or extracted from the Windows drivers)
  - `ath12k/WCN7850/hw2.0/` and `qca/` (Wi-Fi / Bluetooth, from linux-firmware)
- The macOS **27.3 (26C60)** UniversalMac IPSW, which is the version this project is tested on. [blacktop/ipsw](https://github.com/blacktop/ipsw) can list the download URL:

```bash
ipsw download ipsw --macos --version 27.3 --urls
```

## 2. Backup and a recovery path

Before anything else, make sure **at least one OS** boots normally through Windows Boot Manager or your Linux bootloader. Then back up the ESP, the GPT and the UEFI boot entries:

```bash
git clone https://github.com/sqlsec/Snapdragon-Hackintosh.git ~/Snapdragon-Hackintosh
```

```bash
cd ~/Snapdragon-Hackintosh && sudo tools/backup-boot.sh
```

The backup goes to `~/boot-backups/<timestamp>/` and includes a `RESTORE.md` with the matching restore commands. **Copy the whole folder to another device.**

## 3. Partition for macOS

1. If BitLocker is on, **suspend BitLocker** first. Then shrink C: in Windows Disk Management to free at least 100 GB.
2. Back in Linux, find the unallocated space:

```bash
sudo sgdisk -p /dev/nvme0n1
```

3. Create two partitions in that space: the APFS partition first, then a **501 MiB** iSC partition right after it. The first 500 MiB of the iSC partition hold the iBootSystemContainer, and the last 1 MiB is reserved for the kernel log ring. The two partitions must be adjacent, with nothing in between. This example gives APFS 100 GiB:

```bash
sudo sgdisk -n 0:0:+100G -t 0:7C3457EF-0000-11AA-AA11-00306543ECAC -c 0:"macOS" /dev/nvme0n1
```

```bash
sudo sgdisk -n 0:0:+501M -t 0:69646961-6700-11AA-AA11-00306543ECAC -c 0:"iSC" /dev/nvme0n1
```

4. Check the table again and note the new partition numbers (`pA` = APFS and `pI` = iSC below):

```bash
lsblk -o NAME,SIZE,PARTTYPENAME,PARTLABEL /dev/nvme0n1
```

> [!NOTE]
> The NVMe driver in the kernel only writes to **these two Apple partitions**, and only inside the safe range computed in step 5. The driver rejects every other write (Windows, Linux, ESP, GPT).

## 4. Toolchain, kernelcache and system disk

The kernel compiler, the Kernel Collection linker and the IPSW tooling all come from [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM). This project expects it at `~/Documents/Github/xnulinux-dvm`; if you put it somewhere else, set `DVM_DIR`.

```bash
git clone https://github.com/Droid-VM/macOS-DroidVM.git ~/Documents/Github/xnulinux-dvm
```

Follow DroidVM's `REPO-LAYOUT.md` for the steps below, switching the IPSW config to 27.3 (26C60):

| Step | DroidVM command | What this project uses |
| --- | --- | --- |
| Build environment | `scripts/setup-env.py toolchain`, `x12377`, `sources` | `toolchains/`, `out/x12377/`, `out/k27/xnu` |
| IPSW inputs | `scripts/product.py inputs` | `out/kc/kc27.bin` (Apple kernelcache), `artifacts/<version>/boot/kernel.macho.trustcache` |
| System disk | `scripts/product.py disk <dir>` | A GPT disk image with an iSC partition and an APFS container |

Write the system disk image into the partitions from step 3 (**check the partition numbers again before writing**):

```bash
sudo losetup -Pf --show macos-disk.img
```

Assuming that printed `/dev/loop0`, and that partition 1 of the image is iSC and partition 2 is APFS:

```bash
sudo dd if=/dev/loop0p2 of=/dev/nvme0n1pA bs=4M conv=fsync status=progress
```

```bash
sudo dd if=/dev/loop0p1 of=/dev/nvme0n1pI bs=4M conv=fsync status=progress
```

```bash
sudo losetup -d /dev/loop0
```

It's fine if the APFS container is smaller than the partition: you can grow it online after the first boot (see step 8).

## 5. Per-machine config (serial and disk)

Everything specific to your machine lives in `config/machine.env`. It is listed in `.gitignore`: **never commit it or share it.**

**① Generate a fresh serial, MLB, ECID and MAC prefix** (random but correctly formatted, unique per machine):

```bash
tools/gen-identity.py
```

**② Read the disk layout** (read-only). The script works out the safe write range, the log-ring location and the APFS container UUID:

```bash
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
```

**③ Fill in the APFS volume UUIDs.** Run `diskutil apfs list` in any macOS environment (a DroidVM VM, xnulinux, or a Mac with the image attached):

- `X1E_ROOT_UUID`: the UUID of the `Macintosh HD` volume (Role: System)
- `X1E_BOOT_UUID`: the UUID of the Data volume's Volume Group, which is also the name of the folder under `Preboot/`

Open `config/machine.env` and check that all 10 fields are filled in.

## 6. Build the bootloader and kernel

```bash
tools/fetch-refs.sh
```

```bash
tools/build-unixnu-efi.sh
```

```bash
tools/stage1-kernel/prepare-tree.sh
```

```bash
tools/stage5-wifi/prepare-ath12k.sh
```

```bash
export X1E_MACOS_BUILD=custom
```

```bash
tools/stage1-kc/build-kc-x1e.sh
```

- `fetch-refs.sh` shallow-clones UniXNU, DarwinBoot, Ath12kWifi and the other reference repos into `refs/`.
- `build-unixnu-efi.sh` produces `build/efi/UniXNU.efi` and `DarwinBoot.efi`.
- `prepare-tree.sh` applies `patches/xnu-x1e/` on top of DroidVM's k27 kernel tree.
- `prepare-ath12k.sh` clones UniXNU/Ath12kWifi at the pinned commit `61c3fac`, applies [Ath12kWifi-x1e-overlay.patch](../../patches/drivers/Ath12kWifi-x1e-overlay.patch) (the AWDL / AirDrop engine and WCN7850 datapath fixes), downloads the locked Linux and wpa_supplicant sources and lays out `build/ath12k/src`. The X1EWifi driver and wpa_supplicant are both built from it.
- `build-kc-x1e.sh` compiles the kernel and every native kext, links them with Apple's kexts into `build/efi/kc-x1e.macho`, and writes the `.adt` (device tree, which carries your serial) and the `.gpuaddon` (Wi-Fi / Bluetooth firmware package).
- `X1E_MACOS_BUILD=custom` skips the trust-cache check that is tied to the maintainer's machine. Copy in the trust cache DroidVM generated:

```bash
cp ~/Documents/Github/xnulinux-dvm/artifacts/27.3/boot/kernel.macho.trustcache build/efi/kc-x1e.macho.trustcache
```

> The build scripts refuse to run while a hosted `xnu.ko` is loaded, so a heavy build can't freeze the host.

## 7. Deploy and boot

```bash
sudo tools/deploy-esp.sh
```

The script:

1. backs up any existing `EFI/UniXNU/` on the ESP;
2. copies `UniXNU.efi`, `DarwinBoot.efi`, `kc-x1e.macho*` and [config/unixnu.toml](../../config/unixnu.toml), verifying each file's SHA-256;
3. creates a "UniXNU (macOS)" boot entry with `efibootmgr --create-only` (**not added to BootOrder**) and sets a one-time `BootNext`.

Reboot and the UniXNU menu appears:

- **For the first boot, pick `macOS 27 (safe …)`**: CPU rendering, 60 Hz, the fewest drivers.
- Once you're on the desktop and have installed the GPU plugin, switch to the default `macOS 27 (90 Hz, native GPU)`.

The first boot prints a lot of verbose logging; that's expected. To boot macOS again later, run `sudo efibootmgr --bootnext <number>` from Linux, or choose "UniXNU (macOS)" in the firmware boot menu (F12 at power-on).

## 8. After you reach the desktop

| Item | How |
| --- | --- |
| **Grow APFS** | Add `x1e-apfs-grow=1` to the boot args for one boot; the container grows to fill the partition |
| **GPU acceleration** | On a Mac, run `MAC_HOST=<your Mac> tools/stage4-native-metal/prepare-sources-on-mac.sh` once (fetches NativeMetal `f884d7e` and Mesa `85fda3b`, applies the `v59` patches and builds Mesa), then `MAC_HOST=<your Mac> tools/stage4-native-metal/build-bundle-on-mac.sh` to build `NativeAdrenoMetalV2.bundle`, then install it with `TARGET=user@<Yoga IP> tools/macos/install-native-metal.sh` |
| **External displays / touch monitors** | On a Mac, run `clang -O2 -arch arm64 -o x1e-dp0d tools/stage1-kc/native-display/x1e-dp0d.c`. Copy `x1e-dp0d` and `x1e-display-ready.sh` to `/usr/local/libexec/` on the Yoga and `org.x1e.dp0.plist` and `org.x1e.display-ready.plist` to `/Library/LaunchDaemons/` (owner `root:wheel`), then pick `macOS 27 (90 Hz, native GPU, USB-C displays)` in the boot menu. All 3 USB-C ports drive DP monitors; a touch monitor needs just one cable |
| **Wi-Fi** | In Terminal on the Yoga: `sysctl -b debug.x1e_wifi_install > /tmp/i.sh && sudo sh /tmp/i.sh`, then pick a network from the menu bar |
| **Audio / sensor firmware** | Copy `/lib/firmware/qcom/x1e80100/LENOVO/83ED/` to `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/` in macOS |
| **Audio HAL / video acceleration** | On a Mac, run `tools/stage1-kc/native-audio/hal/build-hal-on-mac.sh` and `tools/stage1-kc/native-video/daemon/build-daemon-on-mac.sh` |

## 9. Recovery and troubleshooting

- **macOS hangs or the screen stays black**: hold the power button to switch off. The next power-on follows your normal BootOrder back to Windows or Linux.
- **Read the kernel log from the last boot**: the macOS drivers write their log into a 512 KiB ring at the end of the iSC partition. From Linux:

```bash
sudo tools/fetch-xnu-log.sh
```

- **Boot entries got messed up**: restore the ESP and entries using the `RESTORE.md` in your backup.
- **Remove macOS**: delete `EFI/UniXNU/` from the ESP, delete the UniXNU entry with `efibootmgr -b <number> -B`, then delete the APFS and iSC partitions.

When you open an issue, attach the `fetch-xnu-log.sh` output and your macOS version, **with serials and UUIDs removed**.
