# 安装 / 重装 MG2400 扫描服务到盒子
#   .\install.ps1                      # 默认 192.168.10.21:5555、端口 9101
#   .\install.ps1 -DeviceIp 192.168.10.30 -ScanPort 9101
param(
    [string]$DeviceIp = '192.168.10.21',
    [int]$AdbPort = 5555,
    [int]$ScanPort = 9101,
    [string]$Adb = 'C:\Users\TINAQQ\platform-tools\adb.exe'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dev = "$DeviceIp`:$AdbPort"

Write-Host "== 检查设备 $dev =="
& $Adb connect $dev | Out-Null
$state = (& $Adb -s $dev get-state 2>&1)
if ($state -notmatch 'device') { throw "adb 连不上 $dev：$state" }

Write-Host "== 推送文件 =="
& $Adb -s $dev push "$root\bin\scand" /data/local/tmp/scand | Out-Null
& $Adb -s $dev push "$root\device\start.sh" /data/local/tmp/scan_start.sh | Out-Null
& $Adb -s $dev push "$root\scripts\scan_install.sh" /data/local/tmp/scan_install.sh | Out-Null

Write-Host "== 以 root 安装（写入 /data/local/scan + 开机钩子）=="
& $Adb -s $dev shell "/system/xbin/subin -c 'sh /data/local/tmp/scan_install.sh'"

Write-Host "== 启动服务 =="
# 先单独停掉旧实例，等它从进程表消失，再另起一次 shell 调 start.sh
# （合成一条命令时 ps 还能看到正在退出的旧进程，start.sh 的"已运行则跳过"会误判）
& $Adb -s $dev shell 'for p in $(ps | grep scand | grep -v grep | awk "{print `$2}"); do kill -9 $p; done; true' | Out-Null
Start-Sleep -Seconds 2
& $Adb -s $dev shell '/data/local/scan/start.sh; sleep 2' | Out-Null
Start-Sleep -Seconds 2

Write-Host "== 连通性检查 =="
$ok = $false
for ($i = 0; $i -lt 25; $i++) {
    $r = & curl.exe -s -m 3 "http://${DeviceIp}:${ScanPort}/health"
    if ("$r".Trim() -eq 'ok') { $ok = $true; break }
    Start-Sleep -Seconds 1
}
if (-not $ok) {
    & $Adb -s $dev shell "tail -5 /data/local/scan/scand.log; ps | grep scand | grep -v grep"
    throw "端口 $ScanPort 没起来，看上面的日志"
}

Write-Host ""
Write-Host "装好了：浏览器打开 http://$DeviceIp`:$ScanPort/ 即可扫描"
Write-Host "命令行：curl -o scan.jpg http://$DeviceIp`:$ScanPort/scan?dpi=300&mode=Color&w=210&h=297"
