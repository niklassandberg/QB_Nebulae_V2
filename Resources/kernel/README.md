# Nebulae kernel

A kernel for the Nebulae: Arch Linux ARM's `linux-rpi` (the Raspberry Pi
kernel fork, same source commit and configuration; their files are in
`alarm/`) with `nebulae.config` on top. One kernel for the Pi 3 and the Pi 4.

What `nebulae.config` changes (6.18.58-1 config check, `report.txt`: 1390 options
removed, 37 changed, none added):
- **out**, because the Nebulae does not have it: graphics/HDMI (DRM), cameras
  and video (media), Bluetooth, joysticks/tablets/touchscreens, USB Wi-Fi
  dongle drivers, CAN/NFC/amateur radio/802.15.4, file systems it never sees
  (btrfs, xfs, f2fs, ...). Most of these were modules (only disk space), but
  btrfs, f2fs, joysticks and touchscreens were built into the kernel; with
  btrfs gone, RAID6 and the XOR checksums are no longer built in either, so
  their speed tests at every boot are gone (`raid6_select_algo` was switched
  off by `initcall_blacklist` in cmdline.txt for that reason).
- **the same as stock**, kept so a new stock config cannot change them: full
  kernel preemption (`CONFIG_PREEMPT`; not `PREEMPT_RT`, which costs
  throughput, and Csound already uses most of a core on a Pi 3), no debug info
- **kept**: the codec (I2S, WM8731, proto-codec overlay), SPI/I2C/GPIO,
  Ethernet of both Pis (genet, smsc95xx, lan78xx), the Pi's Wi-Fi (brcmfmac),
  USB audio, USB sticks (vfat, exfat, ntfs3), ext4, everything else of the
  stock kernel.

`report.txt` (next to the build) lists every option that changed against the
stock kernel, and any line of `nebulae.config` that did not take effect.

## Real-time variant (`nebulae-rt`)
`build_kernel.sh OUTDIR rt` builds the same kernel with `nebulae-rt.config`
on top: `CONFIG_PREEMPT_RT=y` (on top of `CONFIG_PREEMPT`, which stays; RT
brings `RCU_BOOST`), nothing else changed (same source, same options, 250 Hz). It is named `-nebulae-rt`
(`kernel8-nebulae-rt.img`, `linux-nebulae-rt-<version>.tar.xz`,
`report-rt.txt`) and installs next to the stock and the normal Nebulae
kernel; switch with `kernel=kernel8-nebulae-rt.img`.

What RT changes: kernel locks can be preempted and every interrupt handler
runs as a kernel thread (`irq/NN-...`, SCHED_FIFO 50 by default), so a
higher-priority audio thread is not held up by other kernel work. The
priorities come from user space: jackd runs `-R -P75` (SC and Pd banks),
the Csound thread SCHED_FIFO 70 (`csound_rt_priority`). Cost: some
throughput. Gain: steadier, lower latency, i.e. smaller audio buffers and
tighter CV/gate timing. Check it with `uname -v` (shows `PREEMPT_RT`) and
`ps -eLo rtprio,comm | grep irq/`.

### Per instrument (`Code/nebulae/src/kernelswitch.cpp`)
An instrument can ask for the RT kernel; Nebulae restarts the Pi into it
when it loads that instrument, and back when an instrument asks for the
normal one:
- `.instr`, `.scd`: `kernel,rt` in the nebconfig block
- `.pd`: a comment box with the text `nebconfig kernel,rt`
  (all instrument settings are read by `Code/nebulae/src/nebconfig.cpp`)
- values `rt`, `normal`, `any`; no line (or an unknown value) = `normal`:
  an instrument that does not ask for RT plays on the normal kernel, so
  loading it while RT runs restarts the Pi back. `any` = either kernel, never
  a restart (only when the line says so).

The switch writes and removes only its own block at the end of
`/boot/nebulae-image.txt`: `[all]`, a comment, `arm_64bit=1` and
`kernel=kernel8-nebulae-rt.img`. `arm_64bit=1` is needed: the firmware starts
a kernel with its own name (not `kernel8.img`) in 32-bit mode without it,
also on a Pi 4, and the kernel hangs at once (cards older than the release
image have no `arm_64bit=1`). Without the RT
kernel on the card it does not restart; a restart that did not switch is not
tried again (`Code/config/kernel_switch.txt`).

## Building (WSL or any x86 Arch Linux)
```
systemd-run --unit=nebkernel bash Resources/kernel/build_kernel.sh /root/kernel/out
```
About 30-60 min. In WSL, keep that wsl session open until it is done (WSL
stops the Linux instance, and the build with it, about a minute after the
last wsl window or command closes), e.g. run it as
`wsl -d archlinux -u root -- bash build_kernel.sh` in a terminal window that
stays open. WSL's disk grows by about 3 GB. Result: `linux-nebulae-<version>.tar.xz` with
`boot/kernel8-nebulae.img` and `usr/lib/modules/<version>/`.

## Testing on a card (next to the stock kernel)
The kernel has its own name, so it does not replace anything:
1. on the Pi, as root, with the root file system read-write:
   ```
   tar -xJf linux-nebulae-<version>.tar.xz -C /
   ```
2. in `/boot/nebulae-image.txt` (the image's own boot settings, startup.sh
   does not overwrite it) add:
   ```
   arm_64bit=1
   kernel=kernel8-nebulae.img
   ```
   (`arm_64bit=1` is already there on the release image; without it a kernel
   with its own name hangs at once.)
3. reboot; `uname -r` shows `...-nebulae`.

Back to the stock kernel: remove that line. If the Pi does not start with
the new kernel, put the card in a PC: the boot partition is a normal FAT
drive in Windows, and the line can be removed with Notepad.

To compare: boot time (`systemd-analyze`, `Code/python_test_that_needs_to_be_cpp/boot_time.py` on a
Pi 4), audio dropouts in the Csound and SC banks, `free -m`.

## Codec card driver: every sample rate right (`0002-rpi-proto-bclk-ratio-per-rate.patch`)
The WM8731 card driver (`sound/soc/bcm/rpi-proto.c`, overlay `rpi-proto`,
also on Qu-Bit's original firmware) told the Pi a fixed 64 bit clocks per
frame. The codec is the clock provider (12.288 MHz crystal, bit clock
MCLK/4, MCLK at 96 kHz), so the Pi ran every rate at bit clock/64: 32000 and
8000 played at 48000, 96000 as 192000, without an error. The patch sets the
ratio from the rate; measured right on a Pi 4 (stock, nebulae, nebulae-rt):
8000, 32000, 48000, 96000. 44100 is impossible (needs 11.2896 MHz).
`build_kernel.sh` applies it; `MODULE_VERSION("nebulae-rates-1")` tells
nebulae.py that it runs (`/sys/module/snd_soc_rpi_proto/version`): then an
instrument's `-r,N` is snapped to the nearest of the four rates, else always
48000.

Only this module, for a kernel already on the card (also the stock one),
without a kernel build:
```
build_proto_module.sh rpi /root/kernel/work/config.stock
build_proto_module.sh nebulae /root/kernel/out/config-6.18.57-1-nebulae
cp /root/kernel/proto-modules/<version>/snd-soc-rpi-proto.ko.xz /lib/modules/<version>/updates/
depmod <version>     # then reboot
```
`updates/` wins over the package's own module; deleting it (+ depmod) goes
back. Never `rmmod`/`insmod` it while running: the codec then has no clock
until the next boot.

### In the firmware (`Code/kernel_modules/`)
Every firmware update (and `setup_system.sh` for a new image) runs
`Code/scripts/kernel_modules.sh`: each `Code/kernel_modules/<version>/*.ko.xz`
goes into `/lib/modules/<version>/updates/` of the kernels on the card that
have that version and the same vermagic (others are skipped and keep their
driver: `-r` snaps to 48000). For a new kernel version: build it
(`build_kernel.sh`), then `build_proto_modules.sh` on the build Pi (stock +
both Nebulae kernels) and copy its output folders into `Code/kernel_modules/`.

## Codec card driver: input clip counter (`0003-rpi-proto-input-clip-count.patch`)
The driver counts input clipping itself, the same for Csound, SuperCollider
and Pd: while the capture stream is prepared a timer (three looks per
buffer) reads the new samples in the DMA buffer (read only, no copy, no
delay) and counts per channel the samples at or above `clip_permille`
(module parameter, default 999) of full scale. Userspace reads the counts and
shows a clip when they change:
```
amixer -D hw:sndrpiproto cget name='Input Clip Count'     # values=left,right
cat /sys/module/snd_soc_rpi_proto/parameters/clip_permille
```
One threshold for every device and input gain, because the ADC clips first:
on a Nebulae (2026-10-31) a signal 1.65 x full scale at 0 dB gain stayed
clean at every lower gain step. A test: `echo 0 >
/sys/module/snd_soc_rpi_proto/parameters/clip_permille` (as root) counts
every sample, so the counts rise by the sample rate per second (48000
measured), then back to 999. `build_kernel.sh` and `build_proto_module.sh`
apply it after 0002; `MODULE_VERSION` stays `nebulae-rates-1`.
