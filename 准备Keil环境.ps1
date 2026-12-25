param([string]$KeilRoot = 'D:\keil', [switch]$Build)
$ErrorActionPreference = 'Stop'
$firmware = Join-Path $PSScriptRoot '固件'
$device = Join-Path $firmware 'Device'
$st = Join-Path $KeilRoot 'packs\Keil\STM32F1xx_DFP\2.4.1\Device'
$arm = Join-Path $KeilRoot 'packs\ARM\CMSIS\5.9.0\CMSIS\Core\Include'
$uv = Join-Path $KeilRoot 'UV4\UV4.exe'
$files = @{}
foreach ($n in 'cmsis_armclang_ltm.h','cmsis_armclang.h','cmsis_compiler.h','cmsis_version.h','core_cm3.h','mpu_armv7.h') { $files[$n] = Join-Path $arm $n }
foreach ($n in 'stm32f10x.h','system_stm32f10x.h') { $files[$n] = Join-Path $st ('Include\'+$n) }
$files['startup_stm32f10x_md.s'] = Join-Path $st 'Source\ARM\startup_stm32f10x_md.s'
foreach ($f in $files.Values) { if (!(Test-Path -LiteralPath $f -PathType Leaf)) { throw "Missing Keil/CMSIS pack file: $f" } }
if (!(Test-Path -LiteralPath $uv -PathType Leaf)) { throw "Keil missing: $uv" }
New-Item -ItemType Directory -Path $device -Force | Out-Null
foreach ($n in $files.Keys) { Copy-Item -LiteralPath $files[$n] -Destination (Join-Path $device $n) -Force }
$proj = Join-Path $firmware 'EnvLogger_BringUp.uvprojx'
[xml]$xml = Get-Content -LiteralPath $proj -Raw
$opts = $xml.Project.Targets.Target.TargetOption.TargetCommonOption
$flm = Join-Path $KeilRoot 'packs\Keil\STM32F1xx_DFP\2.4.1\Flash\STM32F10x_128.FLM'
$stlink = Join-Path $KeilRoot 'ARM\STLink\ST-LINKIII-KEIL_SWO.dll'
$originalFlash = $opts.FlashDriverDll; $originalFlash2 = $xml.SelectSingleNode('//Flash2').InnerText
$opts.FlashDriverDll = [regex]::Replace($opts.FlashDriverDll,'(?<=-FP0\()[^)]*(?=\))',[System.Text.RegularExpressions.MatchEvaluator]{param($m) $flm})
$node = $xml.SelectSingleNode('//Flash2')
if ($node) { $node.InnerText = $stlink }
# Write only if the installation path differs, preserving the original project otherwise.
if ($originalFlash -ne $opts.FlashDriverDll -or ($node -and $originalFlash2 -ne $node.InnerText)) { $xml.Save($proj) }
if ($Build) {
  $buildDir = Join-Path $firmware 'Build'
  New-Item -ItemType Directory -Path $buildDir -Force|Out-Null
  $log = Join-Path $buildDir 'verify-build.log'
  $proc = Start-Process -FilePath $uv -ArgumentList @('-r',('"'+$proj+'"'),'-o',('"'+$log+'"')) -WorkingDirectory $firmware -WindowStyle Hidden -PassThru
  if (!$proc.WaitForExit(60000)) { throw 'Keil build still running' }
  $output = Get-Content -LiteralPath $log -Raw
  $output
  if ($proc.ExitCode -ne 0 -or $output -notmatch '0 Error\(s\), 0 Warning\(s\)') { throw 'Keil build failed' }
}