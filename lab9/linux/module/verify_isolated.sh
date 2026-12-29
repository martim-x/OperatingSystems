#!/bin/bash
# Build and test in a disposable, offline QEMU guest. No sudo or installation.
set -euo pipefail

src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ "$(id -u)" -eq 0 ]; then
    echo "Run the host-side VM runner as an ordinary user, not root." >&2
    exit 2
fi
for command in apt-get dpkg-deb make x86_64-linux-gnu-gcc timeout find xargs grep tee; do
    command -v "$command" >/dev/null || { echo "Missing host tool: $command" >&2; exit 2; }
done
# This verified package set is Ubuntu 26.04 amd64; apt needs its official lists.
[ "$(dpkg --print-architecture)" = amd64 ] || { echo "Requires amd64 Ubuntu"; exit 2; }
tmp=$(mktemp -d /tmp/lab09-mf-vm-XXXXXXXX)
cleanup() {
    case "$tmp" in /tmp/lab09-mf-vm-????????) rm -rf -- "$tmp";; esac
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cd "$tmp"
mkdir packages root module
echo "Host kernel: $(uname -r); disposable guest: 7.0.0-56-generic"
echo "Temporary package extraction only, no apt install"
(
    cd packages
    apt-get download \
        linux-headers-7.0.0-56=7.0.0-56.56 \
        linux-headers-7.0.0-56-generic=7.0.0-56.56 \
        linux-image-7.0.0-56-generic=7.0.0-56.56 \
        busybox-static qemu-system-x86 qemu-system-common qemu-system-data \
        seabios ipxe-qemu ubuntu-virt \
        libjpeg-turbo8 libpmem1 libfdt1 libnuma1 librdmacm1t64 libibverbs1 \
        libslirp0 libaio1t64 liburing2 libndctl6 libdaxctl1 libnl-3-200 libnl-route-3-200
) > "$tmp/download.log" 2>&1 || { cat "$tmp/download.log"; exit 1; }
find packages -maxdepth 1 -name '*.deb' -print0 |
    xargs -0 -I{} dpkg-deb -x '{}' "$tmp/root"

cp -- "$src/lab09_mf.c" "$src/Makefile" module/
echo '$ make KDIR=<extracted matching headers> CC=x86_64-linux-gnu-gcc W=1'
make -C module KDIR="$tmp/root/usr/src/linux-headers-7.0.0-56-generic" \
    CC=x86_64-linux-gnu-gcc W=1 V=0

mkdir -p initramfs/bin initramfs/proc initramfs/sys initramfs/dev initramfs/tmp
cp -- root/usr/bin/busybox initramfs/bin/busybox
cp -- module/lab09_mf.ko initramfs/lab09_mf.ko
cp -- "$src/test_module.sh" initramfs/test_module.sh
chmod +x initramfs/bin/busybox initramfs/test_module.sh
(
    cd initramfs/bin
    for cmd in sh mount poweroff sync id grep lsmod mktemp rm rmdir insmod rmmod \
               uname touch cat mkdir dmesg awk; do
        ln -s busybox "$cmd"
    done
)
cat > initramfs/init <<'INIT'
#!/bin/sh
set -eu
export PATH=/bin
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
exec </dev/console >/dev/console 2>&1
mount -t tmpfs -o size=32m tmpfs /tmp
echo "LAB09 isolated Linux VM"
if /bin/sh /test_module.sh --disposable-vm /lab09_mf.ko; then
    echo "LAB09_VM_PASS"
else
    echo "LAB09_VM_FAIL"
fi
sync
poweroff -f
INIT
chmod +x initramfs/init
(cd initramfs; find . -print0 | ../root/usr/bin/busybox cpio -o -0 -H newc > ../initramfs.cpio)

export LD_LIBRARY_PATH="$tmp/root/usr/lib/x86_64-linux-gnu"
qemu="$tmp/root/usr/bin/qemu-system-x86_64"
"$qemu" --version | head -1
echo '$ qemu-system-x86_64 -machine pc,accel=tcg -cpu max -smp 1 -m 768 -nic none -display none (initramfs-only, no disks or shared directories)'
# No network, disk, host filesystem sharing or KVM device. A bounded TCG guest.
timeout --signal=TERM --kill-after=5 90 "$qemu" \
    -machine pc,accel=tcg -cpu max -smp 1 -m 768 \
    -nodefaults -nic none -display none -serial stdio -monitor none \
    -no-reboot -L "$tmp/root/usr/share/qemu" \
    -bios "$tmp/root/usr/share/seabios/bios-256k.bin" \
    -kernel "$tmp/root/boot/vmlinuz-7.0.0-56-generic" \
    -initrd "$tmp/initramfs.cpio" \
    -append 'console=ttyS0 quiet loglevel=0 rdinit=/init lab09_vm=1 panic=-1' \
    2>&1 | tee "$tmp/guest.log"
grep -q '^LAB09_VM_PASS' "$tmp/guest.log"
! grep -q '^LAB09_VM_FAIL' "$tmp/guest.log"
echo "QEMU exited; verified guest PASS"
