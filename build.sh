#!/bin/bash
# 交叉编译 scand（在 Linux x86_64 上用 zig 产出静态 ARM 二进制）
#
# 依赖（不随仓库分发，需自己准备）：
#   1) libusb 1.0.27 静态库：./configure --disable-shared --enable-static --disable-udev
#      产物 build/libusb/.libs/libusb-1.0.a
#   2) sane-backends 1.3.1 源码树：backends-1.3.1/
#      手工生成 include/sane/config.h（只保留 HAVE_/HAS_/ENABLE_ 大写前缀项），
#      去掉 HAVE_LIBXML2 / HAVE_RESMGR / HAVE_LIBUSB_LEGACY / HAVE_USBCALLS /
#      HAVE_LUS0_USB_H / HAVE_OS2 / HAVE_WINSOCK
#   3) IJG libjpeg v9d：jpeg-9d/（需 jconfig.h；编 jmemnobs.c、jaricom.c 等）
#
# 本脚本只负责：编后端对象文件 + 链接 scand。
set -e
cd "$(dirname "$0")"

Z=${ZIG:-zig}
TARGET="-target arm-linux-musleabihf -mcpu=generic+v7a"
I="-I backends-1.3.1/include -I backends-1.3.1/backend -I backends-1.3.1/backend/pixma -I jpeg-9d -I build -D_GNU_SOURCE -DBACKEND_NAME=pixma"

mkdir -p objs

# 注意：zig cc 一次传多个 .c 只会产出第一个 .o，必须逐个文件编译
# -fcommon 必须加：pixma 各 .c 里各自定义了一份调试级别变量，不加会合并不了
for f in backends-1.3.1/backend/pixma/*.c \
         backends-1.3.1/sanei/sanei_usb.c backends-1.3.1/sanei/sanei_thread.c \
         backends-1.3.1/sanei/sanei_config.c backends-1.3.1/sanei/sanei_config2.c \
         backends-1.3.1/sanei/sanei_init_debug.c backends-1.3.1/sanei/sanei_constrain_value.c \
         backends-1.3.1/sanei/sanei_jpeg.c; do
  o="objs/$(basename ${f%.c}).o"
  echo "CC $f"
  $Z cc $TARGET -O1 -fcommon -c $I -o "$o" "$f" || true
done

for f in jpeg-9d/*.c; do
  o="jpeg-9d/$(basename ${f%.c}).o"
  [ -f "$o" ] && continue
  $Z cc $TARGET -O1 -c -I jpeg-9d -o "$o" "$f" || true
done

# pixma 把 sane_* 重命名成 sane_pixma_*，前端要用宏映射链接
MAP="-Dsane_init=sane_pixma_init -Dsane_exit=sane_pixma_exit \
-Dsane_get_devices=sane_pixma_get_devices -Dsane_open=sane_pixma_open \
-Dsane_close=sane_pixma_close -Dsane_control_option=sane_pixma_control_option \
-Dsane_get_option_descriptor=sane_pixma_get_option_descriptor \
-Dsane_get_parameters=sane_pixma_get_parameters -Dsane_start=sane_pixma_start \
-Dsane_read=sane_pixma_read -Dsane_cancel=sane_pixma_cancel"

echo "LINK scand"
$Z cc $TARGET -static -O1 -s -o bin/scand \
  -I backends-1.3.1/include -I jpeg-9d -D_GNU_SOURCE $MAP \
  src/scand.c objs/*.o jpeg-9d/*.o build/libusb/.libs/libusb-1.0.a -lm

ls -l bin/scand
