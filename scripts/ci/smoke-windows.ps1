param(
    [Parameter(Mandatory = $true)][string]$Installer,
    [Parameter(Mandatory = $true)][string]$Version
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Installer = (Resolve-Path $Installer).Path
$probe = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../.cache/windows-smoke'))
$appDir = Join-Path $probe 'installed app'
New-Item -ItemType Directory -Force -Path $appDir | Out-Null
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
foreach ($name in @('QT_PLUGIN_PATH', 'QML_IMPORT_PATH', 'QML2_IMPORT_PATH', 'PYTHONHOME', 'PYTHONPATH')) {
    Remove-Item "Env:$name" -ErrorAction SilentlyContinue
}
$env:QT_QUICK_BACKEND = 'software'
$env:QT_QPA_PLATFORM = 'windows'
$env:QT_LOGGING_TO_CONSOLE = '1'
$dataDir = Join-Path ([Environment]::GetFolderPath('ApplicationData')) 'CorpaGames/CorpaGames'
$log = Join-Path $dataDir 'run.log'
$app = $null

function Stop-InstalledApp {
    Get-Process arachnel_app -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq (Join-Path $appDir 'arachnel_app.exe') } |
        Stop-Process -Force
}

try {
    foreach ($attempt in 1..2) {
        $setup = Start-Process -FilePath $Installer -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES',
            '/NORESTART', "/DIR=`"$appDir`"") -PassThru
        if (-not $setup.WaitForExit(180000)) { throw 'Installer did not finish within three minutes' }
        if ($setup.ExitCode -ne 0) { throw "Installer failed: $($setup.ExitCode)" }
        Stop-InstalledApp
        if ($attempt -eq 1) {
            New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
            Set-Content (Join-Path $dataDir 'upgrade-sentinel.txt') 'preserve player data'
        }
    }
    if ((Get-Content (Join-Path $dataDir 'upgrade-sentinel.txt') -Raw).Trim() -ne 'preserve player data') {
        throw 'Launcher update changed player data'
    }
    $env:PATH = "$(Join-Path $appDir 'helpers/python');$(Join-Path $appDir 'helpers');$env:PATH"
    Push-Location $probe
    try {
        & (Join-Path $appDir 'helpers/python/python.exe') -c @'
import bz2, lzma, sqlite3, ssl, urllib.request, zipfile
from pathlib import Path
print(ssl.OPENSSL_VERSION)
with urllib.request.urlopen('https://github.com/DraimCiDo/CorpaGames', timeout=60) as response:
    assert response.status == 200
Path('payload.txt').write_text('CorpaGames packaging check')
with zipfile.ZipFile('payload.zip', 'w') as archive:
    archive.write('payload.txt')
'@
        if ($LASTEXITCODE -ne 0) { throw 'Bundled Python failed' }
        & (Join-Path $appDir 'helpers/7z.exe') x -y -oarchive-test payload.zip
        if ($LASTEXITCODE -ne 0) { throw 'Bundled 7-Zip failed' }
        if ((Get-Content archive-test/payload.txt -Raw) -ne 'CorpaGames packaging check') {
            throw 'Archive extraction changed the payload'
        }
    } finally { Pop-Location }
    foreach ($sourceId in @('freetp', 'online-fix', 'igruha')) {
        & (Join-Path $appDir 'helpers/python/python.exe') (Join-Path $appDir "plugins/$sourceId/tools/catalog_sync.py") --help
        if ($LASTEXITCODE -ne 0) { throw "Bundled catalog tools failed: $sourceId" }
    }
    $oldPlugin = Join-Path $dataDir 'plugins/igruha'
    New-Item -ItemType Directory -Force -Path $oldPlugin | Out-Null
    Set-Content (Join-Path $oldPlugin 'plugin.json') '{"id":"igruha","name":"Old Qt plugin","library":"igruha_plugin","version":"99.0.0","apiVersion":4}'
    Set-Content (Join-Path $oldPlugin 'igruha_plugin.dll') 'incompatible Qt library fixture'
    Remove-Item -LiteralPath $log -ErrorAction SilentlyContinue
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $app = Start-Process (Join-Path $appDir 'arachnel_app.exe') -PassThru `
        -RedirectStandardOutput (Join-Path $probe 'stdout.log') `
        -RedirectStandardError (Join-Path $probe 'stderr.log')
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Seconds 2
        if ($app.HasExited) { throw "Installed launcher exited: $($app.ExitCode)" }
        if ((Test-Path -LiteralPath $log) -and (Select-String -Path $log -Pattern 'Plugin loaded: online-fix' -Quiet)) { break }
    }
    Start-Sleep -Seconds 5
    if ($app.HasExited) { throw "Installed launcher exited: $($app.ExitCode)" }
    $startup = Get-Content -LiteralPath $log -Raw
    if (-not $startup.Contains("CorpaGames $Version started")) { throw 'Installed version mismatch' }
    foreach ($sourceId in @('freetp', 'online-fix', 'igruha')) {
        if ($startup -notmatch "Plugin loaded: $sourceId .*installed app[/\\]plugins[/\\]") {
            throw "Installed source plugin did not load: $sourceId"
        }
    }
    if ($startup -match 'Failed to load.*QML|failed to load component|module .* is not installed|Cannot load library|Binding loop detected|undefined symbol') {
        throw 'Installed launcher reported a runtime error'
    }
    Write-Host 'Windows installation, update, GUI, plugins, Python HTTPS and archive tools passed'
} finally {
    Stop-InstalledApp
    if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log }
    foreach ($name in @('stdout.log', 'stderr.log')) {
        $output = Join-Path $probe $name
        if (Test-Path -LiteralPath $output) { Get-Content -LiteralPath $output }
    }
}
