#!/bin/sh
# Win7 x86 VM for Nikon Scan 4 with the FireWire (VIA VT6306) controller passed through.
# Run as dylan; uses sudo for qemu because /dev/vfio/2 is root-only.
#   ./vm.sh start     start the VM (headless, VNC on 127.0.0.1:5900)
#   ./vm.sh stop      terminate it
#   ./vm.sh status    show the qemu process
#   ./vm.sh firewire-host    give the FireWire controller back to M90q (firewire_ohci)
#   ./vm.sh firewire-vm      hand it back to vfio-pci for the VM
set -eu
D=$(dirname "$0")
PIDF=$D/vm.pid

case "${1:-status}" in
  start)
    [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null && { echo "already running pid $(cat "$PIDF")"; exit 0; }
    sudo qemu-system-x86_64 \
      -name win7-nikonscan \
      -enable-kvm -cpu host -smp 4 -m 3072 \
      -drive file="$D/win7vm.qcow2",if=ide,index=0,format=qcow2 \
      -drive file="$D/NikonScan403.iso",media=cdrom,readonly=on \
      -device vfio-pci,host=03:00.0 \
      -netdev user,id=n0,hostfwd=tcp:127.0.0.1:3389-:3389 -device e1000,netdev=n0 \
      -vnc 127.0.0.1:0 -usb -device usb-tablet \
      -boot order=c \
      -monitor unix:"$D/monitor.sock",server,nowait \
      -daemonize -pidfile "$PIDF"
    echo "VM started, VNC at 127.0.0.1:5900 (use a VNC viewer: vncviewer 127.0.0.1:5900)"
    ;;
  stop)
    [ -f "$PIDF" ] && sudo kill "$(cat "$PIDF")" 2>/dev/null && echo stopped || echo "not running"
    ;;
  status)
    [ -f "$PIDF" ] && ps -o pid,etime,args -p "$(cat "$PIDF")" || echo "not running"
    ;;
  firewire-host)
    echo firewire_ohci | sudo tee /sys/bus/pci/devices/0000:03:00.0/driver_override >/dev/null
    echo 0000:03:00.0 | sudo tee /sys/bus/pci/drivers/vfio-pci/unbind >/dev/null 2>&1 || true
    echo 0000:03:00.0 | sudo tee /sys/bus/pci/drivers/firewire_ohci/bind
    echo "firewire_ohci owns 03:00.0; scanner visible to M90q"
    ;;
  firewire-vm)
    echo vfio-pci | sudo tee /sys/bus/pci/devices/0000:03:00.0/driver_override >/dev/null
    echo 0000:03:00.0 | sudo tee /sys/bus/pci/drivers/firewire_ohci/unbind >/dev/null 2>&1 || true
    echo 0000:03:00.0 | sudo tee /sys/bus/pci/drivers/vfio-pci/bind
    echo "vfio-pci owns 03:00.0; ready for the VM"
    ;;
  *) echo "usage: $0 start|stop|status|firewire-host|firewire-vm"; exit 1 ;;
esac
