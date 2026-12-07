#!/system/bin/sh
# 设备侧安装脚本：在盒子上以 root 执行
#   su -c "sh /data/local/tmp/scan_install.sh"   或   subin -c 同样
set -e
DIR=/data/local/scan
mkdir -p $DIR

# 先停掉正在跑的实例，否则覆盖二进制会 Text file busy
PID=$(ps | grep -v grep | grep '/data/local/scan/scand' | awk '{print $2}')
if [ -n "$PID" ]; then
  kill $PID
  sleep 1
fi

rm -f $DIR/scand
cp /data/local/tmp/scand $DIR/scand
cp /data/local/tmp/scan_start.sh $DIR/start.sh
chmod 755 $DIR/scand $DIR/start.sh
chown root:root $DIR/scand $DIR/start.sh

# 开机自启钩子（幂等，可多次执行）
mount -o remount,rw /system
if ! grep -q SCAND_BOOT_HOOK /system/etc/install-recovery.sh; then
  {
    echo '# SCAND_BOOT_HOOK: USB 扫描仪 -> HTTP 9101 网页扫描服务'
    echo '/data/local/scan/start.sh'
  } >> /system/etc/install-recovery.sh
fi
chmod 755 /system/etc/install-recovery.sh
mount -o remount,ro /system

echo "scan server installed to $DIR"
