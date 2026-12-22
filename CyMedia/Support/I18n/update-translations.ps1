[CmdletBinding()]
param(
    [string]$QtBinDir = $env:CYMEDIA_QT_BIN_DIR
)

$ErrorActionPreference = 'Stop'

$i18nDir = (Resolve-Path -LiteralPath $PSScriptRoot).Path
$cyMediaDir = (Resolve-Path -LiteralPath (Join-Path $i18nDir '..\..')).Path

if ([string]::IsNullOrWhiteSpace($QtBinDir)) {
    $lupdateCommand = Get-Command lupdate.exe -ErrorAction SilentlyContinue
    if ($lupdateCommand) {
        $QtBinDir = Split-Path -Parent $lupdateCommand.Path
    }
    elseif (-not [string]::IsNullOrWhiteSpace($env:QTDIR)) {
        $QtBinDir = Join-Path $env:QTDIR 'bin'
    }
}

if ([string]::IsNullOrWhiteSpace($QtBinDir)) {
    throw '找不到 Qt 工具目录。请传入 -QtBinDir <Qt的bin目录>，或把 lupdate.exe 加入 PATH。'
}

$QtBinDir = (Resolve-Path -LiteralPath $QtBinDir).Path
$lupdate = Join-Path $QtBinDir 'lupdate.exe'
$lrelease = Join-Path $QtBinDir 'lrelease.exe'
foreach ($tool in @($lupdate, $lrelease)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw "找不到 Qt 工具：$tool"
    }
}

# Qt 的 context 与类所在命名空间绑定，因此必须一次扫描所有会使用 tr() 的主库模块。
# 不要把这份清单拆回单个模块工程；单独扫描某个模块会把其他模块的条目当作 obsolete 删除。
$sourceDirs = @('Calc', 'Image', 'Video', 'View', 'common') |
    ForEach-Object { Join-Path $cyMediaDir $_ } |
    Where-Object { Test-Path -LiteralPath $_ -PathType Container }

$zhTs = Join-Path $i18nDir 'CyMedia_zh_CN.ts'
$enTs = Join-Path $i18nDir 'CyMedia_en_US.ts'
$zhQm = Join-Path $i18nDir 'CyMedia_zh_CN.qm'
$enQm = Join-Path $i18nDir 'CyMedia_en_US.qm'
foreach ($ts in @($zhTs, $enTs)) {
    if (-not (Test-Path -LiteralPath $ts -PathType Leaf)) {
        throw "缺少翻译源文件：$ts"
    }
}

$lupdateArgs = @('-no-obsolete', '-locations', 'none') + @($sourceDirs) +
    @('-ts', $zhTs, $enTs)
& $lupdate @lupdateArgs
if ($LASTEXITCODE -ne 0) {
    throw "lupdate 失败，退出码：$LASTEXITCODE"
}

# 英文是源语言，未完成的条目不会进入 en_US.qm；中文缺失则给出明确警告。
& $lrelease -nounfinished -silent $zhTs -qm $zhQm
if ($LASTEXITCODE -ne 0) {
    throw "lrelease 处理中文翻译失败，退出码：$LASTEXITCODE"
}
& $lrelease -nounfinished -silent $enTs -qm $enQm
if ($LASTEXITCODE -ne 0) {
    throw "lrelease 处理英文翻译失败，退出码：$LASTEXITCODE"
}

[xml]$zhDoc = Get-Content -LiteralPath $zhTs -Raw -Encoding UTF8
$unfinished = 0
$messageCount = 0
foreach ($context in @($zhDoc.TS.context)) {
    foreach ($message in @($context.message)) {
        $messageCount++
        $translation = $message.translation
        $text = if ($null -ne $translation) { [string]$translation } else { '' }
        $type = if ($null -ne $translation) { [string]$translation.type } else { '' }
        if ([string]::IsNullOrWhiteSpace($text) -or
            $type -eq 'unfinished' -or $type -eq 'obsolete' -or $type -eq 'vanished') {
            $unfinished++
        }
    }
}

if ($unfinished -gt 0) {
    Write-Warning "中文翻译还有 $unfinished/$messageCount 条未完成，请编辑 $zhTs 后重新运行本脚本生成 qm。"
}
Write-Host "翻译已更新：$messageCount 条中文消息，$unfinished 条待翻译；输出目录 $i18nDir"
