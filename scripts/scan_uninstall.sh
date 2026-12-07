#!/system/bin/sh
# 卸载：删开机钩子与程序目录
mount -o remount,rw /system
if [ -f /system/etc/install-recovery.sh ]; then
  grep -v SCAND_BOOT_HOOK /system/etc/install-recovery.sh \
    | grep -v '^/data/local/scan/start.sh$' > /data/local/tmp/ir.tmp
  cp /data/local/tmp/ir.tmp /system/etc/install-recovery.sh
  chmod 755 /system/etc/install-recovery.sh
fi
mount -o remount,ro /system

PID=$(ps | grep -v grep | grep '/data/local/scan/scand' | awk '{print $2}')
[ -n "$PID" ] && kill $PID
rm -rf /data/local/scan /data/local/tmp/scand
echo "scan server uninstalled"
