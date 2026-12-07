# 卸载 MG2400 扫描服务
param(
    [string]$DeviceIp = '192.168.10.21',
    [int]$AdbPort = 5555,
    [string]$Adb = 'C:\Users\TINAQQ\platform-tools\adb.exe'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dev = "$DeviceIp`:$AdbPort"

& $Adb -s $dev push "$root\scripts\scan_uninstall.sh" /data/local/tmp/scan_uninstall.sh | Out-Null
& $Adb -s $dev shell "/system/xbin/subin -c 'sh /data/local/tmp/scan_uninstall.sh'"
