param(
    [string]$GoodZlibPath = "",
    [string]$PythonExe = "",
    [switch]$RunLiveFallbackCheck
)

$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$PrepScript = Join-Path $Root "scripts\prepare_archive_deps.ps1"
$MockServer = Join-Path $Root "scripts\mock_dep_http_server.py"
if ([string]::IsNullOrWhiteSpace($GoodZlibPath)) {
    if (-not [string]::IsNullOrWhiteSpace($env:ARCX_TEST_ZLIB_TARBALL)) {
        $GoodZlibPath = $env:ARCX_TEST_ZLIB_TARBALL
    } else {
        $GoodZlibPath = Join-Path $Root "third_party\cache\zlib-1.4.tar.xz"
    }
}
$ZlibExpSha = "4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"

if (-not (Test-Path $GoodZlibPath)) {
    throw "Verified zlib-1.4.tar.xz required for regression fixture at '$GoodZlibPath'"
}

function Get-Sha256Lower {
    param([string]$Path)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $bytes = $sha.ComputeHash($fs)
        return ([System.BitConverter]::ToString($bytes) -replace '-', '').ToLowerInvariant()
    } finally {
        $fs.Dispose()
        $sha.Dispose()
    }
}

$gotGoodSha = Get-Sha256Lower -Path $GoodZlibPath
if ($gotGoodSha -ne $ZlibExpSha) {
    throw "Fixture '$GoodZlibPath' does not match expected zlib 1.4 SHA-256 ($gotGoodSha)"
}

function Resolve-Python3Exe {
    param([string]$PreferredPath)

    $candidates = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($PreferredPath)) { $candidates.Add($PreferredPath) }
    if (-not [string]::IsNullOrWhiteSpace($env:ARCX_PYTHON_EXE)) { $candidates.Add($env:ARCX_PYTHON_EXE) }

    foreach ($cmdName in @("python", "python3")) {
        $found = @(Get-Command -All $cmdName -ErrorAction SilentlyContinue)
        foreach ($c in $found) {
            if ($c.Source -and ($c.Source -notlike '*\WindowsApps\*')) {
                $candidates.Add($c.Source)
            }
        }
    }

    $pyLauncher = Get-Command py -ErrorAction SilentlyContinue
    if ($pyLauncher -and ($pyLauncher.Source -notlike '*\WindowsApps\*')) {
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        try {
            $resolvedFromPy = & $pyLauncher.Source -3 -c "import sys; print(sys.executable)" 2>$null
            if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($resolvedFromPy)) {
                $candidates.Add(($resolvedFromPy | Select-Object -First 1).Trim())
            }
        } finally {
            $ErrorActionPreference = $prevEap
            $global:LASTEXITCODE = 0
        }
    }

    foreach ($glob in @(
        "$env:LOCALAPPDATA\Programs\Python\Python*\python.exe",
        "C:\Python3*\python.exe",
        "C:\Program Files\Python3*\python.exe"
    )) {
        if (-not [string]::IsNullOrWhiteSpace($glob)) {
            foreach ($hit in (Get-Item -Path $glob -ErrorAction SilentlyContinue)) {
                $candidates.Add($hit.FullName)
            }
        }
    }

    $seen = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::OrdinalIgnoreCase)
    foreach ($cand in $candidates) {
        if ([string]::IsNullOrWhiteSpace($cand) -or -not (Test-Path $cand)) { continue }
        if ($cand -like '*\WindowsApps\*') { continue }
        if (-not $seen.Add($cand)) { continue }
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        try {
            & $cand -c "import sys, http.server; sys.exit(0 if sys.version_info[0] >= 3 else 1)" 2>$null
            $rc = $LASTEXITCODE
        } finally {
            $ErrorActionPreference = $prevEap
            $global:LASTEXITCODE = 0
        }
        if ($rc -eq 0) { return $cand }
    }

    throw "Working Python 3 interpreter (with http.server) not found (ignored Microsoft Store WindowsApps stub). Install Python 3 or set `$env:ARCX_PYTHON_EXE."
}

$PyExe = Resolve-Python3Exe -PreferredPath $PythonExe
$pyVerOut = (& $PyExe --version 2>&1 | Select-Object -First 1)
Write-Output "MOCK_SERVER_PYTHON=$PyExe ($pyVerOut)"

$psHost = (Get-Command pwsh -ErrorAction SilentlyContinue)
if (-not $psHost) { $psHost = Get-Command powershell -ErrorAction Stop }
$PsExe = $psHost.Source

$Tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("arcx_dep_reg_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $Tmp | Out-Null
$ServerProc = $null

try {
    # Build valid .tar.xz with wrong SHA-256
    $dummyRoot = Join-Path $Tmp "dummy_src\zlib-1.4"
    New-Item -ItemType Directory -Force -Path $dummyRoot | Out-Null
    Set-Content -Path (Join-Path $dummyRoot "zlib.h") -Value "/* dummy */" -Encoding ASCII
    Set-Content -Path (Join-Path $dummyRoot "LICENSE") -Value "dummy" -Encoding ASCII
    $WrongHashXz = Join-Path $Tmp "wrong_hash.tar.xz"
    & tar -cJf $WrongHashXz -C (Join-Path $Tmp "dummy_src") "zlib-1.4"
    if ($LASTEXITCODE -ne 0) { throw "Failed to build wrong_hash.tar.xz fixture via tar" }

    # Spy tar wrapper
    $SpyDir = Join-Path $Tmp "spy_bin"
    $SpyLog = Join-Path $Tmp "tar_invocations.log"
    New-Item -ItemType Directory -Force -Path $SpyDir | Out-Null
    $RealTar = (Get-Command tar.exe -ErrorAction SilentlyContinue)
    if (-not $RealTar) { $RealTar = (Get-Command tar -ErrorAction Stop) }
    @"
@echo off
echo %*>>"$SpyLog"
"$($RealTar.Source)" %*
"@ | Set-Content -Path (Join-Path $SpyDir "tar.cmd") -Encoding ASCII

    $PortFile = Join-Path $Tmp "server.port"
    $ReqLog = Join-Path $Tmp "http_requests.log"
    $ServerOutLog = Join-Path $Tmp "mock_server.stdout.log"
    $ServerErrLog = Join-Path $Tmp "mock_server.stderr.log"
    New-Item -ItemType File -Force -Path $ReqLog | Out-Null

    $ServerProc = Start-Process -FilePath $PyExe -ArgumentList @(
        $MockServer,
        "--port-file", $PortFile,
        "--req-log", $ReqLog,
        "--good-zlib", $GoodZlibPath,
        "--wrong-hash-xz", $WrongHashXz
    ) -RedirectStandardOutput $ServerOutLog -RedirectStandardError $ServerErrLog -PassThru -NoNewWindow

    for ($i = 0; $i -lt 50; $i++) {
        if ($ServerProc.HasExited) {
            $sOut = if (Test-Path $ServerOutLog) { Get-Content -Path $ServerOutLog -Raw } else { "" }
            $sErr = if (Test-Path $ServerErrLog) { Get-Content -Path $ServerErrLog -Raw } else { "" }
            throw "Mock HTTP server exited prematurely (exit=$($ServerProc.ExitCode)). stdout=[$sOut] stderr=[$sErr]"
        }
        if ((Test-Path $PortFile) -and ((Get-Item $PortFile).Length -gt 0)) { break }
        Start-Sleep -Milliseconds 100
    }
    if (-not (Test-Path $PortFile)) {
        $sOut = if (Test-Path $ServerOutLog) { Get-Content -Path $ServerOutLog -Raw } else { "" }
        $sErr = if (Test-Path $ServerErrLog) { Get-Content -Path $ServerErrLog -Raw } else { "" }
        throw "Mock HTTP server did not create port file '$PortFile'. stdout=[$sOut] stderr=[$sErr]"
    }
    $PortText = (Get-Content -Path $PortFile -Raw).Trim()
    [int]$PortNum = 0
    if ($PortText -notmatch '^\d+$' -or -not [int]::TryParse($PortText, [ref]$PortNum) -or $PortNum -lt 1 -or $PortNum -gt 65535) {
        throw "Invalid mock HTTP server port in '$PortFile': '$PortText'"
    }
    $BaseUrl = "http://127.0.0.1:$PortNum"

    # Active readiness check on /__healthz before starting tests
    try { Add-Type -AssemblyName System.Net.Http -ErrorAction Stop } catch {}
    $hcHandler = New-Object System.Net.Http.HttpClientHandler
    $hcHandler.UseProxy = $false
    $hcClient = New-Object System.Net.Http.HttpClient($hcHandler)
    $hcClient.Timeout = [TimeSpan]::FromSeconds(5)
    try {
        $healthResp = $hcClient.GetAsync("$BaseUrl/__healthz").GetAwaiter().GetResult()
        $healthCode = [int]$healthResp.StatusCode
        $healthBody = $healthResp.Content.ReadAsStringAsync().GetAwaiter().GetResult().Trim()
        $healthResp.Dispose()
        if ($healthCode -ne 200 -or $healthBody -ne "OK") {
            throw "Unexpected healthz response: code=$healthCode body='$healthBody'"
        }
    } catch {
        $sOut = if (Test-Path $ServerOutLog) { Get-Content -Path $ServerOutLog -Raw } else { "" }
        $sErr = if (Test-Path $ServerErrLog) { Get-Content -Path $ServerErrLog -Raw } else { "" }
        throw "Mock HTTP server health check failed at $BaseUrl/__healthz ($($_.Exception.Message)). stdout=[$sOut] stderr=[$sErr]"
    } finally {
        $hcClient.Dispose()
        $hcHandler.Dispose()
    }
    Write-Output "MOCK_SERVER_READY=$BaseUrl"

    function Get-ReqCount {
        if (-not (Test-Path $ReqLog)) { return 0 }
        return @(Get-Content -Path $ReqLog).Count
    }

    function Assert-NoTmpFiles {
        param([string]$CacheDir)
        $leftovers = @(Get-ChildItem -Path $CacheDir -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -like '*.tmp.*' -or $_.Name -like '*.hdr.*' })
        if ($leftovers.Count -gt 0) {
            throw "Leftover temp download files in ${CacheDir}: $($leftovers.Name -join ', ')"
        }
    }

    # --- TASK-02: Function Output Contract Tests for Invoke-DownloadSingleAttempt ---
    $contractTmpDir = Join-Path $Tmp "contract"
    New-Item -ItemType Directory -Force -Path $contractTmpDir | Out-Null

    . $PrepScript -FunctionsOnly

    function Assert-AttemptResultContract {
        param(
            [object[]]$StreamItems,
            [bool]$ExpectedOk,
            [string]$ExpectedCategory,
            [string]$CaseLabel
        )
        if ($null -eq $StreamItems -or $StreamItems.Count -ne 1) {
            $cnt = if ($null -eq $StreamItems) { 0 } else { $StreamItems.Count }
            throw "Contract [$CaseLabel]: expected exactly 1 object on Success stream, got $cnt (items=$($StreamItems | Out-String))"
        }
        $obj = $StreamItems[0]
        if ($obj -isnot [pscustomobject]) {
            throw "Contract [$CaseLabel]: expected PSCustomObject, got $($obj.GetType().FullName)"
        }
        $reqFields = @("Ok", "Category", "Reason", "HttpStatus", "ContentType", "ActualBytes", "EffectiveUrl", "UsedUrl", "Hash")
        $propNames = @($obj.PSObject.Properties | ForEach-Object { $_.Name })
        foreach ($rf in $reqFields) {
            if ($propNames -notcontains $rf) {
                throw "Contract [$CaseLabel]: missing property '$rf' on result object"
            }
        }
        if ($obj.Ok -isnot [bool] -or $obj.Ok -ne $ExpectedOk) {
            throw "Contract [$CaseLabel]: Ok mismatch (got=$($obj.Ok), expected=$ExpectedOk)"
        }
        foreach ($strField in @("Category", "Reason", "HttpStatus", "ContentType", "EffectiveUrl", "UsedUrl", "Hash")) {
            if ($obj.$strField -isnot [string]) {
                throw "Contract [$CaseLabel]: property '$strField' is not [string]"
            }
        }
        if ($obj.ActualBytes -isnot [long]) {
            throw "Contract [$CaseLabel]: property 'ActualBytes' is not [long]"
        }
        if ($obj.Category -ne $ExpectedCategory) {
            throw "Contract [$CaseLabel]: Category mismatch (got='$($obj.Category)', expected='$ExpectedCategory', reason='$($obj.Reason)')"
        }
        if (-not $ExpectedOk -and [string]::IsNullOrWhiteSpace($obj.Reason)) {
            throw "Contract [$CaseLabel]: failure path must provide non-empty Reason"
        }
        return $obj
    }

    $savedContractEnv = New-Object 'System.Collections.Generic.Dictionary[string, object]' ([System.StringComparer]::Ordinal)
    $contractEnvKeys = @("PATH", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "http_proxy", "https_proxy", "all_proxy", "NO_PROXY", "no_proxy")
    foreach ($ek in $contractEnvKeys) {
        $savedContractEnv[$ek] = [System.Environment]::GetEnvironmentVariable($ek)
    }
    try {
        foreach ($pk in @("HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "http_proxy", "https_proxy", "all_proxy")) {
            [System.Environment]::SetEnvironmentVariable($pk, $null)
        }
        [System.Environment]::SetEnvironmentVariable("NO_PROXY", "127.0.0.1,localhost")
        [System.Environment]::SetEnvironmentVariable("no_proxy", "127.0.0.1,localhost")

        # C1: HTTP 200 HTML page
        $ct1 = Join-Path $contractTmpDir "c1.tmp"
        $s1 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/html200/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct1)
        $rC1 = Assert-AttemptResultContract -StreamItems $s1 -ExpectedOk $false -ExpectedCategory "DOWNLOAD_CONTENT_INVALID" -CaseLabel "http200_html"
        if ($rC1.HttpStatus -ne "200" -or $rC1.ActualBytes -ne 12189) { throw "Contract [http200_html]: unexpected status/bytes ($($rC1.HttpStatus)/$($rC1.ActualBytes))" }

        # C2: HTTP 500
        $ct2 = Join-Path $contractTmpDir "c2.tmp"
        $s2 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/http500/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct2)
        $rC2 = Assert-AttemptResultContract -StreamItems $s2 -ExpectedOk $false -ExpectedCategory "HTTP_REQUEST_ERROR" -CaseLabel "http500"
        if ($rC2.HttpStatus -ne "500") { throw "Contract [http500]: expected HttpStatus=500, got $($rC2.HttpStatus)" }

        # C3: Incomplete 12 KB XZ
        $ct3 = Join-Path $contractTmpDir "c3.tmp"
        $s3 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/partial12k/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct3)
        $rC3 = Assert-AttemptResultContract -StreamItems $s3 -ExpectedOk $false -ExpectedCategory "ARCHIVE_INTEGRITY_ERROR" -CaseLabel "incomplete_xz"
        if ($rC3.ActualBytes -ne 12189) { throw "Contract [incomplete_xz]: expected 12189 bytes, got $($rC3.ActualBytes)" }

        # C4: Valid XZ with wrong SHA
        $ct4 = Join-Path $contractTmpDir "c4.tmp"
        $s4 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/wronghash/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct4)
        $rC4 = Assert-AttemptResultContract -StreamItems $s4 -ExpectedOk $false -ExpectedCategory "HASH_MISMATCH" -CaseLabel "wrong_sha"
        if ([string]::IsNullOrWhiteSpace($rC4.Hash) -or $rC4.Hash -eq $ZlibExpSha) { throw "Contract [wrong_sha]: invalid Hash field '$($rC4.Hash)'" }

        # C5: Valid archive + right SHA
        $ct5 = Join-Path $contractTmpDir "c5.tmp"
        $s5 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/good/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct5)
        $rC5 = Assert-AttemptResultContract -StreamItems $s5 -ExpectedOk $true -ExpectedCategory "" -CaseLabel "valid_archive"
        if ($rC5.HttpStatus -ne "200" -or $rC5.ActualBytes -ne 1320316 -or $rC5.Hash -ne $ZlibExpSha) {
            throw "Contract [valid_archive]: unexpected metadata status=$($rC5.HttpStatus) bytes=$($rC5.ActualBytes) hash=$($rC5.Hash)"
        }

        # C6: xz -t integrity tool failure (deterministic via temporary xz.cmd shim on PATH)
        $xzShimDir = Join-Path $Tmp "xz_shim"
        New-Item -ItemType Directory -Force -Path $xzShimDir | Out-Null
        "@echo off`r`nexit /b 1`r`n" | Set-Content -Path (Join-Path $xzShimDir "xz.cmd") -Encoding ASCII
        $env:PATH = "$xzShimDir;$($savedContractEnv['PATH'])"
        try {
            $ct6 = Join-Path $contractTmpDir "c6.tmp"
            $s6 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/corrupt_xz_body/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct6)
            $rC6 = Assert-AttemptResultContract -StreamItems $s6 -ExpectedOk $false -ExpectedCategory "ARCHIVE_INTEGRITY_ERROR" -CaseLabel "xz_tool_failure"
            if ($rC6.Reason -notmatch 'xz -t') { throw "Contract [xz_tool_failure]: expected 'xz -t' reason, got '$($rC6.Reason)'" }
        } finally {
            [System.Environment]::SetEnvironmentVariable("PATH", $savedContractEnv["PATH"])
        }

        # C7: Temp file unwritable + Test-DownloadedArchivePayload missing file check
        $ct7Unwritable = Join-Path $contractTmpDir "missing_parent_dir\sub\c7.tmp"
        $s7 = @(Invoke-DownloadSingleAttempt -Name "zlib" -FileName "zlib-1.4.tar.xz" -CandidateUrl "$BaseUrl/good/zlib-1.4.tar.xz" -Algo "SHA256" -ExpectedHash $ZlibExpSha -TmpPath $ct7Unwritable)
        [void](Assert-AttemptResultContract -StreamItems $s7 -ExpectedOk $false -ExpectedCategory "DOWNLOAD_CONTENT_INVALID" -CaseLabel "unwritable_tmp_file")
        $missingChk = Test-DownloadedArchivePayload -FileName "zlib-1.4.tar.xz" -TmpPath (Join-Path $contractTmpDir "never_created.tmp") -HttpStatus 200 -ContentType "application/x-xz" -ContentLength $null
        if ($missingChk.Ok -or $missingChk.Category -ne "DOWNLOAD_CONTENT_INVALID") {
            throw "Contract [missing_tmp_file]: expected DOWNLOAD_CONTENT_INVALID for missing file"
        }

        Write-Output "PS_CONTRACT_TESTS=PASS (7/7 cases)"
    } finally {
        foreach ($ek in $contractEnvKeys) {
            [System.Environment]::SetEnvironmentVariable($ek, $savedContractEnv[$ek])
        }
    }

    function Invoke-PrepIsolated {
        param(
            [string]$CaseDir,
            [string]$Urls,
            [string]$Mode,
            [bool]$UseSpy = $false,
            [string]$CustomTar = "",
            [bool]$PreserveProxies = $false
        )
        $cDir = Join-Path $CaseDir "cache"
        $sDir = Join-Path $CaseDir "src"
        $bDir = Join-Path $CaseDir "build"
        New-Item -ItemType Directory -Force -Path $cDir, $sDir, $bDir | Out-Null

        $envKeys = @(
            "PATH",
            "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY",
            "http_proxy", "https_proxy", "all_proxy", "no_proxy",
            "ARCX_DEPS_CACHE_DIR", "ARCX_DEPS_SRC_DIR", "ARCX_DEPS_BUILD_DIR",
            "ARCX_DOWNLOAD_RETRIES", "ARCX_DOWNLOAD_RETRY_DELAY_SEC",
            "ARCX_ZLIB_URLS", "ARCX_ZLIB_TARBALL"
        )
        $savedEnv = New-Object 'System.Collections.Generic.Dictionary[string, object]' ([System.StringComparer]::Ordinal)
        foreach ($ek in $envKeys) {
            $savedEnv[$ek] = [System.Environment]::GetEnvironmentVariable($ek)
        }
        $prevEap = $ErrorActionPreference
        $ErrorActionPreference = "Continue"
        try {
            if ($UseSpy) { $env:PATH = "$SpyDir;$($savedEnv['PATH'])" }
            if (-not $PreserveProxies) {
                foreach ($pk in @("HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "http_proxy", "https_proxy", "all_proxy")) {
                    [System.Environment]::SetEnvironmentVariable($pk, $null)
                }
                [System.Environment]::SetEnvironmentVariable("NO_PROXY", "127.0.0.1,localhost")
                [System.Environment]::SetEnvironmentVariable("no_proxy", "127.0.0.1,localhost")
            } else {
                $curNp = [System.Environment]::GetEnvironmentVariable("NO_PROXY")
                $npVal = if ([string]::IsNullOrWhiteSpace($curNp)) { "127.0.0.1,localhost" } else { "127.0.0.1,localhost,$curNp" }
                [System.Environment]::SetEnvironmentVariable("NO_PROXY", $npVal)
                [System.Environment]::SetEnvironmentVariable("no_proxy", $npVal)
            }
            $env:ARCX_DEPS_CACHE_DIR = $cDir
            $env:ARCX_DEPS_SRC_DIR = $sDir
            $env:ARCX_DEPS_BUILD_DIR = $bDir
            $env:ARCX_DOWNLOAD_RETRIES = "2"
            $env:ARCX_DOWNLOAD_RETRY_DELAY_SEC = "0"
            $env:ARCX_ZLIB_URLS = $Urls
            if ([string]::IsNullOrWhiteSpace($CustomTar)) {
                Remove-Item Env:ARCX_ZLIB_TARBALL -ErrorAction SilentlyContinue
            } else {
                $env:ARCX_ZLIB_TARBALL = $CustomTar
            }

            $raw = & $PsExe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $PrepScript -Mode $Mode -OnlyDeps "zlib" -SkipBuild 2>&1
            $rc = $LASTEXITCODE
            $global:LASTEXITCODE = 0
            $txt = (($raw | ForEach-Object { if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.ToString() } else { "$_" } }) -join "`n")
            return [pscustomobject]@{ ExitCode = $rc; Text = $txt; CacheDir = $cDir; SrcDir = $sDir }
        } finally {
            $ErrorActionPreference = $prevEap
            foreach ($ek in $envKeys) {
                [System.Environment]::SetEnvironmentVariable($ek, $savedEnv[$ek])
            }
        }
    }

    # --- TASK-03: 9 Regression Scenarios ---
    # 1. Good download + SHA
    $before1 = Get-ReqCount
    $r1 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c1") -Urls "$BaseUrl/good/zlib-1.4.tar.xz" -Mode "download"
    $after1 = Get-ReqCount
    $c1Tar = Join-Path $r1.CacheDir "zlib-1.4.tar.xz"
    if ($r1.ExitCode -ne 0 -or ($after1 - $before1) -ne 1 -or $r1.Text -notmatch "DEP_VERIFIED name=zlib .*source_kind=primary .*hash=$ZlibExpSha") { throw "Case 1 failed: $($r1.Text)" }
    if (-not (Test-Path (Join-Path $r1.SrcDir "zlib-1.4\zlib.h"))) { throw "Case 1 missing extracted zlib.h" }
    if ((Get-Item -Path $c1Tar).Length -ne 1320316 -or (Get-Sha256Lower $c1Tar) -ne $ZlibExpSha) { throw "Case 1 cached size/SHA mismatch" }
    Assert-NoTmpFiles $r1.CacheDir
    Write-Output "DEP_REGRESSION_PASS [good_download_and_sha]"

    # 2. HTTP 200 HTML page rejected
    if (Test-Path $SpyLog) { Remove-Item $SpyLog -Force }
    $before2 = Get-ReqCount
    $r2 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c2") -Urls "$BaseUrl/html200/zlib-1.4.tar.xz" -Mode "download" -UseSpy $true
    $after2 = Get-ReqCount
    if ($r2.ExitCode -eq 0 -or ($after2 - $before2) -ne 2 -or $r2.Text -notmatch "category=DOWNLOAD_CONTENT_INVALID" -or (Test-Path (Join-Path $r2.CacheDir "zlib-1.4.tar.xz")) -or (Test-Path (Join-Path $r2.SrcDir "zlib-1.4")) -or (Test-Path $SpyLog)) {
        throw "Case 2 failed (rc=$($r2.ExitCode), req=$($after2 - $before2)): $($r2.Text)"
    }
    Assert-NoTmpFiles $r2.CacheDir
    Write-Output "DEP_REGRESSION_PASS [http200_html_error_page_rejected]"

    # 3. 12 KB incomplete file rejected
    if (Test-Path $SpyLog) { Remove-Item $SpyLog -Force }
    $before3 = Get-ReqCount
    $r3 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c3") -Urls "$BaseUrl/partial12k/zlib-1.4.tar.xz" -Mode "download" -UseSpy $true
    $after3 = Get-ReqCount
    if ($r3.ExitCode -eq 0 -or ($after3 - $before3) -ne 2 -or $r3.Text -notmatch "category=ARCHIVE_INTEGRITY_ERROR" -or (Test-Path (Join-Path $r3.CacheDir "zlib-1.4.tar.xz")) -or (Test-Path (Join-Path $r3.SrcDir "zlib-1.4")) -or (Test-Path $SpyLog)) {
        throw "Case 3 failed (rc=$($r3.ExitCode), req=$($after3 - $before3)): $($r3.Text)"
    }
    Assert-NoTmpFiles $r3.CacheDir
    Write-Output "DEP_REGRESSION_PASS [incomplete_12kb_file_rejected]"

    # 4. Valid xz wrong hash rejected
    if (Test-Path $SpyLog) { Remove-Item $SpyLog -Force }
    $before4 = Get-ReqCount
    $r4 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c4") -Urls "$BaseUrl/wronghash/zlib-1.4.tar.xz" -Mode "download" -UseSpy $true
    $after4 = Get-ReqCount
    if ($r4.ExitCode -eq 0 -or ($after4 - $before4) -ne 2 -or $r4.Text -notmatch "category=HASH_MISMATCH" -or (Test-Path (Join-Path $r4.CacheDir "zlib-1.4.tar.xz")) -or (Test-Path (Join-Path $r4.SrcDir "zlib-1.4")) -or (Test-Path $SpyLog)) {
        throw "Case 4 failed (rc=$($r4.ExitCode), req=$($after4 - $before4)): $($r4.Text)"
    }
    Assert-NoTmpFiles $r4.CacheDir
    Write-Output "DEP_REGRESSION_PASS [wrong_hash_rejected_before_extract]"

    # 5a. Retry recovery
    $before5a = Get-ReqCount
    $r5a = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c5a") -Urls "$BaseUrl/flaky_html_then_good/zlib-1.4.tar.xz" -Mode "download"
    $after5a = Get-ReqCount
    $c5aTar = Join-Path $r5a.CacheDir "zlib-1.4.tar.xz"
    if ($r5a.ExitCode -ne 0 -or ($after5a - $before5a) -ne 2 -or $r5a.Text -notmatch "category=DOWNLOAD_CONTENT_INVALID" -or $r5a.Text -notmatch "DEP_VERIFIED name=zlib .*hash=$ZlibExpSha") {
        throw "Case 5a failed (req=$($after5a - $before5a)): $($r5a.Text)"
    }
    if (-not (Test-Path (Join-Path $r5a.SrcDir "zlib-1.4\zlib.h")) -or (Get-Item -Path $c5aTar).Length -ne 1320316 -or (Get-Sha256Lower $c5aTar) -ne $ZlibExpSha) {
        throw "Case 5a missing verified extracted tree, size, or cached hash"
    }
    Assert-NoTmpFiles $r5a.CacheDir
    Write-Output "DEP_REGRESSION_PASS [same_url_retry_recovery]"

    # 5b. Fallback mirror recovery
    $before5b = Get-ReqCount
    $r5b = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c5b") -Urls "$BaseUrl/html200/zlib-1.4.tar.xz $BaseUrl/good/zlib-1.4.tar.xz" -Mode "download"
    $after5b = Get-ReqCount
    $c5bTar = Join-Path $r5b.CacheDir "zlib-1.4.tar.xz"
    if ($r5b.ExitCode -ne 0 -or ($after5b - $before5b) -ne 3 -or $r5b.Text -notmatch "DOWNLOAD_FALLBACK_VERIFIED name=zlib source_kind=fallback_mirror" -or $r5b.Text -notmatch "bytes=1320316" -or $r5b.Text -notmatch "verification=PASS") {
        throw "Case 5b failed (req=$($after5b - $before5b)): $($r5b.Text)"
    }
    if (-not (Test-Path (Join-Path $r5b.SrcDir "zlib-1.4\zlib.h")) -or (Get-Item -Path $c5bTar).Length -ne 1320316 -or (Get-Sha256Lower $c5bTar) -ne $ZlibExpSha) {
        throw "Case 5b missing verified extracted tree, size, or cached hash"
    }
    Assert-NoTmpFiles $r5b.CacheDir
    Write-Output "DEP_REGRESSION_PASS [fallback_mirror_recovery]"

    # 6. All sources fail (covers all 4 failure categories and preserves per-attempt details)
    if (Test-Path $SpyLog) { Remove-Item $SpyLog -Force }
    $before6 = Get-ReqCount
    $r6 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c6") -Urls "$BaseUrl/http500/zlib-1.4.tar.xz $BaseUrl/html200/zlib-1.4.tar.xz $BaseUrl/partial12k/zlib-1.4.tar.xz $BaseUrl/wronghash/zlib-1.4.tar.xz" -Mode "download" -UseSpy $true
    $after6 = Get-ReqCount
    if ($r6.ExitCode -eq 0 -or ($after6 - $before6) -ne 8 -or $r6.Text -notmatch "category=HTTP_REQUEST_ERROR" -or $r6.Text -notmatch "category=DOWNLOAD_CONTENT_INVALID" -or $r6.Text -notmatch "category=ARCHIVE_INTEGRITY_ERROR" -or $r6.Text -notmatch "category=HASH_MISMATCH" -or $r6.Text -notmatch "(?s)Details: .*src#0.*src#1.*src#2.*src#3" -or (Test-Path (Join-Path $r6.CacheDir "zlib-1.4.tar.xz")) -or (Test-Path (Join-Path $r6.SrcDir "zlib-1.4")) -or (Test-Path $SpyLog)) {
        throw "Case 6 failed (rc=$($r6.ExitCode), req=$($after6 - $before6)): $($r6.Text)"
    }
    Assert-NoTmpFiles $r6.CacheDir
    Write-Output "DEP_REGRESSION_PASS [all_sources_fail_rejected]"

    # 7. Offline mode zero network
    $before7 = Get-ReqCount
    $r7 = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "c7") -Urls "$BaseUrl/good/zlib-1.4.tar.xz" -Mode "offline"
    $after7 = Get-ReqCount
    if ($r7.ExitCode -eq 0 -or $after7 -ne $before7 -or (Test-Path (Join-Path $r7.CacheDir "zlib-1.4.tar.xz")) -or (Test-Path (Join-Path $r7.SrcDir "zlib-1.4"))) {
        throw "Case 7 failed (rc=$($r7.ExitCode), req=$before7->$after7)"
    }
    Write-Output "DEP_REGRESSION_PASS [offline_mode_zero_network]"

    # 8. Existing valid & corrupted cache preserved
    $c8Dir = Join-Path $Tmp "c8"
    $c8Cache = Join-Path $c8Dir "cache"
    New-Item -ItemType Directory -Force -Path $c8Cache | Out-Null
    Copy-Item -Path $GoodZlibPath -Destination (Join-Path $c8Cache "zlib-1.4.tar.xz") -Force
    $before8 = Get-ReqCount
    $r8a = Invoke-PrepIsolated -CaseDir $c8Dir -Urls "$BaseUrl/http500/zlib-1.4.tar.xz" -Mode "download"
    $after8 = Get-ReqCount
    if ($r8a.ExitCode -ne 0 -or $after8 -ne $before8 -or (Get-Sha256Lower (Join-Path $c8Cache "zlib-1.4.tar.xz")) -ne $ZlibExpSha) {
        throw "Case 8a failed: $($r8a.Text)"
    }
    $r8b = Invoke-PrepIsolated -CaseDir $c8Dir -Urls "$BaseUrl/http500/zlib-1.4.tar.xz" -Mode "offline" -CustomTar $WrongHashXz
    if ($r8b.ExitCode -eq 0 -or (Get-Sha256Lower (Join-Path $c8Cache "zlib-1.4.tar.xz")) -ne $ZlibExpSha) {
        throw "Case 8b failed"
    }

    $c8cDir = Join-Path $Tmp "c8c"
    $c8cCache = Join-Path $c8cDir "cache"
    New-Item -ItemType Directory -Force -Path $c8cCache | Out-Null
    Set-Content -Path (Join-Path $c8cCache "zlib-1.4.tar.xz") -Value "CORRUPTED_CACHE" -Encoding ASCII
    $corruptSha = Get-Sha256Lower (Join-Path $c8cCache "zlib-1.4.tar.xz")
    $before8c = Get-ReqCount
    $r8c = Invoke-PrepIsolated -CaseDir $c8cDir -Urls "$BaseUrl/good/zlib-1.4.tar.xz" -Mode "download"
    $after8c = Get-ReqCount
    if ($r8c.ExitCode -eq 0 -or $after8c -ne $before8c -or (Get-Sha256Lower (Join-Path $c8cCache "zlib-1.4.tar.xz")) -ne $corruptSha) {
        throw "Case 8c failed: $($r8c.Text)"
    }
    Write-Output "DEP_REGRESSION_PASS [existing_cache_preserved]"

    Write-Output "DEP_REGRESSION_PASS=9/9"
    Write-Output "WINDOWS_DEP_REGRESSION_PASS=9/9"
    Write-Output "ARCHIVE_DEP_DOWNLOAD_REGRESSION_TESTS=PASS (9/9 cases)"

    # --- TASK-07: Optional Live GitHub Mirror Fallback Integration Test ---
    if ($RunLiveFallbackCheck -or $env:ARCX_RUN_LIVE_FALLBACK_TEST -eq "1") {
        $liveUrls = "$BaseUrl/http500/zlib-1.4.tar.xz https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.xz"
        $rLive = Invoke-PrepIsolated -CaseDir (Join-Path $Tmp "live_gh") -Urls $liveUrls -Mode "download" -PreserveProxies $true
        $liveTar = Join-Path $rLive.CacheDir "zlib-1.4.tar.xz"
        if ($rLive.ExitCode -ne 0 -or $rLive.Text -notmatch "DOWNLOAD_FALLBACK_VERIFIED name=zlib source_kind=fallback_mirror" -or $rLive.Text -notmatch "bytes=1320316" -or $rLive.Text -notmatch "hash=$ZlibExpSha") {
            throw "Live GitHub fallback check failed (rc=$($rLive.ExitCode)): $($rLive.Text)"
        }
        if (-not (Test-Path (Join-Path $rLive.SrcDir "zlib-1.4\zlib.h")) -or (Get-Item -Path $liveTar).Length -ne 1320316 -or (Get-Sha256Lower $liveTar) -ne $ZlibExpSha) {
            throw "Live GitHub fallback artifact verification failed"
        }
        Write-Output "LIVE_GITHUB_FALLBACK_TEST=PASS"
    }
} finally {
    if ($null -ne $ServerProc -and -not $ServerProc.HasExited) {
        Stop-Process -Id $ServerProc.Id -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -Path $Tmp -Recurse -Force -ErrorAction SilentlyContinue
}
