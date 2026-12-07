# dm1016-scan-server

把 **大麦盒子 DM1016（Android 4.4.2 / 四核 ARMv7 / root）** 当成 **佳能 MG2400 一体机的网络扫描服务器**：打印机用 USB 插在盒子上，电脑在局域网里开个网页点一下就出图。

配合 [dm1016-print-server](https://github.com/) 使用，两者互不干扰：打印占 USB 接口 1（class 7 printer），扫描占接口 0（class 0xff 厂商私有），可以同时常驻。

## 已验证

| 场景 | 结果 |
| --- | --- |
| 灰度 75dpi，60×60mm | 正常出图，177×177 |
| 彩色 300dpi，60×60mm | 正常出图，709×709，文字锐利 |
| 灰度 150dpi，A4 整页 | 1240×1754，11.4 秒，276 KB |
| 彩色 300dpi，A4 整页 | 2480×3508，23.9 秒，1.57 MB |
| HTTP 取图（网页 / curl） | 正常，300dpi 彩色 60×60mm 约 11.8 秒 |
| 冷启动自启 | reboot 后 `9100`、`9101` 都自动 LISTEN，无需人工 |

分辨率只认 **75 / 150 / 300 / 600** 四档，传其它值会被后端自动落到最近的一档（传 100 实际得 75）。

## 工作原理

盒子上的 `scand` 是一个 **静态链接的 ARM 二进制**，里面装了：

- **SANE** 的 `pixma` 后端（官方支持表里有 MG2400，PID `0x176c`）
- **libusb 1.0** 静态库，走 usbfs 认领扫描接口
- **libjpeg** 负责把扫描出来的原始行数据压成 JPEG
- 一个极简 HTTP 服务（`-p 9101` 模式）和自写的扫描前端

扫描是「发命令 + 收数据流」的双向协议，不能像打印那样纯转发字节，所以必须在盒子上真跑后端。这也是为什么这个项目比打印那个重得多。

## 安装

前提：盒子已 root、开了 adb（`adb connect 192.168.10.21:5555` 能连上）、MG2400 已插在盒子的 USB 口上。

```powershell
cd dm1016-scan-server
.\scripts\install.ps1                          # 默认 192.168.10.21:5555 / 端口 9101
.\scripts\install.ps1 -DeviceIp 192.168.10.30 -ScanPort 9101
```

脚本做的事：把 `bin/scand` 推到 `/data/local/scan/`，装启动器 `start.sh`，往 `/system/etc/install-recovery.sh` 追加开机钩子（幂等），启动服务并做健康检查。

**注意**：`install-recovery.sh` 必须是 `755`，否则 init 的 `execve` 会静默 `EACCES`、开机什么都不发生（这个坑打印项目也踩过，脚本里已经显式 `chmod 755`）。

## 使用

### 网页

浏览器打开 `http://192.168.10.21:9101/`，选分辨率（300/150/600/75）、色彩（彩色/灰度）、页面（A4/Letter/A5/A6），点「扫描」，图直接显示并可另存。

### 命令行 / 脚本

```powershell
curl.exe -o scan.jpg "http://192.168.10.21:9101/scan?dpi=300&mode=Color&w=210&h=297&q=88"
```

参数：

| 参数 | 含义 | 默认 |
| --- | --- | --- |
| `dpi` | 75 / 150 / 300 / 600 | 300 |
| `mode` | `Color` / `Gray` | Color |
| `w`,`h` | 扫描区域宽高，毫米（最大 216×297） | 210×297 |
| `q` | JPEG 质量 40–100 | 88 |

还有 `GET /health` 返回 `ok`，方便探活。

### 盒子上直接跑（不用网络）

```sh
/data/local/scan/scand -l                                  # 列设备
/data/local/scan/scand -r 300 -m Color -w 210 -h 297 -o /sdcard/a.jpg
```

## 目录

```
bin/scand             静态 ARM 二进制（约 556 KB）
device/start.sh       启动器：已有实例跳过、日志轮转、setsid 起后台
src/scand.c           扫描前端 + HTTP 服务（单文件）
scripts/install.ps1   电脑侧安装
scripts/uninstall.ps1 电脑侧卸载
scripts/scan_install.sh    设备侧安装（root 执行）
scripts/scan_uninstall.sh  设备侧卸载
build.sh              交叉编译脚本（需自备 libusb/sane/libjpeg 源码树）
```

## 自己编译

`build.sh` 用 zig 做交叉编译（`zig cc -target arm-linux-musleabihf -mcpu=generic+v7a -static`），需要先准备三样东西：libusb 1.0.27 静态库、sane-backends 1.3.1 源码树（手工生成 `include/sane/config.h`）、IJG libjpeg v9d。脚本头部注释写了具体要点，其中三条最容易踩：

1. `zig cc` 一次传多个 `.c` **只产出第一个 `.o`**，必须逐文件编译
2. 必须加 `-fcommon`，否则 pixma 各源文件里的调试级别变量合并不了、`SANE_DEBUG_PIXMA` 完全没输出
3. `pixma_rename.h` 把 `sane_*` 重命名成 `sane_pixma_*`，前端要用一串 `-Dsane_init=sane_pixma_init` 映射才能链接上

## 排错

**网页打不开 / 端口没起**

```powershell
adb -s 192.168.10.21:5555 shell "cat /data/local/scan/scand.log; netstat -ltn | grep 9101"
adb -s 192.168.10.21:5555 shell "/data/local/scan/start.sh"   # 手动拉起
```

**扫描报 `scanner not found / busy`**

USB 接口被别的进程占了。常见是被杀掉的旧 `scand` 还活着（`kill` 没生效）：

```powershell
adb -s 192.168.10.21:5555 shell "ps | grep scand | grep -v grep"   # 拿 PID
adb -s 192.168.10.21:5555 shell "kill -9 <PID>"
```

注意 `pkill -f /data/local/tmp/scand` 对以 `./scand` 启动的实例无效，必须按 PID 杀。

**重新插拔打印机后扫不出来**

设备节点会变（`/dev/bus/usb/00X/00Y`），一般重新执行一次扫描请求即可；持续异常就重启盒子。

**扫描到一半卡住、输出 0 字节**

早期版本的前端漏了 `sane_start()` 才会这样，现在的 `src/scand.c` 已修。若自己改代码，务必保证调用顺序是 `sane_open → 设选项 → sane_start → sane_get_parameters → sane_read`。

## 已知限制

- 一次只能扫一张（HTTP 服务是单线程串行，硬件本身也不支持并发）
- 没有 ADF（MG2400 是平板式 CIS），只能扫单页平放
- 没有做 TWAIN/WIA 桥接，所以 Word、系统「扫描」里选不到它；要那个得另做客户端
- 扫描时 `scand` 独占 USB 接口 0，打印任务走接口 1，互不影响

## License

MIT
