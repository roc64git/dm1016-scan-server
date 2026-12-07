#!/system/bin/sh
# scand 启动器：开机钩子和手动启动都走这里
#   已有实例就跳过；日志超过 512KB 轮转一次
DIR=/data/local/scan
PORT=${SCAND_PORT:-9101}
[ -x $DIR/scand ] || exit 0
if ps | grep -v grep | grep -q "$DIR/scand -p"; then exit 0; fi
if [ -f $DIR/scand.log ]; then
  SZ=$(wc -c < $DIR/scand.log)
  [ "$SZ" -gt 524288 ] && mv -f $DIR/scand.log $DIR/scand.log.1
fi
nohup setsid $DIR/scand -p $PORT >> $DIR/scand.log 2>&1 < /dev/null &
