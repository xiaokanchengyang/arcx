$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Test-Path (Join-Path $Root "CMakeLists.txt"))) {
    $Root = Split-Path -Parent $Root
}
Set-Location $Root

$LogDir = Join-Path $Root "win_logs"
$WorkDir = Join-Path $Root "win_build_p1_02b"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
if (Test-Path $WorkDir) {
    Remove-Item -Recurse -Force $WorkDir
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$SummaryLog = Join-Path $LogDir "p1_02b_win_summary.log"
"=== ARCX P1-02B Windows Verification (MSVC + LLVM Clang, PORTABLE + SYSTEM-Reject) ===" | Tee-Object -FilePath $SummaryLog
"Root: $Root" | Tee-Object -FilePath $SummaryLog -Append
"OS: $([System.Environment]::OSVersion.VersionString)" | Tee-Object -FilePath $SummaryLog -Append
"TIMESTAMP=$(Get-Date -Format 'yyyy-MM-ddTHH:mm:ssK')" | Tee-Object -FilePath $SummaryLog -Append

foreach ($t in @("cmake", "ninja", "cl", "clang", "clang++", "llvm-readobj", "dumpbin")) {
    $cmd = Get-Command $t -ErrorAction SilentlyContinue
    if ($cmd) {
        "FOUND $t -> $($cmd.Source)" | Tee-Object -FilePath $SummaryLog -Append
        if ($t -in @("clang", "clang++", "cmake")) {
            $verLine = (& $t --version | Select-Object -First 1)
            "VERSION $t -> $verLine" | Tee-Object -FilePath $SummaryLog -Append
        }
    } else {
        "MISSING $t" | Tee-Object -FilePath $SummaryLog -Append
    }
}

"`n--- 0. Verify prepare_utf8proc.ps1 (SHA-256 Verified Offline Stage) ---" | Tee-Object -FilePath $SummaryLog -Append
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Root "scripts\prepare_utf8proc.ps1") 2>&1 | Tee-Object -FilePath $SummaryLog -Append
if ($LASTEXITCODE -ne 0) {
    throw "prepare_utf8proc.ps1 failed with exit code $LASTEXITCODE"
}

function Write-LogLine {
    param(
        [string]$Message,
        [string]$LogFile
    )
    Write-Host $Message
    if (-not [string]::IsNullOrWhiteSpace($LogFile)) {
        Add-Content -Path $LogFile -Value $Message -Encoding UTF8
    }
}

function Invoke-NativeLogged {
    param(
        [string]$FilePath,
        [string[]]$ArgumentList,
        [string]$LogFile
    )
    $exe = (Get-Command $FilePath -ErrorAction Stop).Source
    $tmpDir = Join-Path $WorkDir "_proc_tmp"
    New-Item -ItemType Directory -Force -Path $tmpDir | Out-Null
    $id = [System.Guid]::NewGuid().ToString("N")
    $stdinEmpty = Join-Path $tmpDir "stdin_${id}.txt"
    $stdoutFile = Join-Path $tmpDir "stdout_${id}.txt"
    $stderrFile = Join-Path $tmpDir "stderr_${id}.txt"
    Set-Content -Path $stdinEmpty -Value "" -NoNewline -Encoding ASCII

    $quotedArgs = ($ArgumentList | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }) -join ' '

    $proc = Start-Process -FilePath $exe -ArgumentList $quotedArgs `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardInput $stdinEmpty `
        -RedirectStandardOutput $stdoutFile `
        -RedirectStandardError $stderrFile

    $stdoutText = if (Test-Path $stdoutFile) { Get-Content -Path $stdoutFile -Raw } else { "" }
    $stderrText = if (Test-Path $stderrFile) { Get-Content -Path $stderrFile -Raw } else { "" }
    if ($stdoutText) {
        Write-Host $stdoutText.TrimEnd("`r", "`n")
        Add-Content -Path $LogFile -Value $stdoutText.TrimEnd("`r", "`n") -Encoding UTF8
    }
    if ($stderrText) {
        Write-Host $stderrText.TrimEnd("`r", "`n")
        Add-Content -Path $LogFile -Value $stderrText.TrimEnd("`r", "`n") -Encoding UTF8
    }
    $global:LASTEXITCODE = 0
    return [pscustomobject]@{
        ExitCode = $proc.ExitCode
        Combined = ($stdoutText + "`n" + $stderrText)
    }
}

function Invoke-ExpectedCMakeFailure {
    param(
        [string[]]$CMakeArgs,
        [string]$ExpectedPattern,
        [string]$WorkTempDir,
        [string]$LogFile
    )
    New-Item -ItemType Directory -Force -Path $WorkTempDir | Out-Null
    $res = Invoke-NativeLogged -FilePath "cmake" -ArgumentList $CMakeArgs -LogFile $LogFile
    return [pscustomobject]@{
        Matched  = ($res.ExitCode -ne 0) -and ($res.Combined -match $ExpectedPattern)
        ExitCode = $res.ExitCode
    }
}

function Invoke-WinP102BLane {
    param(
        [string]$LaneName,
        [string]$CompilerC,
        [string]$CompilerCxx
    )

    $LaneLog = Join-Path $LogDir "p1_02b_win_${LaneName}.log"
    Set-Content -Path $LaneLog -Value "" -NoNewline -Encoding UTF8
    $NegSysDir = Join-Path $WorkDir "neg_sys_${LaneName}"
    $NegLogTmp = Join-Path $WorkDir "neg_sys_${LaneName}_logs"
    $BuildDir = Join-Path $WorkDir "build_${LaneName}"
    $InstallDir = Join-Path $WorkDir "install_${LaneName}"
    $SmokeDefDir = Join-Path $WorkDir "smoke_${LaneName}_default"
    $SmokeStaticDir = Join-Path $WorkDir "smoke_${LaneName}_static"

    $CompilerCPath = (Get-Command $CompilerC -ErrorAction Stop).Source
    $CompilerCxxPath = (Get-Command $CompilerCxx -ErrorAction Stop).Source

    Write-LogLine "=== P1-02B Windows Lane: $LaneName (CC=$CompilerCPath, CXX=$CompilerCxxPath) ===" $LaneLog
    if ($LaneName -eq "clang") {
        if ((Split-Path -Parent $CompilerCPath) -ne (Split-Path -Parent $CompilerCxxPath)) {
            throw "clang and clang++ resolved to different directories: $CompilerCPath vs $CompilerCxxPath"
        }
        $cVerLine = (& $CompilerCPath --version | Select-Object -First 1)
        Write-LogLine "CLANG_LANE_VERSION=$cVerLine" $SummaryLog
        if ($cVerLine -match 'clang version (\d+)\.' -and [int]$Matches[1] -lt 22) {
            throw "Windows Clang version $($Matches[1]) < 22 (VS STL requires Clang >= 22)"
        }
    }

    $prevCC = $env:CC
    $prevCXX = $env:CXX
    $env:CC = $CompilerCPath
    $env:CXX = $CompilerCxxPath

    [bool]$laneOk = $true
    try {
        Write-LogLine "`n--- 1. Verify Windows SYSTEM + utf8proc=ON explicitly FATAL_ERRORs (UNSUPPORTED) ---" $LaneLog
        $negRes = Invoke-ExpectedCMakeFailure `
            -CMakeArgs @(
                "-S", $Root, "-B", $NegSysDir, "-G", "Ninja",
                "-DCMAKE_C_COMPILER=$CompilerCPath",
                "-DARCX_DEPENDENCY_MODE=SYSTEM",
                "-DARCX_ENABLE_UTF8PROC=ON"
            ) `
            -ExpectedPattern 'UNSUPPORTED' `
            -WorkTempDir $NegLogTmp `
            -LogFile $LaneLog
        if (-not $negRes.Matched) {
            Write-LogLine "${LaneName}_WIN_SYSTEM_REJECT=FAIL (rc=$($negRes.ExitCode))" $SummaryLog
            $laneOk = $false
        } else {
            Write-LogLine "${LaneName}_WIN_SYSTEM_REJECT=PASS (rc=$($negRes.ExitCode))" $SummaryLog
        }

        if ($laneOk) {
            Write-LogLine "`n--- 2. CMake Configure & Build (PORTABLE Offline, DLL + Static + CLI + Tests) ---" $LaneLog
            $cfgRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                "-S", $Root, "-B", $BuildDir, "-G", "Ninja",
                "-DCMAKE_BUILD_TYPE=Release",
                "-DCMAKE_C_COMPILER=$CompilerCPath",
                "-DARCX_DEPENDENCY_MODE=PORTABLE",
                "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
                "-DARCX_BUILD_SHARED=ON",
                "-DARCX_BUILD_STATIC=ON",
                "-DARCX_BUILD_CLI=ON",
                "-DARCX_BUILD_TESTS=ON",
                "-DARCX_WARNINGS_AS_ERRORS=ON"
            ) -LogFile $LaneLog
            Write-LogLine "${LaneName}_CONFIGURE_RC=$($cfgRes.ExitCode)" $SummaryLog
            if ($cfgRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            $cacheCcLine = Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") -Pattern '^CMAKE_C_COMPILER:FILEPATH=(.+)$' | Select-Object -First 1
            if ($cacheCcLine) {
                $actualCc = $cacheCcLine.Matches[0].Groups[1].Value.Replace('/', '\')
                Write-LogLine "${LaneName}_RESOLVED_CC=$actualCc" $SummaryLog
                if ($actualCc.ToLowerInvariant() -ne $CompilerCPath.ToLowerInvariant()) {
                    throw "Toolchain mixup in ${LaneName}: expected $CompilerCPath, got $actualCc"
                }
            }
            $bldRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $BuildDir) -LogFile $LaneLog
            Write-LogLine "${LaneName}_BUILD_RC=$($bldRes.ExitCode)" $SummaryLog
            if ($bldRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 3. CTest (All 11 P1-01A + P1-02A + P1-02B Tests) ---" $LaneLog
            $tstRes = Invoke-NativeLogged -FilePath "ctest" -ArgumentList @("--test-dir", $BuildDir, "--output-on-failure", "-V") -LogFile $LaneLog
            Write-LogLine "${LaneName}_CTEST_RC=$($tstRes.ExitCode)" $SummaryLog
            if ($tstRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 4. PE Export Table Strict 30-Symbol Whitelist (Zero utf8proc Leaks) ---" $LaneLog
            $peAuditScript = Join-Path $Root "scripts\verify_pe_exports.ps1"
            foreach ($dllName in @("arcx.dll", "test_export_visibility.dll")) {
                $dllPath = Join-Path $BuildDir $dllName
                $peRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
                    "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $peAuditScript, "-DllPath", $dllPath
                ) -LogFile $LaneLog
                if ($peRes.ExitCode -ne 0) { $laneOk = $false }
            }
            Write-LogLine "${LaneName}_PE_EXPORT_RC=$(if ($laneOk) { 0 } else { 1 })" $SummaryLog
        }

        if ($laneOk) {
            Write-LogLine "`n--- 5. Standalone find_package C11/C++17 Consumer Verification ---" $LaneLog
            $instRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--install", $BuildDir, "--prefix", $InstallDir) -LogFile $LaneLog
            if ($instRes.ExitCode -ne 0) { $laneOk = $false }

            if ($laneOk) {
                $scRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                    "-S", (Join-Path $Root "tests\consumer_smoke"), "-B", $SmokeDefDir, "-G", "Ninja",
                    "-DCMAKE_C_COMPILER=$CompilerCPath", "-DCMAKE_CXX_COMPILER=$CompilerCxxPath",
                    "-DCMAKE_PREFIX_PATH=$InstallDir"
                ) -LogFile $LaneLog
                if ($scRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                $sbRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $SmokeDefDir) -LogFile $LaneLog
                if ($sbRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe", "smoke_c11_shared.exe", "smoke_cpp17_shared.exe", "smoke_c11_static.exe", "smoke_cpp17_static.exe")) {
                    $exRes = Invoke-NativeLogged -FilePath (Join-Path $SmokeDefDir $exe) -ArgumentList @() -LogFile $LaneLog
                    if ($exRes.ExitCode -ne 0) { $laneOk = $false }
                }
            }
            if ($laneOk) {
                $sscRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                    "-S", (Join-Path $Root "tests\consumer_smoke"), "-B", $SmokeStaticDir, "-G", "Ninja",
                    "-DCMAKE_C_COMPILER=$CompilerCPath", "-DCMAKE_CXX_COMPILER=$CompilerCxxPath",
                    "-DCMAKE_PREFIX_PATH=$InstallDir", "-DARCX_USE_STATIC_LIBS=ON"
                ) -LogFile $LaneLog
                if ($sscRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                $ssbRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $SmokeStaticDir) -LogFile $LaneLog
                if ($ssbRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe")) {
                    $exRes2 = Invoke-NativeLogged -FilePath (Join-Path $SmokeStaticDir $exe) -ArgumentList @() -LogFile $LaneLog
                    if ($exRes2.ExitCode -ne 0) { $laneOk = $false }
                }
            }
        }
    } finally {
        $env:CC = $prevCC
        $env:CXX = $prevCXX
    }

    if ($laneOk) {
        Write-LogLine "${LaneName}_OVERALL=PASS" $SummaryLog
    } else {
        Write-LogLine "${LaneName}_OVERALL=FAIL" $SummaryLog
    }
    return $laneOk
}

$msvcOk = $true
if (Get-Command "cl" -ErrorAction SilentlyContinue) {
    $msvcOk = Invoke-WinP102BLane -LaneName "msvc" -CompilerC "cl" -CompilerCxx "cl"
} else {
    "MSVC_SKIPPED=cl_not_found" | Tee-Object -FilePath $SummaryLog -Append
    $msvcOk = $false
}

$clangOk = $true
if (Get-Command "clang" -ErrorAction SilentlyContinue) {
    $clangOk = Invoke-WinP102BLane -LaneName "clang" -CompilerC "clang" -CompilerCxx "clang++"
} else {
    "CLANG_SKIPPED=clang_not_found" | Tee-Object -FilePath $SummaryLog -Append
    $clangOk = $false
}

if (-not $msvcOk -or -not $clangOk) {
    exit 1
}
exit 0
