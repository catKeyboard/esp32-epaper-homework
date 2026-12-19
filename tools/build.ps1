# 编译 / 烧录 / 监视 homework_epaper
# 用法:
#   powershell -File tools\build.ps1 build          # 编译
#   powershell -File tools\build.ps1 flash          # 烧录
#   powershell -File tools\build.ps1 flash test     # 烧录测试固件(test_colorbars)
#   powershell -File tools\build.ps1 monitor        # 串口监视
# 可选参数: -Port COM9
param(
  [Parameter(Position = 0)]
  [string]$Action = "build",
  [string]$Port = "COM9"
)

$ErrorActionPreference = "Stop"
$CLI = "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
$Root = Split-Path -Parent $PSScriptRoot
$Fqbn = "esp32:esp32:esp32c3:CDCOnBoot=default,FlashSize=4M,FlashMode=dio,FlashFreq=40,PartitionScheme=no_ota,UploadSpeed=921600"

$sketch = Join-Path $Root "firmware\homework_epaper"
if ($Action -eq "flash" -and $args.Count -gt 0 -and $args[0] -eq "test") {
  $sketch = Join-Path $Root "firmware\test_colorbars"
}
$buildPath = Join-Path $env:TEMP ("epdbuild_" + (Split-Path -Leaf $sketch))

switch ($Action) {
  "build" {
    & $CLI compile --fqbn $Fqbn --build-path $buildPath $sketch
  }
  "flash" {
    & $CLI compile --fqbn $Fqbn --build-path $buildPath $sketch
    if ($LASTEXITCODE -eq 0) {
      & $CLI upload -p $Port --fqbn $Fqbn --input-dir $buildPath $sketch
    }
  }
  "monitor" {
    & $CLI monitor -p $Port -c 115200
  }
  default { Write-Host "未知操作: $Action (build/flash/monitor)" }
}
exit $LASTEXITCODE
