param(
    [string]$DestDir = "",
    [string]$TarballPath = ""
)

$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ([string]::IsNullOrWhiteSpace($DestDir)) {
    $DestDir = Join-Path $Root "third_party\utf8proc"
}
$LicenseArchive = Join-Path $Root "third_party\licenses\utf8proc-2.12.0-LICENSE.md"

$Utf8ProcVersion = "2.12.0"
$UnicodeVersion = "18.0.0"
$UpstreamCommit = "79cdd5ab40c79afa559f689ffc13b76812dee1ac"
$SourceUrl = "https://github.com/JuliaStrings/utf8proc/releases/download/v2.12.0/utf8proc-2.12.0.tar.gz"
$ExpectedSha256 = "a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb"

$StampFile = Join-Path $DestDir ".arcx_utf8proc.stamp"
$MetaFile = Join-Path $DestDir ".arcx_utf8proc_metadata.json"

function Test-Utf8ProcDir {
    param([string]$Dir)
    $ExpectedHashes = @{
        "utf8proc.h"      = "08da85e820efaa3613500946c26b2dc427a07f76001ed7c16bc90f298b814c35"
        "utf8proc.c"      = "f38438eb986ba7eedad0f2e820a70fae1aaf05197364ba0381a5e84775099ef8"
        "utf8proc_data.c" = "b4911d4162d216afa612317a9b981851e15d672f4d93b25f3a1eb986f8c0aedb"
        "LICENSE.md"      = "3b510150d34f248a221bb88e1d811238d6c6c18b51231822c42974c39bb07256"
    }
    foreach ($Req in $ExpectedHashes.Keys) {
        $FullPath = Join-Path $Dir $Req
        if (-not (Test-Path $FullPath)) {
            return $false
        }
        $ActualHash = (Get-FileHash -Path $FullPath -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($ActualHash -ne $ExpectedHashes[$Req]) {
            Write-Warning "Per-file SHA-256 mismatch for $FullPath (got $ActualHash, expected $($ExpectedHashes[$Req]))"
            return $false
        }
    }
    $HeaderText = Get-Content -Path (Join-Path $Dir "utf8proc.h") -Raw -Encoding UTF8
    if ($HeaderText -notmatch '(?m)^\s*#\s*define\s+UTF8PROC_VERSION_MAJOR\s+2\b') { return $false }
    if ($HeaderText -notmatch '(?m)^\s*#\s*define\s+UTF8PROC_VERSION_MINOR\s+12\b') { return $false }
    if ($HeaderText -notmatch '(?m)^\s*#\s*define\s+UTF8PROC_VERSION_PATCH\s+0\b') { return $false }
    return $true
}

if ((Test-Path $StampFile) -and (Test-Path $MetaFile)) {
    $ExistingStamp = (Get-Content -Path $StampFile -Raw).Trim().ToLowerInvariant()
    if ($ExistingStamp -eq $ExpectedSha256 -and (Test-Utf8ProcDir -Dir $DestDir)) {
        Write-Output "UTF8PROC_VERSION=$Utf8ProcVersion (UNICODE $UnicodeVersion)"
        Write-Output "UTF8PROC_SHA256=$ExpectedSha256 (ALREADY_VERIFIED)"
        Write-Output "UTF8PROC_SOURCE_DIR=$DestDir"
        exit 0
    }
}

$TempWork = Join-Path ([System.IO.Path]::GetTempPath()) ("arcx_utf8proc_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TempWork -Force | Out-Null

try {
    $Tarball = Join-Path $TempWork "utf8proc-$Utf8ProcVersion.tar.gz"

    if ([string]::IsNullOrWhiteSpace($TarballPath) -and -not [string]::IsNullOrWhiteSpace($env:ARCX_UTF8PROC_TARBALL)) {
        $TarballPath = $env:ARCX_UTF8PROC_TARBALL
    }

    if (-not [string]::IsNullOrWhiteSpace($TarballPath)) {
        if (-not (Test-Path $TarballPath)) {
            throw "Provided tarball does not exist: $TarballPath"
        }
        Copy-Item -Path $TarballPath -Destination $Tarball -Force
    } else {
        Write-Host "Downloading official utf8proc $Utf8ProcVersion from $SourceUrl ..."
        $ProgressPreference = "SilentlyContinue"
        try {
            Invoke-WebRequest -Uri $SourceUrl -OutFile $Tarball -UseBasicParsing
        } catch {
            throw "Failed to download utf8proc $Utf8ProcVersion from $SourceUrl ($($_.Exception.Message)). Download manually and pass -TarballPath <file> or set ARCX_UTF8PROC_TARBALL."
        }
    }

    $ActualSha256 = (Get-FileHash -Path $Tarball -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($ActualSha256 -ne $ExpectedSha256) {
        throw "SHA-256 verification FAILED for utf8proc-$Utf8ProcVersion.tar.gz! Expected $ExpectedSha256, got $ActualSha256. Aborting before extraction."
    }

    $ExtractTmp = Join-Path $TempWork "extract"
    New-Item -ItemType Directory -Path $ExtractTmp -Force | Out-Null
    & tar -xzf $Tarball -C $ExtractTmp
    if ($LASTEXITCODE -ne 0) {
        throw "tar extraction failed with exit code $LASTEXITCODE"
    }

    $SrcSubdir = Join-Path $ExtractTmp "utf8proc-$Utf8ProcVersion"
    if (-not (Test-Utf8ProcDir -Dir $SrcSubdir)) {
        throw "Extracted utf8proc directory failed structure or version verification: $SrcSubdir"
    }

    if (Test-Path $DestDir) {
        Remove-Item -Path $DestDir -Recurse -Force
    }
    $ParentDir = Split-Path -Parent $DestDir
    if (-not (Test-Path $ParentDir)) {
        New-Item -ItemType Directory -Path $ParentDir -Force | Out-Null
    }
    Move-Item -Path $SrcSubdir -Destination $DestDir

    Set-Content -Path $StampFile -Value $ExpectedSha256 -Encoding ASCII -NoNewline
    $MetaObj = [ordered]@{
        name            = "utf8proc"
        version         = $Utf8ProcVersion
        unicode_version = $UnicodeVersion
        upstream_commit = $UpstreamCommit
        source_url      = $SourceUrl
        sha256          = $ExpectedSha256
        license         = "MIT AND Unicode-DFS-2016"
    }
    ($MetaObj | ConvertTo-Json -Depth 4) | Set-Content -Path $MetaFile -Encoding UTF8

    $LicenseParent = Split-Path -Parent $LicenseArchive
    if (-not (Test-Path $LicenseParent)) {
        New-Item -ItemType Directory -Path $LicenseParent -Force | Out-Null
    }
    Copy-Item -Path (Join-Path $DestDir "LICENSE.md") -Destination $LicenseArchive -Force

    Write-Output "UTF8PROC_VERSION=$Utf8ProcVersion (UNICODE $UnicodeVersion)"
    Write-Output "UTF8PROC_COMMIT=$UpstreamCommit"
    Write-Output "UTF8PROC_SHA256=$ExpectedSha256 (VERIFIED)"
    Write-Output "UTF8PROC_SOURCE_DIR=$DestDir"
} finally {
    Remove-Item -Path $TempWork -Recurse -Force -ErrorAction SilentlyContinue
}
