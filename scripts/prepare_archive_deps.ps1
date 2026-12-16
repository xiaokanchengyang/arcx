param(
    [ValidateSet("offline", "download")]
    [string]$Mode = "offline",
    [ValidateSet("win-msvc", "win-clang")]
    [string]$Toolchain = "win-msvc",
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$BuildType = "Release",
    [ValidateSet("ON", "OFF")]
    [string]$EnableBZip2 = "ON",
    [string]$OnlyDeps = "",
    [switch]$SkipBuild,
    [switch]$FailOnSrcMismatch,
    [switch]$FunctionsOnly
)

$ErrorActionPreference = "Stop"

$DownloadRetries = 2
if (-not [string]::IsNullOrWhiteSpace($env:ARCX_DOWNLOAD_RETRIES)) {
    if (-not [int]::TryParse($env:ARCX_DOWNLOAD_RETRIES, [ref]$DownloadRetries) -or $DownloadRetries -lt 1 -or $DownloadRetries -gt 5) {
        throw "ARCX_DOWNLOAD_RETRIES must be an integer between 1 and 5 (got '$($env:ARCX_DOWNLOAD_RETRIES)')"
    }
}
$DownloadRetryDelaySec = 1
if (-not [string]::IsNullOrWhiteSpace($env:ARCX_DOWNLOAD_RETRY_DELAY_SEC)) {
    if (-not [int]::TryParse($env:ARCX_DOWNLOAD_RETRY_DELAY_SEC, [ref]$DownloadRetryDelaySec) -or $DownloadRetryDelaySec -lt 0 -or $DownloadRetryDelaySec -gt 10) {
        throw "ARCX_DOWNLOAD_RETRY_DELAY_SEC must be an integer between 0 and 10 (got '$($env:ARCX_DOWNLOAD_RETRY_DELAY_SEC)')"
    }
}
if (-not [string]::IsNullOrWhiteSpace($OnlyDeps) -and -not $SkipBuild) {
    throw "-OnlyDeps requires -SkipBuild so partial staged builds cannot occur."
}

function Test-ShouldProcessDep {
    param([string]$DepName)
    if ([string]::IsNullOrWhiteSpace($OnlyDeps)) { return $true }
    $tokens = @($OnlyDeps -split '[,;\s]+' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    return ($tokens -contains $DepName)
}

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$CacheDir = if ($env:ARCX_DEPS_CACHE_DIR) { $env:ARCX_DEPS_CACHE_DIR } else { Join-Path $Root "third_party\cache" }
$SrcBase = if ($env:ARCX_DEPS_SRC_DIR) { $env:ARCX_DEPS_SRC_DIR } else { Join-Path $Root "third_party\src" }
$BuildBase = if ($env:ARCX_DEPS_BUILD_DIR) { $env:ARCX_DEPS_BUILD_DIR } else { Join-Path $Root "third_party\build" }
$LicenseDir = Join-Path $Root "third_party\licenses"
$BZip2CMake = Join-Path $Root "scripts\cmake\bzip2_1.0.8_CMakeLists.txt"

$StagedPrefix = if ($env:ARCX_ARCHIVE_STAGED_PREFIX) { $env:ARCX_ARCHIVE_STAGED_PREFIX } else { Join-Path $Root "third_party\staged\$Toolchain" }
$ToolBuildDir = Join-Path $BuildBase $Toolchain
$LogDir = if ($env:ARCX_DEPS_LOG_DIR) { $env:ARCX_DEPS_LOG_DIR } else { Join-Path $ToolBuildDir "logs" }

if (-not $FunctionsOnly) {
    foreach ($d in @($CacheDir, $SrcBase, $ToolBuildDir, $StagedPrefix, $LicenseDir, $LogDir)) {
        New-Item -ItemType Directory -Path $d -Force | Out-Null
    }
}

function Get-FileHashLower {
    param([string]$Path, [string]$Algorithm = "SHA256")
    if ($Algorithm.ToUpperInvariant() -eq "SHA256") {
        $sha = [System.Security.Cryptography.SHA256]::Create()
    } elseif ($Algorithm.ToUpperInvariant() -eq "SHA512") {
        $sha = [System.Security.Cryptography.SHA512]::Create()
    } else {
        throw "Unsupported hash algorithm: $Algorithm"
    }
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $bytes = $sha.ComputeHash($fs)
        return ([System.BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant()
    } finally {
        $fs.Dispose()
        $sha.Dispose()
    }
}

function Get-BytesSha256Lower {
    param([byte[]]$Data)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $bytes = $sha.ComputeHash($Data)
        return ([System.BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant()
    } finally {
        $sha.Dispose()
    }
}

function Get-RelativePosixPath {
    param([string]$BaseDir, [string]$TargetPath)
    $baseFull = [System.IO.Path]::GetFullPath($BaseDir).TrimEnd('\', '/')
    $targFull = [System.IO.Path]::GetFullPath($TargetPath)
    if ($targFull.Length -gt $baseFull.Length -and $targFull.StartsWith($baseFull, [System.StringComparison]::OrdinalIgnoreCase)) {
        $sub = $targFull.Substring($baseFull.Length).TrimStart('\', '/')
        return $sub.Replace('\', '/')
    }
    return $targFull.Replace('\', '/')
}

function Get-SrcTreeScan {
    param([string]$DepName, [string]$OutDir)
    $outFull = [System.IO.Path]::GetFullPath($OutDir).TrimEnd('\', '/')
    $items = @{}
    $wrapperPresent = $false
    $metaNames = @(".arcx_src_hash", ".arcx_src_manifest.sha256")
    $allFiles = Get-ChildItem -Path $outFull -Recurse -File -Force
    foreach ($f in $allFiles) {
        if (($f.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
            continue
        }
        $rel = $f.FullName.Substring($outFull.Length).TrimStart('\', '/').Replace('\', '/')
        if ($rel -in $metaNames) { continue }
        if ($DepName -eq "bzip2" -and $rel -eq "CMakeLists.txt") {
            $wrapperPresent = $true
            continue
        }
        $items[$rel] = Get-FileHashLower -Path $f.FullName -Algorithm "SHA256"
    }
    return [pscustomobject]@{
        Items          = $items
        WrapperPresent = $wrapperPresent
    }
}

function Invoke-VerifyOrGenerateSrcManifest {
    param([string]$Action, [string]$DepName, [string]$OutDir)
    $ManifestPath = Join-Path $OutDir ".arcx_src_manifest.sha256"
    $scan = Get-SrcTreeScan -DepName $DepName -OutDir $OutDir
    $actual = $scan.Items

    if ($Action -eq "generate") {
        if ($scan.WrapperPresent) {
            throw "[$DepName] Unexpected CMakeLists.txt inside fresh upstream extract"
        }
        $sb = New-Object System.Text.StringBuilder
        foreach ($k in ($actual.Keys | Sort-Object)) {
            [void]$sb.Append("$($actual[$k])  $k`n")
        }
        $bytes = [System.Text.Encoding]::UTF8.GetBytes($sb.ToString())
        [System.IO.File]::WriteAllBytes($ManifestPath, $bytes)
        return [pscustomobject]@{
            Ok     = $true
            Reason = ""
            Sha256 = (Get-BytesSha256Lower -Data $bytes)
            Count  = $actual.Count
        }
    }

    if (-not (Test-Path $ManifestPath)) {
        return [pscustomobject]@{ Ok = $false; Reason = "missing .arcx_src_manifest.sha256"; Sha256 = ""; Count = 0 }
    }
    $expected = @{}
    foreach ($line in (Get-Content -Path $ManifestPath -Encoding UTF8)) {
        if ([string]::IsNullOrWhiteSpace($line)) { continue }
        $idx = $line.IndexOf("  ")
        if ($idx -ne 64) {
            return [pscustomobject]@{ Ok = $false; Reason = "malformed manifest line: $line"; Sha256 = ""; Count = 0 }
        }
        $expected[$line.Substring(66)] = $line.Substring(0, 64)
    }

    if ($scan.WrapperPresent -and $DepName -eq "bzip2") {
        if (-not (Test-Path $BZip2CMake)) {
            return [pscustomobject]@{ Ok = $false; Reason = "missing reference bzip2 wrapper CMakeLists.txt"; Sha256 = ""; Count = 0 }
        }
        $gotW = Get-FileHashLower -Path (Join-Path $OutDir "CMakeLists.txt") -Algorithm "SHA256"
        $expW = Get-FileHashLower -Path $BZip2CMake -Algorithm "SHA256"
        if ($gotW -ne $expW) {
            return [pscustomobject]@{ Ok = $false; Reason = "tampered bzip2/CMakeLists.txt (got=$gotW, exp=$expW)"; Sha256 = ""; Count = 0 }
        }
    }

    foreach ($k in ($expected.Keys | Sort-Object)) {
        if (-not $actual.ContainsKey($k)) {
            return [pscustomobject]@{ Ok = $false; Reason = "missing upstream file: $k"; Sha256 = ""; Count = 0 }
        }
        if ($actual[$k] -ne $expected[$k]) {
            return [pscustomobject]@{ Ok = $false; Reason = "modified file: $k"; Sha256 = ""; Count = 0 }
        }
    }
    foreach ($k in ($actual.Keys | Sort-Object)) {
        if (-not $expected.ContainsKey($k)) {
            return [pscustomobject]@{ Ok = $false; Reason = "unexpected extra file: $k"; Sha256 = ""; Count = 0 }
        }
    }

    $mBytes = [System.IO.File]::ReadAllBytes($ManifestPath)
    return [pscustomobject]@{
        Ok     = $true
        Reason = ""
        Sha256 = (Get-BytesSha256Lower -Data $mBytes)
        Count  = $actual.Count
    }
}

$DepInputRecords = [ordered]@{}

try { Add-Type -AssemblyName System.Net.Http -ErrorAction Stop } catch {}
[System.Net.ServicePointManager]::SecurityProtocol = [System.Net.ServicePointManager]::SecurityProtocol -bor [System.Net.SecurityProtocolType]::Tls12

function Test-DownloadedArchivePayload {
    param(
        [string]$FileName,
        [string]$TmpPath,
        [int]$HttpStatus,
        [string]$ContentType,
        [Nullable[long]]$ContentLength
    )

    if ($HttpStatus -lt 200 -or $HttpStatus -ge 400) {
        return [pscustomobject]@{ Ok = $false; Category = "HTTP_REQUEST_ERROR"; Reason = "unexpected HTTP status $HttpStatus"; ActualBytes = 0 }
    }
    if (-not (Test-Path $TmpPath)) {
        return [pscustomobject]@{ Ok = $false; Category = "DOWNLOAD_CONTENT_INVALID"; Reason = "downloaded temp file missing"; ActualBytes = 0 }
    }

    $fi = Get-Item -Path $TmpPath
    [long]$actualBytes = $fi.Length
    if ($actualBytes -le 0) {
        return [pscustomobject]@{ Ok = $false; Category = "DOWNLOAD_CONTENT_INVALID"; Reason = "empty downloaded payload (0 bytes)"; ActualBytes = 0 }
    }
    if ($null -ne $ContentLength -and $actualBytes -ne [long]$ContentLength) {
        return [pscustomobject]@{ Ok = $false; Category = "DOWNLOAD_CONTENT_INVALID"; Reason = "Content-Length mismatch (header=$ContentLength, downloaded=$actualBytes)"; ActualBytes = $actualBytes }
    }

    $ctypeNorm = ($ContentType -split ';', 2)[0].Trim().ToLowerInvariant()
    $badCtypes = @("text/html", "application/xhtml+xml", "text/plain", "application/json", "text/xml", "application/xml")
    if ($ctypeNorm.StartsWith("text/") -or ($badCtypes -contains $ctypeNorm)) {
        return [pscustomobject]@{ Ok = $false; Category = "DOWNLOAD_CONTENT_INVALID"; Reason = "rejected non-archive Content-Type '$ContentType'"; ActualBytes = $actualBytes }
    }

    $headLen = [int][Math]::Min(512L, $actualBytes)
    $headBytes = New-Object byte[] $headLen
    $tailBytes = New-Object byte[] 2
    $fs = [System.IO.File]::OpenRead($TmpPath)
    try {
        [void]$fs.Read($headBytes, 0, $headLen)
        if ($actualBytes -ge 2) {
            $fs.Seek($actualBytes - 2, [System.IO.SeekOrigin]::Begin) | Out-Null
            [void]$fs.Read($tailBytes, 0, 2)
        }
    } finally {
        $fs.Dispose()
    }

    $headAscii = [System.Text.Encoding]::ASCII.GetString($headBytes).TrimStart(" ", "`t", "`r", "`n").ToLowerInvariant()
    foreach ($pfx in @("<!doctype", "<html", "<head", "<body", "<?xml", "{")) {
        if ($headAscii.StartsWith($pfx)) {
            return [pscustomobject]@{ Ok = $false; Category = "DOWNLOAD_CONTENT_INVALID"; Reason = "payload starts with text/markup signature '$pfx'"; ActualBytes = $actualBytes }
        }
    }

    if ($FileName.EndsWith(".tar.xz")) {
        if ($actualBytes -lt 32) {
            return [pscustomobject]@{ Ok = $false; Category = "ARCHIVE_INTEGRITY_ERROR"; Reason = "truncated .tar.xz payload ($actualBytes bytes < 32)"; ActualBytes = $actualBytes }
        }
        $isXzHdr = ($headBytes[0] -eq 0xFD -and $headBytes[1] -eq 0x37 -and $headBytes[2] -eq 0x7A -and $headBytes[3] -eq 0x58 -and $headBytes[4] -eq 0x5A -and $headBytes[5] -eq 0x00)
        if (-not $isXzHdr) {
            $gotHex = ([System.BitConverter]::ToString($headBytes, 0, [Math]::Min(6, $headLen)) -replace '-', '').ToLowerInvariant()
            return [pscustomobject]@{ Ok = $false; Category = "ARCHIVE_INTEGRITY_ERROR"; Reason = "invalid .tar.xz header magic (got $gotHex)"; ActualBytes = $actualBytes }
        }
        if ($tailBytes[0] -ne 0x59 -or $tailBytes[1] -ne 0x5A) {
            $gotTail = ([System.BitConverter]::ToString($tailBytes) -replace '-', '').ToLowerInvariant()
            return [pscustomobject]@{ Ok = $false; Category = "ARCHIVE_INTEGRITY_ERROR"; Reason = "truncated or invalid .tar.xz footer magic (got $gotTail)"; ActualBytes = $actualBytes }
        }
    } elseif ($FileName.EndsWith(".tar.gz")) {
        if ($actualBytes -lt 20) {
            return [pscustomobject]@{ Ok = $false; Category = "ARCHIVE_INTEGRITY_ERROR"; Reason = "truncated .tar.gz payload ($actualBytes bytes < 20)"; ActualBytes = $actualBytes }
        }
        if ($headLen -lt 3 -or $headBytes[0] -ne 0x1F -or $headBytes[1] -ne 0x8B -or $headBytes[2] -ne 0x08) {
            return [pscustomobject]@{ Ok = $false; Category = "ARCHIVE_INTEGRITY_ERROR"; Reason = "invalid .tar.gz header magic"; ActualBytes = $actualBytes }
        }
    }

    return [pscustomobject]@{ Ok = $true; Category = ""; Reason = ""; ActualBytes = $actualBytes }
}

function New-DownloadAttemptResult {
    param(
        [bool]$Ok,
        [string]$Category = "",
        [string]$Reason = "",
        [string]$HttpStatus = "000",
        [string]$ContentType = "none",
        [long]$ActualBytes = 0,
        [string]$EffectiveUrl = "",
        [string]$UsedUrl = "",
        [string]$Hash = ""
    )
    return [pscustomobject]@{
        Ok           = $Ok
        Category     = $Category
        Reason       = $Reason
        HttpStatus   = $HttpStatus
        ContentType  = $ContentType
        ActualBytes  = $ActualBytes
        EffectiveUrl = $EffectiveUrl
        UsedUrl      = $UsedUrl
        Hash         = $Hash
    }
}

function Invoke-DownloadSingleAttempt {
    param(
        [string]$Name,
        [string]$FileName,
        [string]$CandidateUrl,
        [string]$Algo,
        [string]$ExpectedHash,
        [string]$TmpPath
    )

    $handler = New-Object System.Net.Http.HttpClientHandler
    $handler.AllowAutoRedirect = $true
    $handler.MaxAutomaticRedirections = 10
    $handler.AutomaticDecompression = [System.Net.DecompressionMethods]::None
    $client = New-Object System.Net.Http.HttpClient($handler)
    $client.Timeout = [TimeSpan]::FromSeconds(300)
    [void]$client.DefaultRequestHeaders.UserAgent.TryParseAdd("ARCX-DepFetcher/1.0")

    $httpStatus = 0
    $effUrl = $CandidateUrl
    $contentType = "unknown"
    [Nullable[long]]$contentLength = $null

    try {
        try {
            $resp = $client.GetAsync($CandidateUrl, [System.Net.Http.HttpCompletionOption]::ResponseHeadersRead).GetAwaiter().GetResult()
        } catch {
            $msg = $_.Exception.Message -replace "`r|`n", " "
            return (New-DownloadAttemptResult -Ok $false -Category "HTTP_REQUEST_ERROR" -Reason $msg -HttpStatus "000" -ContentType "none" -ActualBytes 0 -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
        }
        try {
            $httpStatus = [int]$resp.StatusCode
            if ($null -ne $resp.RequestMessage -and $null -ne $resp.RequestMessage.RequestUri) {
                $effUrl = $resp.RequestMessage.RequestUri.AbsoluteUri
            }
            if ($null -ne $resp.Content -and $null -ne $resp.Content.Headers.ContentType) {
                $contentType = $resp.Content.Headers.ContentType.MediaType
            }
            if ($null -ne $resp.Content) {
                $contentLength = $resp.Content.Headers.ContentLength
            }
            if ($httpStatus -lt 200 -or $httpStatus -ge 400) {
                return (New-DownloadAttemptResult -Ok $false -Category "HTTP_REQUEST_ERROR" -Reason "unexpected HTTP status $httpStatus" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes 0 -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
            }
            try {
                $inStream = $resp.Content.ReadAsStreamAsync().GetAwaiter().GetResult()
                try {
                    $outStream = [System.IO.File]::Create($TmpPath)
                    try {
                        $inStream.CopyTo($outStream)
                    } finally {
                        $outStream.Dispose()
                    }
                } finally {
                    $inStream.Dispose()
                }
            } catch {
                $ioMsg = $_.Exception.Message -replace "`r|`n", " "
                return (New-DownloadAttemptResult -Ok $false -Category "DOWNLOAD_CONTENT_INVALID" -Reason "failed writing temp download file '$TmpPath': $ioMsg" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes 0 -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
            }
        } finally {
            $resp.Dispose()
        }
    } finally {
        $client.Dispose()
        $handler.Dispose()
    }

    $chk = Test-DownloadedArchivePayload -FileName $FileName -TmpPath $TmpPath -HttpStatus $httpStatus -ContentType $contentType -ContentLength $contentLength
    if (-not $chk.Ok) {
        return (New-DownloadAttemptResult -Ok $false -Category $chk.Category -Reason $chk.Reason -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
    }

    if ($FileName.EndsWith(".tar.xz")) {
        $xzCmd = Get-Command xz -ErrorAction SilentlyContinue
        if ($null -ne $xzCmd) {
            $prevEap = $ErrorActionPreference
            $ErrorActionPreference = "Continue"
            $null = & $xzCmd.Source -t $TmpPath 2>$null
            $xzRc = $LASTEXITCODE
            $ErrorActionPreference = $prevEap
            $global:LASTEXITCODE = 0
            if ($xzRc -ne 0) {
                return (New-DownloadAttemptResult -Ok $false -Category "ARCHIVE_INTEGRITY_ERROR" -Reason "xz -t container integrity test failed" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
            }
        }
    } elseif ($FileName.EndsWith(".tar.gz")) {
        $gzCmd = Get-Command gzip -ErrorAction SilentlyContinue
        if ($null -ne $gzCmd) {
            $prevEap = $ErrorActionPreference
            $ErrorActionPreference = "Continue"
            $null = & $gzCmd.Source -t $TmpPath 2>$null
            $gzRc = $LASTEXITCODE
            $ErrorActionPreference = $prevEap
            $global:LASTEXITCODE = 0
            if ($gzRc -ne 0) {
                return (New-DownloadAttemptResult -Ok $false -Category "ARCHIVE_INTEGRITY_ERROR" -Reason "gzip -t container integrity test failed" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
            }
        }
    }

    try {
        $actHash = Get-FileHashLower -Path $TmpPath -Algorithm $Algo
    } catch {
        $hMsg = $_.Exception.Message -replace "`r|`n", " "
        return (New-DownloadAttemptResult -Ok $false -Category "DOWNLOAD_CONTENT_INVALID" -Reason "failed hashing temp download file '$TmpPath': $hMsg" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash "")
    }
    if ($actHash -ne $ExpectedHash) {
        return (New-DownloadAttemptResult -Ok $false -Category "HASH_MISMATCH" -Reason "cryptographic digest mismatch" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash $actHash)
    }

    return (New-DownloadAttemptResult -Ok $true -Category "" -Reason "" -HttpStatus "$httpStatus" -ContentType $contentType -ActualBytes $chk.ActualBytes -EffectiveUrl $effUrl -UsedUrl $CandidateUrl -Hash $actHash)
}

function Invoke-FetchAndVerify {
    param(
        [string]$Name,
        [string]$Version,
        [string]$FileName,
        [string]$Url,
        [string[]]$FallbackUrls = @(),
        [string]$Algo,
        [string]$ExpectedHash,
        [string]$CustomTarball,
        [string]$SubDir,
        [string]$CheckRel,
        [string]$LicenseId,
        [string]$LicenseSrcRel,
        [string]$LicenseDstName
    )

    if (-not (Test-ShouldProcessDep -DepName $Name)) {
        return
    }

    $TargetTar = Join-Path $CacheDir $FileName
    $ActualTarHash = ""
    $SourceKind = "cache"
    $UsedUrl = $Url
    $EffUrl = $Url
    [long]$DlBytes = 0
    $HttpStatusOut = "none"

    if (-not [string]::IsNullOrWhiteSpace($CustomTarball)) {
        if (-not (Test-Path $CustomTarball)) {
            throw "[$Name] Provided tarball does not exist: $CustomTarball"
        }
        $ActualTarHash = Get-FileHashLower -Path $CustomTarball -Algorithm $Algo
        if ($ActualTarHash -ne $ExpectedHash) {
            throw "[$Name] Hash mismatch for user-supplied tarball '$CustomTarball' ($Algo=$ActualTarHash, expected=$ExpectedHash). Refusing to overwrite or proceed."
        }
        Copy-Item -Path $CustomTarball -Destination $TargetTar -Force
        $SourceKind = "custom_tarball"
        $UsedUrl = $CustomTarball
        $EffUrl = $CustomTarball
        $DlBytes = (Get-Item -Path $TargetTar).Length
    } elseif (Test-Path $TargetTar) {
        $ActualTarHash = Get-FileHashLower -Path $TargetTar -Algorithm $Algo
        if ($ActualTarHash -ne $ExpectedHash) {
            throw "[$Name] Hash mismatch for existing cached tarball '$TargetTar' ($Algo=$ActualTarHash, expected=$ExpectedHash). Refusing to overwrite corrupted file."
        }
        $SourceKind = "cache"
        $UsedUrl = $TargetTar
        $EffUrl = $TargetTar
        $DlBytes = (Get-Item -Path $TargetTar).Length
    } else {
        if ($Mode -ne "download") {
            throw "[$Name] Missing '$TargetTar' in offline mode. Re-run with -Mode download or pre-populate cache."
        }

        $overrideVar = "ARCX_$($Name.ToUpperInvariant())_URLS"
        $overrideRaw = [System.Environment]::GetEnvironmentVariable($overrideVar)
        $candidates = New-Object System.Collections.Generic.List[string]
        if (-not [string]::IsNullOrWhiteSpace($overrideRaw)) {
            foreach ($tok in ($overrideRaw -split '[,;\s]+' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })) {
                $candidates.Add($tok)
            }
        } else {
            $candidates.Add($Url)
            foreach ($fu in $FallbackUrls) {
                if (-not [string]::IsNullOrWhiteSpace($fu)) { $candidates.Add($fu) }
            }
        }
        if ($candidates.Count -eq 0) {
            throw "[$Name] No candidate download URLs configured."
        }

        $TmpDl = "$TargetTar.tmp.$([System.Guid]::NewGuid().ToString('N'))"
        $downloadedOk = $false
        $attemptFailures = New-Object System.Collections.Generic.List[string]
        try {
            for ($srcIdx = 0; $srcIdx -lt $candidates.Count; $srcIdx++) {
                $cand = $candidates[$srcIdx]
                for ($attempt = 1; $attempt -le $DownloadRetries; $attempt++) {
                    Remove-Item -Path $TmpDl -Force -ErrorAction SilentlyContinue
                    Write-Output "DOWNLOAD_ATTEMPT name=$Name version=$Version source_index=$srcIdx url=$cand attempt=$attempt/$DownloadRetries"
                    $res = Invoke-DownloadSingleAttempt -Name $Name -FileName $FileName -CandidateUrl $cand -Algo $Algo -ExpectedHash $ExpectedHash -TmpPath $TmpDl
                    if ($res.Ok) {
                        $ActualTarHash = $res.Hash
                        $DlBytes = $res.ActualBytes
                        $HttpStatusOut = $res.HttpStatus
                        $UsedUrl = $res.UsedUrl
                        $EffUrl = $res.EffectiveUrl
                        Write-Output "DOWNLOAD_RESPONSE name=$Name url=$UsedUrl effective_url=$EffUrl http_status=$HttpStatusOut content_type='$($res.ContentType)' bytes=$DlBytes $Algo=$ActualTarHash verification=PASS"
                        if ($srcIdx -eq 0) {
                            $SourceKind = "primary"
                        } else {
                            $SourceKind = "fallback_mirror"
                            Write-Output "DOWNLOAD_FALLBACK_VERIFIED name=$Name source_kind=fallback_mirror primary_url=$($candidates[0]) used_url=$UsedUrl effective_url=$EffUrl bytes=$DlBytes $Algo=$ActualTarHash verification=PASS"
                        }
                        $downloadedOk = $true
                        break
                    }
                    $hashInfo = if ([string]::IsNullOrWhiteSpace($res.Hash)) { "" } else { " actual_$Algo=$($res.Hash) expected_$Algo=$ExpectedHash" }
                    Write-Output "DOWNLOAD_REJECTED name=$Name category=$($res.Category) url=$($res.UsedUrl) effective_url=$($res.EffectiveUrl) http_status=$($res.HttpStatus) content_type='$($res.ContentType)' bytes=$($res.ActualBytes)$hashInfo reason='$($res.Reason)'"
                    $attemptFailures.Add("src#$srcIdx attempt#$attempt url=$cand category=$($res.Category) reason=$($res.Reason)")
                    Remove-Item -Path $TmpDl -Force -ErrorAction SilentlyContinue
                    if ($attempt -lt $DownloadRetries -and $DownloadRetryDelaySec -gt 0) {
                        Start-Sleep -Seconds $DownloadRetryDelaySec
                    }
                }
                if ($downloadedOk) { break }
            }

            if (-not $downloadedOk) {
                throw "[$Name] All download attempts ($($candidates.Count) source(s) x $DownloadRetries attempt(s)) FAILED validation against $Algo=$ExpectedHash. Details: $($attemptFailures -join '; '). Aborted before extraction."
            }
            Move-Item -Path $TmpDl -Destination $TargetTar -Force
        } finally {
            Remove-Item -Path $TmpDl -Force -ErrorAction SilentlyContinue
        }
    }

    Write-Output "DEP_VERIFIED name=$Name version=$Version source_kind=$SourceKind url=$UsedUrl effective_url=$EffUrl bytes=$DlBytes algo=$Algo hash=$ActualTarHash cache=$TargetTar"

    $OutDir = Join-Path $SrcBase $SubDir
    $StampFile = Join-Path $OutDir ".arcx_src_hash"
    $CheckFile = Join-Path $OutDir $CheckRel
    $SrcVerified = $false
    $ManInfo = $null

    if (Test-Path $OutDir) {
        $errReason = ""
        $expectedStamp = "$($Algo.ToLowerInvariant()):$ExpectedHash"
        if (-not (Test-Path $StampFile) -or ((Get-Content -Path $StampFile -Raw).Trim() -ne $expectedStamp)) {
            $errReason = "tarball stamp mismatch or missing"
        } elseif (-not (Test-Path $CheckFile)) {
            $errReason = "missing expected source marker '$CheckRel'"
        } else {
            $ManInfo = Invoke-VerifyOrGenerateSrcManifest -Action "verify" -DepName $Name -OutDir $OutDir
            if ($ManInfo.Ok) {
                $SrcVerified = $true
            } else {
                $errReason = $ManInfo.Reason
            }
        }

        if (-not $SrcVerified) {
            if ($FailOnSrcMismatch) {
                throw "[$Name] SOURCE_INTEGRITY_MISMATCH: $errReason"
            }
            Write-Host "SOURCE_INTEGRITY_MISMATCH [$Name]: $errReason -> wiping dirty tree and re-extracting cleanly from verified tarball"
            Remove-Item -Path $OutDir -Recurse -Force
        }
    }

    if (-not $SrcVerified) {
        if (Test-Path $OutDir) {
            Remove-Item -Path $OutDir -Recurse -Force
        }
        if ($FileName.EndsWith(".tar.xz")) {
            & tar -xJf $TargetTar -C $SrcBase
        } else {
            & tar -xzf $TargetTar -C $SrcBase
        }
        if ($LASTEXITCODE -ne 0) {
            throw "[$Name] tar extraction failed with exit code $LASTEXITCODE"
        }
        if (-not (Test-Path $CheckFile)) {
            throw "[$Name] Missing expected source marker '$CheckFile' after extraction."
        }
        Set-Content -Path $StampFile -Value "$($Algo.ToLowerInvariant()):$ExpectedHash" -Encoding ASCII -NoNewline
        $ManInfo = Invoke-VerifyOrGenerateSrcManifest -Action "generate" -DepName $Name -OutDir $OutDir
        Write-Output "SOURCE_EXTRACTED_AND_HASHED name=$Name files=$($ManInfo.Count) manifest_sha256=$($ManInfo.Sha256)"
    }

    Write-Output "SRC_MANIFEST_VERIFIED name=$Name files=$($ManInfo.Count) sha256=$($ManInfo.Sha256)"

    $LicDst = Join-Path $LicenseDir $LicenseDstName
    Copy-Item (Join-Path $OutDir $LicenseSrcRel) $LicDst -Force

    $DepInputRecords[$Name] = [ordered]@{
        name                   = $Name
        version                = $Version
        official_download_url  = $Url
        verified_source_url    = $UsedUrl
        effective_download_url = $EffUrl
        source_kind            = $SourceKind
        tarball_bytes          = [long]$DlBytes
        http_status            = $HttpStatusOut
        filename               = $FileName
        hash_algorithm         = $Algo.ToUpperInvariant()
        expected_hash          = $ExpectedHash
        actual_hash            = $ActualTarHash
        source_dir             = (Get-RelativePosixPath -BaseDir $Root -TargetPath $OutDir)
        source_manifest_hash   = $ManInfo.Sha256
        source_file_count      = [int]$ManInfo.Count
        license_identifier     = $LicenseId
        license_file           = (Get-RelativePosixPath -BaseDir $Root -TargetPath $LicDst)
    }
}

if ($FunctionsOnly) {
    return
}

$Deps = @(
    @{ Name="zlib";       Ver="1.4";    File="zlib-1.4.tar.xz";          Url="https://zlib.net/zlib-1.4.tar.xz";                                                      Fallback=@("https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz"); Algo="SHA256"; Hash="4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"; Env="ARCX_ZLIB_TARBALL";       Sub="zlib-1.4";          Chk="zlib.h";                 LicId="Zlib";         LicSrc="LICENSE";     LicDst="zlib-1.4-LICENSE" },
    @{ Name="zstd";       Ver="1.5.7";  File="zstd-1.5.7.tar.gz";        Url="https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz";            Fallback=@(); Algo="SHA256"; Hash="eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"; Env="ARCX_ZSTD_TARBALL";       Sub="zstd-1.5.7";        Chk="lib\zstd.h";             LicId="BSD-3-Clause"; LicSrc="LICENSE";     LicDst="zstd-1.5.7-LICENSE" },
    @{ Name="xz";         Ver="5.8.5";  File="xz-5.8.5.tar.xz";          Url="https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz";        Fallback=@(); Algo="SHA256"; Hash="753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2"; Env="ARCX_XZ_TARBALL";         Sub="xz-5.8.5";          Chk="src\liblzma\api\lzma.h"; LicId="0BSD";         LicSrc="COPYING";     LicDst="xz-5.8.5-COPYING" },
    @{ Name="lz4";        Ver="1.10.0"; File="lz4-1.10.0.tar.gz";        Url="https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz";               Fallback=@(); Algo="SHA256"; Hash="537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b"; Env="ARCX_LZ4_TARBALL";        Sub="lz4-1.10.0";        Chk="lib\lz4.h";              LicId="BSD-2-Clause"; LicSrc="lib\LICENSE"; LicDst="lz4-1.10.0-LICENSE" },
    @{ Name="bzip2";      Ver="1.0.8";  File="bzip2-1.0.8.tar.gz";       Url="https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz";                                   Fallback=@(); Algo="SHA512"; Hash="083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3"; Env="ARCX_BZIP2_TARBALL";      Sub="bzip2-1.0.8";       Chk="bzlib.h";                LicId="bzip2-1.0.6";  LicSrc="LICENSE";     LicDst="bzip2-1.0.8-LICENSE" },
    @{ Name="libarchive"; Ver="3.8.11"; File="libarchive-3.8.11.tar.xz"; Url="https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz"; Fallback=@(); Algo="SHA256"; Hash="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"; Env="ARCX_LIBARCHIVE_TARBALL"; Sub="libarchive-3.8.11"; Chk="libarchive\archive.h";   LicId="BSD-2-Clause"; LicSrc="COPYING";     LicDst="libarchive-3.8.11-COPYING" }
)

foreach ($d in $Deps) {
    if ($d.Name -eq "bzip2" -and $EnableBZip2 -ne "ON") { continue }
    $custom = [System.Environment]::GetEnvironmentVariable($d.Env)
    Invoke-FetchAndVerify `
        -Name $d.Name -Version $d.Ver -FileName $d.File -Url $d.Url -FallbackUrls $d.Fallback -Algo $d.Algo -ExpectedHash $d.Hash `
        -CustomTarball $custom -SubDir $d.Sub -CheckRel $d.Chk `
        -LicenseId $d.LicId -LicenseSrcRel $d.LicSrc -LicenseDstName $d.LicDst
}

if ((Test-ShouldProcessDep -DepName "xz") -and (Test-Path (Join-Path $SrcBase "xz-5.8.5\COPYING.0BSD"))) {
    Copy-Item (Join-Path $SrcBase "xz-5.8.5\COPYING.0BSD") (Join-Path $LicenseDir "xz-5.8.5-COPYING.0BSD") -Force
}

if ($SkipBuild) {
    Write-Output "SKIP_BUILD=1; full source manifests and licenses verified."
    exit 0
}

if ($Toolchain -eq "win-msvc") {
    $CCPath = (Get-Command cl.exe -ErrorAction Stop).Source
    $CXXPath = $CCPath
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $CcVerStr = ((& cl.exe 2>&1 | Select-Object -First 1) | ForEach-Object { if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.ToString() } else { "$_" } }) -join ""
    $ErrorActionPreference = $prevEap
    $global:LASTEXITCODE = 0
} else {
    $CCPath = (Get-Command clang.exe -ErrorAction Stop).Source
    $CXXPath = (Get-Command clang++.exe -ErrorAction Stop).Source
    $CcVerStr = (& clang.exe --version | Select-Object -First 1) -join ""
}
$NinjaExe = (Get-Command "ninja" -ErrorAction Stop).Source
$CmakeVerStr = ((& cmake --version | Select-Object -First 1) -join "").Trim()
$NinjaVerStr = ((& $NinjaExe --version | Select-Object -First 1) -join "").Trim()
$CCNorm = $CCPath.Replace('\', '/')
$CXXNorm = $CXXPath.Replace('\', '/')
$PrefixNorm = $StagedPrefix.Replace('\', '/')

function Invoke-CMakeStepLogged {
    param([string[]]$StepArgs, [string]$LogPath, [string]$FailMsg)
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $raw = & cmake @StepArgs 2>&1
    $rc = $LASTEXITCODE
    $ErrorActionPreference = $prevEap
    $global:LASTEXITCODE = 0
    if ($raw) {
        $lines = @($raw | ForEach-Object { if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.ToString() } else { "$_" } })
        Add-Content -Path $LogPath -Value ($lines -join "`r`n") -Encoding UTF8
    }
    if ($rc -ne 0) {
        Get-Content $LogPath -Tail 60 | Write-Error
        throw "$FailMsg (exit=$rc)"
    }
}

function Invoke-CMakeDepBuild {
    param([string]$Name, [string]$SrcDir, [string[]]$ExtraArgs)
    $BDir = Join-Path $ToolBuildDir $Name
    $LogPath = Join-Path $LogDir "$Name.log"
    if (Test-Path $BDir) {
        Remove-Item -Path $BDir -Recurse -Force
    }
    Write-Host "=== Building $Name ($Toolchain) -> $StagedPrefix ==="
    $NinjaNorm = $NinjaExe.Replace('\', '/')
    $CfgArgs = @(
        "-S", $SrcDir,
        "-B", $BDir,
        "-G", "Ninja",
        "-DCMAKE_MAKE_PROGRAM=$NinjaNorm",
        "-DCMAKE_BUILD_TYPE=$BuildType",
        "-DCMAKE_C_COMPILER:FILEPATH=$CCNorm",
        "-DCMAKE_CXX_COMPILER:FILEPATH=$CXXNorm",
        "-DCMAKE_INSTALL_PREFIX=$PrefixNorm",
        "-DCMAKE_INSTALL_LIBDIR=lib"
    ) + $ExtraArgs

    @(
        "# TOOLCHAIN=$Toolchain CC=$CCPath ($CcVerStr)",
        "# SRC=$SrcDir",
        "# ARGS=$($CfgArgs -join ' ')"
    ) | Set-Content -Path $LogPath -Encoding UTF8

    Invoke-CMakeStepLogged -StepArgs $CfgArgs -LogPath $LogPath -FailMsg "CMake configure failed for $Name"
    Invoke-CMakeStepLogged -StepArgs @("--build", $BDir) -LogPath $LogPath -FailMsg "CMake build failed for $Name"
    Invoke-CMakeStepLogged -StepArgs @("--install", $BDir) -LogPath $LogPath -FailMsg "CMake install failed for $Name"
}

# 1. zlib 1.4
Invoke-CMakeDepBuild -Name "zlib" -SrcDir (Join-Path $SrcBase "zlib-1.4") -ExtraArgs @(
    "-DZLIB_BUILD_TESTING=OFF",
    "-DZLIB_BUILD_SHARED=OFF",
    "-DZLIB_BUILD_STATIC=ON",
    "-DZLIB_INSTALL=ON"
)

# Capture exact MSVC compiler version from CMake inspection if cl banner was localized usage text
if ($Toolchain -eq "win-msvc") {
    $compInfo = Get-ChildItem -Path (Join-Path $ToolBuildDir "zlib\CMakeFiles") -Recurse -Filter "CMakeCCompiler.cmake" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($compInfo) {
        $verMatch = Select-String -Path $compInfo.FullName -Pattern 'set\(CMAKE_C_COMPILER_VERSION\s+"([^"]+)"\)' | Select-Object -First 1
        if ($verMatch) {
            $CcVerStr = "MSVC $($verMatch.Matches[0].Groups[1].Value)"
        }
    }
}

# 2. zstd 1.5.7
Invoke-CMakeDepBuild -Name "zstd" -SrcDir (Join-Path $SrcBase "zstd-1.5.7\build\cmake") -ExtraArgs @(
    "-DZSTD_BUILD_PROGRAMS=OFF",
    "-DZSTD_BUILD_TESTS=OFF",
    "-DZSTD_BUILD_CONTRIB=OFF",
    "-DZSTD_BUILD_SHARED=OFF",
    "-DZSTD_BUILD_STATIC=ON",
    "-DZSTD_LEGACY_SUPPORT=OFF",
    "-DZSTD_MULTITHREAD_SUPPORT=ON",
    "-DZSTD_USE_STATIC_RUNTIME=OFF"
)

# 3. xz 5.8.5
Invoke-CMakeDepBuild -Name "xz" -SrcDir (Join-Path $SrcBase "xz-5.8.5") -ExtraArgs @(
    "-DBUILD_SHARED_LIBS=OFF",
    "-DBUILD_TESTING=OFF",
    "-DXZ_NLS=OFF",
    "-DXZ_TOOL_XZ=OFF",
    "-DXZ_TOOL_XZDEC=OFF",
    "-DXZ_TOOL_LZMADEC=OFF",
    "-DXZ_TOOL_LZMAINFO=OFF",
    "-DXZ_TOOL_SCRIPTS=OFF",
    "-DXZ_DOC=OFF",
    "-DXZ_TOOL_SYMLINKS=OFF",
    "-DXZ_TOOL_SYMLINKS_LZMA=OFF"
)

# 4. lz4 1.10.0
Invoke-CMakeDepBuild -Name "lz4" -SrcDir (Join-Path $SrcBase "lz4-1.10.0\build\cmake") -ExtraArgs @(
    "-DLZ4_BUILD_CLI=OFF",
    "-DBUILD_SHARED_LIBS=OFF",
    "-DBUILD_STATIC_LIBS=ON",
    "-DLZ4_POSITION_INDEPENDENT_LIB=ON"
)

function Resolve-InstalledLib {
    param([string[]]$Candidates, [string]$Label)
    foreach ($c in $Candidates) {
        $p = Join-Path $StagedPrefix "lib\$c"
        if (Test-Path $p) {
            return "lib/$c"
        }
    }
    $found = Get-ChildItem (Join-Path $StagedPrefix "lib") -Filter "*.lib" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name
    throw "Could not find installed static library for $Label under '$StagedPrefix\lib'. Candidates=($($Candidates -join ', ')), Actual=($($found -join ', '))"
}

$ZlibRel = Resolve-InstalledLib -Candidates @("libzs.lib", "libzsd.lib", "zs.lib", "zsd.lib", "zlibstatic.lib", "zlibstaticd.lib", "z.lib") -Label "zlib"
$ZstdRel = Resolve-InstalledLib -Candidates @("zstd_static.lib", "zstd.lib") -Label "zstd"
$LzmaRel = Resolve-InstalledLib -Candidates @("lzma.lib", "liblzma.lib") -Label "xz/liblzma"
$Lz4Rel  = Resolve-InstalledLib -Candidates @("lz4.lib", "lz4_static.lib") -Label "lz4"

$Bz2Rel = $null
$Bz2Flags = @()
if ($EnableBZip2 -eq "ON") {
    $bz2Man = Join-Path $SrcBase "bzip2-1.0.8\.arcx_src_manifest.sha256"
    if (Select-String -Path $bz2Man -Pattern '  CMakeLists\.txt$' -Quiet) {
        throw "bzip2 upstream manifest unexpectedly contains CMakeLists.txt"
    }
    Copy-Item -Path $BZip2CMake -Destination (Join-Path $SrcBase "bzip2-1.0.8\CMakeLists.txt") -Force
    Invoke-CMakeDepBuild -Name "bzip2" -SrcDir (Join-Path $SrcBase "bzip2-1.0.8") -ExtraArgs @()
    $Bz2Rel = Resolve-InstalledLib -Candidates @("bz2.lib", "libbz2.lib") -Label "bzip2"
    $Bz2Abs = (Join-Path $StagedPrefix $Bz2Rel).Replace('\', '/')
    $Bz2Flags = @(
        "-DENABLE_BZip2=ON",
        "-DBZIP2_INCLUDE_DIR=$PrefixNorm/include",
        "-DBZIP2_LIBRARIES=$Bz2Abs",
        "-DBZIP2_LIBRARY_RELEASE=$Bz2Abs",
        "-DUSE_BZIP2_STATIC=ON"
    )
} else {
    $Bz2Flags = @("-DENABLE_BZip2=OFF")
}

$ZlibAbs = (Join-Path $StagedPrefix $ZlibRel).Replace('\', '/')
$ZstdAbs = (Join-Path $StagedPrefix $ZstdRel).Replace('\', '/')
$LzmaAbs = (Join-Path $StagedPrefix $LzmaRel).Replace('\', '/')
$Lz4Abs  = (Join-Path $StagedPrefix $Lz4Rel).Replace('\', '/')

$RcFlags = @()
$RcCmd = Get-Command "rc" -ErrorAction SilentlyContinue
if (-not $RcCmd) { $RcCmd = Get-Command "llvm-rc" -ErrorAction SilentlyContinue }
if ($RcCmd) {
    $RcNorm = $RcCmd.Source.Replace('\', '/')
    $RcFlags += "-DCMAKE_RC_COMPILER:FILEPATH=$RcNorm"
}
$MtCmd = Get-Command "mt" -ErrorAction SilentlyContinue
if (-not $MtCmd) { $MtCmd = Get-Command "llvm-mt" -ErrorAction SilentlyContinue }
if ($MtCmd) {
    $MtNorm = $MtCmd.Source.Replace('\', '/')
    $RcFlags += "-DCMAKE_MT:FILEPATH=$MtNorm"
}

# 6. libarchive 3.8.11
Invoke-CMakeDepBuild -Name "libarchive" -SrcDir (Join-Path $SrcBase "libarchive-3.8.11") -ExtraArgs (@(
    "-DBUILD_SHARED_LIBS=OFF",
    "-DCMAKE_PREFIX_PATH=$PrefixNorm",
    "-DCMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH=OFF",
    "-DPOSIX_REGEX_LIB=NONE",
    "-DENABLE_WERROR=OFF"
) + $RcFlags + @(
    "-DENABLE_ZLIB=ON", "-DZLIB_INCLUDE_DIR=$PrefixNorm/include", "-DZLIB_LIBRARY=$ZlibAbs",
    "-DENABLE_ZSTD=ON", "-DZSTD_INCLUDE_DIR=$PrefixNorm/include", "-DZSTD_LIBRARY=$ZstdAbs",
    "-DENABLE_LZMA=ON", "-DLIBLZMA_INCLUDE_DIR=$PrefixNorm/include", "-DLIBLZMA_LIBRARY=$LzmaAbs",
    "-DENABLE_LZ4=ON",  "-DLZ4_INCLUDE_DIR=$PrefixNorm/include", "-DLZ4_LIBRARY=$Lz4Abs"
) + $Bz2Flags + @(
    "-DENABLE_LZO=OFF",
    "-DENABLE_OPENSSL=OFF",
    "-DENABLE_CNG=ON",
    "-DENABLE_MBEDTLS=OFF",
    "-DENABLE_NETTLE=OFF",
    "-DENABLE_MD=OFF",
    "-DENABLE_LIBB2=OFF",
    "-DENABLE_LIBXML2=OFF",
    "-DENABLE_BSDXML=OFF",
    "-DENABLE_EXPAT=OFF",
    "-DENABLE_WIN32_XMLLITE=OFF",
    "-DENABLE_PCREPOSIX=OFF",
    "-DENABLE_PCRE2POSIX=OFF",
    "-DENABLE_LIBGCC=OFF",
    "-DENABLE_ACL=OFF",
    "-DENABLE_XATTR=OFF",
    "-DENABLE_ICONV=OFF",
    "-DENABLE_TAR=OFF", "-DENABLE_TAR_SHARED=OFF",
    "-DENABLE_CPIO=OFF", "-DENABLE_CPIO_SHARED=OFF",
    "-DENABLE_CAT=OFF", "-DENABLE_CAT_SHARED=OFF",
    "-DENABLE_UNZIP=OFF", "-DENABLE_UNZIP_SHARED=OFF",
    "-DENABLE_TEST=OFF",
    "-DENABLE_COVERAGE=OFF",
    "-DENABLE_CLANG_TIDY=OFF",
    "-DENABLE_INSTALL=ON",
    "-DMSVC_USE_STATIC_CRT=OFF"
))

$LaRel = Resolve-InstalledLib -Candidates @("archive.lib") -Label "libarchive"

# Verify libarchive CMakeCache resolved enabled codecs strictly inside StagedPrefix
$LaCachePath = Join-Path $ToolBuildDir "libarchive\CMakeCache.txt"
$LaCacheLines = Get-Content -Path $LaCachePath -ErrorAction Stop
$CacheMap = @{}
foreach ($line in $LaCacheLines) {
    if ($line -match '^([^#/:=]+)(?::[^=]+)?=(.*)$') {
        $CacheMap[$Matches[1]] = $Matches[2]
    }
}
$ReqCacheKeys = @(
    "ZLIB_INCLUDE_DIR", "ZLIB_LIBRARY",
    "ZSTD_INCLUDE_DIR", "ZSTD_LIBRARY",
    "LIBLZMA_INCLUDE_DIR", "LIBLZMA_LIBRARY",
    "LZ4_INCLUDE_DIR", "LZ4_LIBRARY"
)
if ($EnableBZip2 -eq "ON") {
    $ReqCacheKeys += @("BZIP2_INCLUDE_DIR", "BZIP2_LIBRARY_RELEASE")
}
foreach ($ck in $ReqCacheKeys) {
    $cv = $CacheMap[$ck]
    if (-not $cv) {
        throw "libarchive CMakeCache missing $ck"
    }
    $cvNorm = $cv.Replace('\', '/').ToLowerInvariant()
    $prefLow = ($PrefixNorm.TrimEnd('/')).ToLowerInvariant()
    if (-not $cvNorm.StartsWith($prefLow + "/")) {
        throw "libarchive CMakeCache $ck='$cv' did not resolve inside staged prefix '$PrefixNorm'"
    }
}
Write-Host "LIBARCHIVE_CMAKECACHE_AUDIT=PASS (all enabled codecs strictly resolved in staged prefix)"

$ManifestFiles = @(
    "include/archive.h",
    "include/archive_entry.h",
    "include/zlib.h",
    "include/zconf.h",
    "include/zstd.h",
    "include/lzma.h",
    "include/lz4.h",
    $LaRel,
    $ZlibRel,
    $ZstdRel,
    $LzmaRel,
    $Lz4Rel
)
if ($EnableBZip2 -eq "ON") {
    $ManifestFiles += "include/bzlib.h"
    $ManifestFiles += $Bz2Rel
}

$ManifestLines = New-Object System.Collections.Generic.List[string]
$ArtifactHashes = [ordered]@{}
foreach ($Rel in ($ManifestFiles | Sort-Object)) {
    $Full = Join-Path $StagedPrefix ($Rel.Replace('/', '\'))
    if (-not (Test-Path $Full)) {
        throw "Missing expected staged artifact: $Full"
    }
    $Hash = Get-FileHashLower -Path $Full -Algorithm "SHA256"
    $ManifestLines.Add("$Hash  $Rel")
    $ArtifactHashes[$Rel] = $Hash
}

Set-Content -Path (Join-Path $StagedPrefix ".arcx_deps_manifest.sha256") -Value ($ManifestLines -join "`n") -Encoding ASCII

$LibsMap = [ordered]@{
    libarchive = $LaRel
    zlib       = $ZlibRel
    zstd       = $ZstdRel
    lzma       = $LzmaRel
    lz4        = $Lz4Rel
    bzip2      = $Bz2Rel
}
$DepLibKeyMap = @{
    zlib       = "zlib"
    zstd       = "zstd"
    xz         = "lzma"
    lz4        = "lz4"
    bzip2      = "bzip2"
    libarchive = "libarchive"
}
$DependenciesOut = [ordered]@{}
foreach ($dName in $DepInputRecords.Keys) {
    $entry = $DepInputRecords[$dName]
    $libRel = $LibsMap[$DepLibKeyMap[$dName]]
    $merged = [ordered]@{}
    foreach ($ek in $entry.Keys) { $merged[$ek] = $entry[$ek] }
    $merged["static_lib_relpath"] = $libRel
    $merged["static_lib_sha256"] = if ($libRel) { $ArtifactHashes[$libRel] } else { $null }
    $DependenciesOut[$dName] = $merged
}

$ProvObj = [ordered]@{
    schema_version           = "p1-03-01-v2"
    toolchain                = $Toolchain
    compiler                 = $CCNorm
    compiler_version         = $CcVerStr
    cmake_version            = $CmakeVerStr
    ninja_version            = $NinjaVerStr
    build_type               = $BuildType
    dependency_build_config  = [ordered]@{
        build_shared_libs        = $false
        position_independent_code = $true
        enable_bzip2             = ($EnableBZip2 -eq "ON")
        msvc_use_static_crt      = $false
        posix_regex_lib          = "NONE"
    }
    enable_bzip2             = ($EnableBZip2 -eq "ON")
    libarchive_version       = "3.8.11"
    archive_version_number   = 3008011
    libarchive_version_number = 3008011
    libarchive_cmake_options = [ordered]@{
        BUILD_SHARED_LIBS                  = "OFF"
        CMAKE_FIND_USE_SYSTEM_ENVIRONMENT_PATH = "OFF"
        POSIX_REGEX_LIB                    = "NONE"
        ENABLE_WERROR                      = "OFF"
        ENABLE_ZLIB                        = "ON"
        ENABLE_ZSTD                        = "ON"
        ENABLE_LZMA                        = "ON"
        ENABLE_LZ4                         = "ON"
        ENABLE_BZip2                       = $EnableBZip2
        USE_BZIP2_STATIC                   = if ($EnableBZip2 -eq "ON") { "ON" } else { "OFF" }
        ENABLE_LZO                         = "OFF"
        ENABLE_OPENSSL                     = "OFF"
        ENABLE_CNG                         = "ON"
        ENABLE_MBEDTLS                     = "OFF"
        ENABLE_NETTLE                      = "OFF"
        ENABLE_MD                          = "OFF"
        ENABLE_LIBB2                       = "OFF"
        ENABLE_LIBXML2                     = "OFF"
        ENABLE_BSDXML                      = "OFF"
        ENABLE_EXPAT                       = "OFF"
        ENABLE_WIN32_XMLLITE               = "OFF"
        ENABLE_PCREPOSIX                   = "OFF"
        ENABLE_PCRE2POSIX                  = "OFF"
        ENABLE_LIBGCC                      = "OFF"
        ENABLE_ACL                         = "OFF"
        ENABLE_XATTR                       = "OFF"
        ENABLE_ICONV                       = "OFF"
        ENABLE_TAR                         = "OFF"
        ENABLE_CPIO                        = "OFF"
        ENABLE_CAT                         = "OFF"
        ENABLE_UNZIP                       = "OFF"
        ENABLE_TEST                        = "OFF"
        ENABLE_COVERAGE                    = "OFF"
        ENABLE_CLANG_TIDY                  = "OFF"
        ENABLE_INSTALL                     = "ON"
    }
    dependencies             = $DependenciesOut
    libs                     = $LibsMap
    artifact_sha256          = $ArtifactHashes
}
($ProvObj | ConvertTo-Json -Depth 6) | Set-Content -Path (Join-Path $StagedPrefix ".arcx_deps_provenance.json") -Encoding UTF8

Write-Output "STAGED_MANIFEST_OK prefix=$StagedPrefix libarchive=$LaRel zlib=$ZlibRel zstd=$ZstdRel lzma=$LzmaRel lz4=$Lz4Rel bzip2=$Bz2Rel"
