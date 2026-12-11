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

function Invoke-ExpectedCMakeFailure {
    param(
        [string[]]$CMakeArgs,
        [string]$ExpectedPattern,
        [string]$WorkTempDir,
        [string]$LogFile
    )
    $cmakeExe = (Get-Command cmake -ErrorAction Stop).Source
    New-Item -ItemType Directory -Force -Path $WorkTempDir | Out-Null
    $stdoutFile = Join-Path $WorkTempDir "cmake_neg_stdout.txt"
    $stderrFile = Join-Path $WorkTempDir "cmake_neg_stderr.txt"
    Remove-Item -Path $stdoutFile, $stderrFile -Force -ErrorAction SilentlyContinue

    $quotedArgs = ($CMakeArgs | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }) -join ' '

    $proc = Start-Process -FilePath $cmakeExe -ArgumentList $quotedArgs `
        -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $stdoutFile `
        -RedirectStandardError $stderrFile

    $stdoutText = if (Test-Path $stdoutFile) { Get-Content -Path $stdoutFile -Raw } else { "" }
    $stderrText = if (Test-Path $stderrFile) { Get-Content -Path $stderrFile -Raw } else { "" }
    if ($stdoutText) { $stdoutText | Tee-Object -FilePath $LogFile -Append | Out-Null }
    if ($stderrText) { $stderrText | Tee-Object -FilePath $LogFile -Append | Out-Null }

    $combined = ($stdoutText + "`n" + $stderrText)
    $global:LASTEXITCODE = 0
    return [pscustomobject]@{
        Matched  = ($proc.ExitCode -ne 0) -and ($combined -match $ExpectedPattern)
        ExitCode = $proc.ExitCode
    }
}

function Invoke-WinP102BLane {
    param(
        [string]$LaneName,
        [string]$CompilerC,
        [string]$CompilerCxx
    )

    $LaneLog = Join-Path $LogDir "p1_02b_win_${LaneName}.log"
    $NegSysDir = Join-Path $WorkDir "neg_sys_${LaneName}"
    $NegLogTmp = Join-Path $WorkDir "neg_sys_${LaneName}_logs"
    $BuildDir = Join-Path $WorkDir "build_${LaneName}"
    $InstallDir = Join-Path $WorkDir "install_${LaneName}"
    $SmokeDefDir = Join-Path $WorkDir "smoke_${LaneName}_default"
    $SmokeStaticDir = Join-Path $WorkDir "smoke_${LaneName}_static"

    $CompilerCPath = (Get-Command $CompilerC -ErrorAction Stop).Source
    $CompilerCxxPath = (Get-Command $CompilerCxx -ErrorAction Stop).Source

    "=== P1-02B Windows Lane: $LaneName (CC=$CompilerCPath, CXX=$CompilerCxxPath) ===" | Tee-Object -FilePath $LaneLog
    if ($LaneName -eq "clang") {
        if ((Split-Path -Parent $CompilerCPath) -ne (Split-Path -Parent $CompilerCxxPath)) {
            throw "clang and clang++ resolved to different directories: $CompilerCPath vs $CompilerCxxPath"
        }
        $cVerLine = (& $CompilerCPath --version | Select-Object -First 1)
        "CLANG_LANE_VERSION=$cVerLine" | Tee-Object -FilePath $SummaryLog -Append
        if ($cVerLine -match 'clang version (\d+)\.' -and [int]$Matches[1] -lt 22) {
            throw "Windows Clang version $($Matches[1]) < 22 (VS STL requires Clang >= 22)"
        }
    }

    $prevCC = $env:CC
    $prevCXX = $env:CXX
    $env:CC = $CompilerCPath
    $env:CXX = $CompilerCxxPath

    $laneOk = $true
    try {
        "`n--- 1. Verify Windows SYSTEM + utf8proc=ON explicitly FATAL_ERRORs (UNSUPPORTED) ---" | Tee-Object -FilePath $LaneLog -Append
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
            "${LaneName}_WIN_SYSTEM_REJECT=FAIL (rc=$($negRes.ExitCode))" | Tee-Object -FilePath $SummaryLog -Append
            $laneOk = $false
        } else {
            "${LaneName}_WIN_SYSTEM_REJECT=PASS (rc=$($negRes.ExitCode))" | Tee-Object -FilePath $SummaryLog -Append
        }

        if ($laneOk) {
            "`n--- 2. CMake Configure & Build (PORTABLE Offline, DLL + Static + CLI + Tests) ---" | Tee-Object -FilePath $LaneLog -Append
            & cmake -S $Root -B $BuildDir -G Ninja `
                -DCMAKE_BUILD_TYPE=Release `
                -DCMAKE_C_COMPILER="$CompilerCPath" `
                -DARCX_DEPENDENCY_MODE=PORTABLE `
                -DFETCHCONTENT_FULLY_DISCONNECTED=ON `
                -DARCX_BUILD_SHARED=ON `
                -DARCX_BUILD_STATIC=ON `
                -DARCX_BUILD_CLI=ON `
                -DARCX_BUILD_TESTS=ON `
                -DARCX_WARNINGS_AS_ERRORS=ON 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_CONFIGURE_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            $cacheCcLine = Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") -Pattern '^CMAKE_C_COMPILER:FILEPATH=(.+)$' | Select-Object -First 1
            if ($cacheCcLine) {
                $actualCc = $cacheCcLine.Matches[0].Groups[1].Value.Replace('/', '\')
                "${LaneName}_RESOLVED_CC=$actualCc" | Tee-Object -FilePath $SummaryLog -Append
                if ($actualCc.ToLowerInvariant() -ne $CompilerCPath.ToLowerInvariant()) {
                    throw "Toolchain mixup in ${LaneName}: expected $CompilerCPath, got $actualCc"
                }
            }
            & cmake --build $BuildDir 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_BUILD_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 3. CTest (All 11 P1-01A + P1-02A + P1-02B Tests) ---" | Tee-Object -FilePath $LaneLog -Append
            & ctest --test-dir $BuildDir --output-on-failure -V 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_CTEST_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 4. PE Export Table Strict 30-Symbol Whitelist (Zero utf8proc Leaks) ---" | Tee-Object -FilePath $LaneLog -Append
            $peAuditScript = Join-Path $Root "scripts\verify_pe_exports.ps1"
            foreach ($dllName in @("arcx.dll", "test_export_visibility.dll")) {
                $dllPath = Join-Path $BuildDir $dllName
                & powershell -NoProfile -ExecutionPolicy Bypass -File $peAuditScript -DllPath $dllPath 2>&1 | Tee-Object -FilePath $LaneLog -Append
                if ($LASTEXITCODE -ne 0) { $laneOk = $false }
            }
            "${LaneName}_PE_EXPORT_RC=$(if ($laneOk) { 0 } else { 1 })" | Tee-Object -FilePath $SummaryLog -Append
        }

        if ($laneOk) {
            "`n--- 5. Standalone find_package C11/C++17 Consumer Verification ---" | Tee-Object -FilePath $LaneLog -Append
            & cmake --install $BuildDir --prefix $InstallDir 2>&1 | Tee-Object -FilePath $LaneLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }

            if ($laneOk) {
                & cmake -S (Join-Path $Root "tests\consumer_smoke") -B $SmokeDefDir -G Ninja -DCMAKE_C_COMPILER="$CompilerCPath" -DCMAKE_CXX_COMPILER="$CompilerCxxPath" -DCMAKE_PREFIX_PATH="$InstallDir" 2>&1 | Tee-Object -FilePath $LaneLog -Append
                if ($LASTEXITCODE -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                & cmake --build $SmokeDefDir 2>&1 | Tee-Object -FilePath $LaneLog -Append
                if ($LASTEXITCODE -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe", "smoke_c11_shared.exe", "smoke_cpp17_shared.exe", "smoke_c11_static.exe", "smoke_cpp17_static.exe")) {
                    & (Join-Path $SmokeDefDir $exe) 2>&1 | Tee-Object -FilePath $LaneLog -Append
                    if ($LASTEXITCODE -ne 0) { $laneOk = $false }
                }
            }
            if ($laneOk) {
                & cmake -S (Join-Path $Root "tests\consumer_smoke") -B $SmokeStaticDir -G Ninja -DCMAKE_C_COMPILER="$CompilerCPath" -DCMAKE_CXX_COMPILER="$CompilerCxxPath" -DCMAKE_PREFIX_PATH="$InstallDir" -DARCX_USE_STATIC_LIBS=ON 2>&1 | Tee-Object -FilePath $LaneLog -Append
                if ($LASTEXITCODE -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                & cmake --build $SmokeStaticDir 2>&1 | Tee-Object -FilePath $LaneLog -Append
                if ($LASTEXITCODE -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe")) {
                    & (Join-Path $SmokeStaticDir $exe) 2>&1 | Tee-Object -FilePath $LaneLog -Append
                    if ($LASTEXITCODE -ne 0) { $laneOk = $false }
                }
            }
        }
    } finally {
        $env:CC = $prevCC
        $env:CXX = $prevCXX
    }

    if ($laneOk) {
        "${LaneName}_OVERALL=PASS" | Tee-Object -FilePath $SummaryLog -Append
    } else {
        "${LaneName}_OVERALL=FAIL" | Tee-Object -FilePath $SummaryLog -Append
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
