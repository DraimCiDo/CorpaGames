param([Parameter(Mandatory = $true)][string]$DestDir)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$cache = Join-Path $PSScriptRoot '../../.cache/windows-tools'
$helpers = Join-Path $DestDir 'helpers'
New-Item -ItemType Directory -Force -Path $cache, $helpers | Out-Null
$manifest = Get-Content (Join-Path $PSScriptRoot 'windows-dependencies.json') -Raw | ConvertFrom-Json

foreach ($name in @('python', 'sevenzip')) {
    $item = $manifest.$name
    $archive = Join-Path $cache "$name.download"
    if (-not (Test-Path -LiteralPath $archive) -or
        (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $item.sha256) {
        Invoke-WebRequest -Uri $item.url -OutFile $archive
    }
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $item.sha256) {
        Remove-Item -LiteralPath $archive -Force
        throw "Checksum mismatch: $name"
    }
}

tar -xzf (Join-Path $cache 'python.download') -C $helpers
if ($LASTEXITCODE -ne 0) { throw 'Python extraction failed' }

$sevenZip = Get-Command 7z.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -First 1
if (-not $sevenZip) { $sevenZip = Join-Path $env:ProgramFiles '7-Zip/7z.exe' }
if (-not (Test-Path -LiteralPath $sevenZip)) { throw '7-Zip is required to package Windows tools' }
& $sevenZip e (Join-Path $cache 'sevenzip.download') "-o$helpers" -y 7z.exe 7z.dll License.txt
if ($LASTEXITCODE -ne 0) { throw '7-Zip extraction failed' }
Move-Item -LiteralPath (Join-Path $helpers 'License.txt') -Destination (Join-Path $helpers '7zip-LICENSE.txt') -Force

foreach ($file in @('python/python.exe', '7z.exe', '7z.dll')) {
    if (-not (Test-Path -LiteralPath (Join-Path $helpers $file))) { throw "Bundled tool missing: $file" }
}
