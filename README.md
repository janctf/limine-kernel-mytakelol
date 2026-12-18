x86_64 kernel based on the Limine C template.

qemu-system-x86_64 -M q35 -cdrom tung-tung-larp-os-x86_64.iso -boot d -m 2G -accel tcg -cpu max -vga none -device virtio-vga,disable-modern=on -netdev user,id=net0 -device rtl8139,netdev=net0

& "C:\Program Files\qemu\qemu-system-x86_64.exe" -M q35 -m 2G -cdrom "tung-tung-larp-os-x86_64.iso" -boot d -netdev user,id=n0 -device rtl8139,netdev=n0 -no-reboot -no-shutdown

make -C kernel TOOLCHAIN=llvm -j4 && make tung-tung-larp-os-x86_64.iso TOOLCHAIN=llvm

python tools/youtube_relay.py "https://www.youtube.com/watch?v=dQw4w9WgXcQ"

## Optional Doom IWAD

To enable Doom, build with a legally obtained Doom IWAD by setting `DOOM_WAD` to its local path. The file is copied into the generated ISO as `boot/doom1.wad`; it is not added to the repository.

From an MSYS2 shell, use an MSYS-style path for Windows drives (for example, `C:\Games\DOOM1.WAD` becomes `/c/Games/DOOM1.WAD`):

```sh
make DOOM_WAD=/c/path/to/DOOM1.WAD
```

Replace the example path with the location of your own IWAD. Without `DOOM_WAD`, the OS still builds, but Doom is unavailable.

## Networking and browser prototype

The kernel includes polling RTL8139 Ethernet frame I/O, DHCP/ARP/ICMP IPv4 support, and a one-shot `ping <IPv4 address>` shell command. The QEMU run targets attach an RTL8139 using user-mode networking.

USB code currently only probes xHCI controller/port status. USB device enumeration and CDC-ECM/RNDIS data transfers are not implemented, so USB tethering is not usable yet.
