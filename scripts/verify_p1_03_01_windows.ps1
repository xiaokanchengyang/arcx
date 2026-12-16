$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Test-Path (Join-Path $Root "CMakeLists.txt"))) {
    $Root = Split-Path -Parent $Root
}
Set-Location $Root

$LogDir = Join-Path $Root "tests\phase1\p1_03_01_reports"
$WorkDir = Join-Path $Root "win_build_p1_03_01"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
if (Test-Path $WorkDir) {
    Remove-Item -Recurse -Force $WorkDir
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

function Write-LogLine {
    param([string]$Message, [string]$LogFile)
    Write-Host $Message
    if (-not [string]::IsNullOrWhiteSpace($LogFile)) {
        Add-Content -Path $LogFile -Value $Message -Encoding UTF8
    }
}

$SummaryLog = Join-Path $LogDir "p1_03_01_win_summary.log"
Set-Content -Path $SummaryLog -Value "" -NoNewline -Encoding UTF8
Write-LogLine "=== ARCX P1-03-01 Windows Verification (MSVC + LLVM Clang, Offline Static LibArchive + Codec Stack) ===" $SummaryLog
Write-LogLine "Root: $Root" $SummaryLog
Write-LogLine "OS: $([System.Environment]::OSVersion.VersionString)" $SummaryLog
Write-LogLine "TIMESTAMP=$(Get-Date -Format 'yyyy-MM-ddTHH:mm:ssK')" $SummaryLog

foreach ($t in @("cmake", "ninja", "cl", "clang", "clang++", "llvm-readobj", "dumpbin")) {
    $cmd = Get-Command $t -ErrorAction SilentlyContinue
    if ($cmd) {
        Write-LogLine "FOUND $t -> $($cmd.Source)" $SummaryLog
        if ($t -in @("clang", "clang++", "cmake")) {
            $verLine = (& $t --version | Select-Object -First 1)
            Write-LogLine "VERSION $t -> $verLine" $SummaryLog
        }
    } else {
        Write-LogLine "MISSING $t" $SummaryLog
    }
}

function Invoke-NativeLogged {
    param([string]$FilePath, [string[]]$ArgumentList, [string]$LogFile)
    $exe = (Get-Command $FilePath -ErrorAction Stop).Source
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $outputLines = @()
    $rc = 0
    try {
        $raw = & $exe @ArgumentList 2>&1
        $rc = $LASTEXITCODE
        $global:LASTEXITCODE = 0
        $outputLines = @($raw | ForEach-Object {
            if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.ToString() } else { "$_" }
        })
    } finally {
        $ErrorActionPreference = $prevEap
    }
    $combined = ($outputLines -join "`r`n")
    if ($combined) {
        Write-Host $combined
        Add-Content -Path $LogFile -Value $combined -Encoding UTF8
    }
    return [pscustomobject]@{ ExitCode = $rc; Combined = $combined }
}

Write-LogLine "`n--- 0. PowerShell Parser Gate (Zero ParserErrors Required) ---" $SummaryLog
$psHostCmd = (Get-Command pwsh -ErrorAction SilentlyContinue)
if (-not $psHostCmd) { $psHostCmd = Get-Command powershell -ErrorAction Stop }
$parseRes = Invoke-NativeLogged -FilePath $psHostCmd.Source -ArgumentList @(
    "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\check_ps_parser.ps1")
) -LogFile $SummaryLog
if ($parseRes.ExitCode -ne 0 -or
    ($parseRes.Combined -notmatch 'POWERSHELL_PARSE_PASS=prepare_archive_deps\.ps1') -or
    ($parseRes.Combined -notmatch 'POWERSHELL_PARSE_PASS=test_prepare_archive_deps\.ps1') -or
    ($parseRes.Combined -notmatch 'POWERSHELL_PARSE_PASS=prepare_utf8proc\.ps1') -or
    ($parseRes.Combined -notmatch 'POWERSHELL_PARSE_PASS=verify_p1_03_01_windows\.ps1') -or
    ($parseRes.Combined -notmatch 'POWERSHELL_PARSE_PASS=check_ps_parser\.ps1')) {
    Write-LogLine "POWERSHELL_PARSE_GATE=FAIL" $SummaryLog
    exit 1
}

function Invoke-ExpectedCMakeFailure {
    param(
        [string[]]$CMakeArgs,
        [string]$ExpectedPattern = "",
        [string]$ExpectedExact = "",
        [string]$ForbiddenPhrase = "",
        [string]$WorkTempDir,
        [string]$LogFile
    )
    New-Item -ItemType Directory -Force -Path $WorkTempDir | Out-Null
    $res = Invoke-NativeLogged -FilePath "cmake" -ArgumentList $CMakeArgs -LogFile $LogFile
    $normalized = [regex]::Replace($res.Combined, '\s+', ' ').Trim()
    [bool]$ok = ($res.ExitCode -ne 0)
    if ($ok -and -not [string]::IsNullOrEmpty($ExpectedExact)) {
        $ok = $normalized.Contains($ExpectedExact)
    } elseif ($ok -and -not [string]::IsNullOrEmpty($ExpectedPattern)) {
        $ok = ($normalized -match $ExpectedPattern)
    }
    if ($ok -and -not [string]::IsNullOrEmpty($ForbiddenPhrase)) {
        if ($normalized.Contains($ForbiddenPhrase)) { $ok = $false }
    }
    return [pscustomobject]@{
        Matched    = $ok
        ExitCode   = $res.ExitCode
        Normalized = $normalized
    }
}

function Invoke-WinP10301Lane {
    param([string]$LaneName, [string]$DepToolchain, [string]$CompilerC, [string]$CompilerCxx)

    $LaneLog = Join-Path $LogDir "p1_03_01_win_${LaneName}.log"
    Set-Content -Path $LaneLog -Value "" -NoNewline -Encoding UTF8
    $NegSysDir = Join-Path $WorkDir "neg_sys_${LaneName}"
    $NegLogTmp = Join-Path $WorkDir "neg_sys_${LaneName}_logs"
    $BuildDir = Join-Path $WorkDir "build_${LaneName}"
    $InstallDir = Join-Path $WorkDir "install_${LaneName}"
    $SmokeDir = Join-Path $WorkDir "smoke_${LaneName}"

    $CompilerCPath = (Get-Command $CompilerC -ErrorAction Stop).Source
    $CompilerCxxPath = (Get-Command $CompilerCxx -ErrorAction Stop).Source
    Write-LogLine "=== P1-03-01 Windows Lane: $LaneName ($DepToolchain, CC=$CompilerCPath, CXX=$CompilerCxxPath) ===" $LaneLog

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
        Write-LogLine "`n--- 0. Verify prepare_utf8proc.ps1 + prepare_archive_deps.ps1 ($DepToolchain, Offline) ---" $LaneLog
        $uRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
            "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_utf8proc.ps1")
        ) -LogFile $LaneLog
        if ($uRes.ExitCode -ne 0) { $laneOk = $false }

        if ($laneOk) {
            $aRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
                "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_archive_deps.ps1"),
                "-Mode", "offline", "-Toolchain", $DepToolchain
            ) -LogFile $LaneLog
            if ($aRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 1a. Verify Windows SYSTEM + utf8proc=ON (libarchive=OFF) Fails Explicitly ---" $LaneLog
            Write-LogLine "WINDOWS_SYSTEM_CHECK=utf8proc" $LaneLog
            $negUtfRes = Invoke-ExpectedCMakeFailure -CMakeArgs @(
                "-S", $Root, "-B", "${NegSysDir}_utf8", "-G", "Ninja",
                "-DCMAKE_C_COMPILER:FILEPATH=$CompilerCPath",
                "-DCMAKE_CXX_COMPILER:FILEPATH=$CompilerCxxPath",
                "-DARCX_DEPENDENCY_MODE=SYSTEM",
                "-DARCX_ENABLE_UTF8PROC=ON",
                "-DARCX_ENABLE_LIBARCHIVE=OFF"
            ) -ExpectedExact 'ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_UTF8PROC=ON is UNSUPPORTED on Windows' -WorkTempDir "${NegLogTmp}_utf8" -LogFile $LaneLog
            if (-not $negUtfRes.Matched) {
                Write-LogLine "${LaneName}_WIN_UTF8PROC_SYSTEM_REJECT=FAIL (rc=$($negUtfRes.ExitCode))" $SummaryLog
                $laneOk = $false
            } else {
                Write-LogLine "${LaneName}_WIN_UTF8PROC_SYSTEM_REJECT=PASS (rc=$($negUtfRes.ExitCode))" $SummaryLog
            }

            Write-LogLine "`n--- 1b. Verify Windows SYSTEM + utf8proc=OFF + libarchive=ON Fails Explicitly With LibArchive Attribution ---" $LaneLog
            Write-LogLine "WINDOWS_SYSTEM_CHECK=libarchive" $LaneLog
            $negRes = Invoke-ExpectedCMakeFailure -CMakeArgs @(
                "-S", $Root, "-B", $NegSysDir, "-G", "Ninja",
                "-DCMAKE_C_COMPILER:FILEPATH=$CompilerCPath",
                "-DCMAKE_CXX_COMPILER:FILEPATH=$CompilerCxxPath",
                "-DARCX_DEPENDENCY_MODE=SYSTEM",
                "-DARCX_ENABLE_UTF8PROC=OFF",
                "-DARCX_ENABLE_LIBARCHIVE=ON"
            ) -ExpectedExact 'ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_LIBARCHIVE=ON is UNSUPPORTED on Windows' `
              -ForbiddenPhrase 'ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_UTF8PROC=ON is UNSUPPORTED on Windows' `
              -WorkTempDir $NegLogTmp -LogFile $LaneLog
            if (-not $negRes.Matched) {
                Write-LogLine "${LaneName}_WIN_LIBARCHIVE_SYSTEM_REJECT=FAIL (rc=$($negRes.ExitCode))" $SummaryLog
                $laneOk = $false
            } else {
                Write-LogLine "${LaneName}_WIN_LIBARCHIVE_SYSTEM_REJECT=PASS (rc=$($negRes.ExitCode))" $SummaryLog
            }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 2. CMake Configure & Build (PORTABLE Offline + ARCX_ENABLE_LIBARCHIVE=ON) ---" $LaneLog
            $cfgRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                "-S", $Root, "-B", $BuildDir, "-G", "Ninja",
                "-DCMAKE_BUILD_TYPE=Release",
                "-DCMAKE_C_COMPILER:FILEPATH=$CompilerCPath",
                "-DCMAKE_CXX_COMPILER:FILEPATH=$CompilerCxxPath",
                "-DARCX_DEPENDENCY_MODE=PORTABLE",
                "-DARCX_ENABLE_LIBARCHIVE=ON",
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
            $cacheCcLine = Select-String -Path (Join-Path $BuildDir "CMakeCache.txt") -Pattern '^CMAKE_C_COMPILER(?::[^=]+)?=(.+)$' | Select-Object -First 1
            if (-not $cacheCcLine) { throw "Missing CMAKE_C_COMPILER in $BuildDir/CMakeCache.txt" }
            $actualCcNorm = [System.IO.Path]::GetFullPath($cacheCcLine.Matches[0].Groups[1].Value.Trim().Replace('/', '\')).TrimEnd('\')
            $expectedCcNorm = [System.IO.Path]::GetFullPath($CompilerCPath.Replace('/', '\')).TrimEnd('\')
            if ($actualCcNorm.ToLowerInvariant() -ne $expectedCcNorm.ToLowerInvariant()) {
                throw "Toolchain mixup in ${LaneName}: expected $expectedCcNorm, got $actualCcNorm"
            }

            $bldRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $BuildDir) -LogFile $LaneLog
            Write-LogLine "${LaneName}_BUILD_RC=$($bldRes.ExitCode)" $SummaryLog
            if ($bldRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            foreach ($relArt in @(
                "arcx.dll",
                "arcx_static.lib",
                "test_export_visibility.dll",
                "arcx.exe",
                "tests\phase1\p1_03_01_dependencies\p1_03_01_dep_smoke_c11.exe",
                "tests\phase1\p1_03_01_dependencies\p1_03_01_dep_smoke_cpp17.exe",
                "tests\phase1\p1_03_01_dependencies\test_p1_03_01_dep_visibility.dll"
            )) {
                $ap = Join-Path $BuildDir $relArt
                if (-not (Test-Path $ap)) {
                    Write-LogLine "MISSING_ARTIFACT=$ap" $LaneLog
                    $laneOk = $false
                } else {
                    Write-LogLine "VERIFIED_ARTIFACT=$relArt" $LaneLog
                }
            }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 3. CTest (All P1-01A + P1-02A + P1-02B + P1-03-01 Smoke Tests) ---" $LaneLog
            $tstRes = Invoke-NativeLogged -FilePath "ctest" -ArgumentList @("--test-dir", $BuildDir, "--output-on-failure", "-V") -LogFile $LaneLog
            Write-LogLine "${LaneName}_CTEST_RC=$($tstRes.ExitCode)" $SummaryLog
            if ($tstRes.ExitCode -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            Write-LogLine "`n--- 4. Exact 30-Symbol PE Export Whitelist (arcx.dll, fixture, and p1_03_01_dep_visibility.dll) ---" $LaneLog
            $peAuditScript = Join-Path $Root "scripts\verify_pe_exports.ps1"
            foreach ($dllRel in @("arcx.dll", "test_export_visibility.dll", "tests\phase1\p1_03_01_dependencies\test_p1_03_01_dep_visibility.dll")) {
                $peRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
                    "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $peAuditScript, "-DllPath", (Join-Path $BuildDir $dllRel)
                ) -LogFile $LaneLog
                if ($peRes.ExitCode -ne 0) { $laneOk = $false }
            }
            Write-LogLine "${LaneName}_PE_EXPORT_RC=$(if ($laneOk) { 0 } else { 1 })" $SummaryLog
        }

        if ($laneOk) {
            Write-LogLine "`n--- 5. Install & Consumer Smoke (find_package public API unchanged) ---" $LaneLog
            $instRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--install", $BuildDir, "--prefix", $InstallDir) -LogFile $LaneLog
            if ($instRes.ExitCode -ne 0) { $laneOk = $false }
            if ($laneOk -and -not (Test-Path (Join-Path $InstallDir "bin\arcx.dll"))) {
                Write-LogLine "ERROR: Missing installed DLL at $InstallDir\bin\arcx.dll" $LaneLog
                $laneOk = $false
            }
            if ($laneOk) {
                $scRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                    "-S", (Join-Path $Root "tests\consumer_smoke"), "-B", $SmokeDir, "-G", "Ninja",
                    "-DCMAKE_C_COMPILER:FILEPATH=$CompilerCPath", "-DCMAKE_CXX_COMPILER:FILEPATH=$CompilerCxxPath",
                    "-DCMAKE_PREFIX_PATH=$InstallDir"
                ) -LogFile $LaneLog
                if ($scRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk) {
                $sbRes = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $SmokeDir) -LogFile $LaneLog
                if ($sbRes.ExitCode -ne 0) { $laneOk = $false }
            }
            if ($laneOk -and -not (Test-Path (Join-Path $SmokeDir "arcx.dll"))) {
                Write-LogLine "ERROR: Missing copied DLL at $SmokeDir\arcx.dll" $LaneLog
                $laneOk = $false
            }
            if ($laneOk) {
                foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe", "smoke_c11_shared.exe", "smoke_cpp17_shared.exe", "smoke_c11_static.exe", "smoke_cpp17_static.exe")) {
                    $exRes = Invoke-NativeLogged -FilePath (Join-Path $SmokeDir $exe) -ArgumentList @() -LogFile $LaneLog
                    if ($exRes.ExitCode -ne 0) { $laneOk = $false }
                }
            }
            if ($laneOk) {
                $StaticIsoDir = Join-Path $WorkDir "smoke_${LaneName}_static_isolated"
                New-Item -ItemType Directory -Force -Path $StaticIsoDir | Out-Null
                Copy-Item (Join-Path $SmokeDir "smoke_c11_static.exe"), (Join-Path $SmokeDir "smoke_cpp17_static.exe") -Destination $StaticIsoDir -Force
                foreach ($exe in @("smoke_c11_static.exe", "smoke_cpp17_static.exe")) {
                    $isoRes = Invoke-NativeLogged -FilePath (Join-Path $StaticIsoDir $exe) -ArgumentList @() -LogFile $LaneLog
                    if ($isoRes.ExitCode -ne 0) { $laneOk = $false }
                }
            }
            if ($laneOk) {
                $SmokeStaticDir = Join-Path $WorkDir "smoke_${LaneName}_prefer_static"
                $ssCfg = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @(
                    "-S", (Join-Path $Root "tests\consumer_smoke"), "-B", $SmokeStaticDir, "-G", "Ninja",
                    "-DCMAKE_C_COMPILER:FILEPATH=$CompilerCPath", "-DCMAKE_CXX_COMPILER:FILEPATH=$CompilerCxxPath",
                    "-DCMAKE_PREFIX_PATH=$InstallDir", "-DARCX_USE_STATIC_LIBS=ON"
                ) -LogFile $LaneLog
                if ($ssCfg.ExitCode -ne 0) { $laneOk = $false }
                if ($laneOk) {
                    $ssBld = Invoke-NativeLogged -FilePath "cmake" -ArgumentList @("--build", $SmokeStaticDir) -LogFile $LaneLog
                    if ($ssBld.ExitCode -ne 0) { $laneOk = $false }
                }
                if ($laneOk) {
                    foreach ($exe in @("smoke_c11_default.exe", "smoke_cpp17_default.exe")) {
                        $ssRun = Invoke-NativeLogged -FilePath (Join-Path $SmokeStaticDir $exe) -ArgumentList @() -LogFile $LaneLog
                        if ($ssRun.ExitCode -ne 0) { $laneOk = $false }
                    }
                }
            }
        }
    } finally {
        $env:CC = $prevCC
        $env:CXX = $prevCXX
    }

    Write-LogLine "${LaneName}_OVERALL=$(if ($laneOk) { 'PASS' } else { 'FAIL' })" $SummaryLog
    return $laneOk
}

$msvcOk = $false
if (Get-Command "cl" -ErrorAction SilentlyContinue) {
    $msvcOk = Invoke-WinP10301Lane -LaneName "msvc" -DepToolchain "win-msvc" -CompilerC "cl" -CompilerCxx "cl"
} else {
    Write-LogLine "MSVC_SKIPPED=cl_not_found" $SummaryLog
}

$clangOk = $false
if (Get-Command "clang" -ErrorAction SilentlyContinue) {
    $clangOk = Invoke-WinP10301Lane -LaneName "clang" -DepToolchain "win-clang" -CompilerC "clang" -CompilerCxx "clang++"
} else {
    Write-LogLine "CLANG_SKIPPED=clang_not_found" $SummaryLog
}

$crossOk = $true
if ($msvcOk -and $clangOk) {
    Write-LogLine "`n--- 6. Negative Check: Cross-Toolchain Prefix Rejection (msvc pointed at win-clang staged) ---" $SummaryLog
    $clangPrefix = Join-Path $Root "third_party\staged\win-clang"
    $negCross = Invoke-ExpectedCMakeFailure -CMakeArgs @(
        "-S", $Root, "-B", (Join-Path $WorkDir "neg_cross"), "-G", "Ninja",
        "-DCMAKE_C_COMPILER:FILEPATH=$((Get-Command cl).Source)",
        "-DARCX_DEPENDENCY_MODE=PORTABLE",
        "-DARCX_ENABLE_LIBARCHIVE=ON",
        "-DARCX_ARCHIVE_PREFIX=$clangPrefix"
    ) -ExpectedPattern 'cross-contamination' -WorkTempDir (Join-Path $WorkDir "neg_cross_tmp") -LogFile $SummaryLog
    if (-not $negCross.Matched) {
        Write-LogLine "WIN_CROSS_TOOLCHAIN_REJECT=FAIL" $SummaryLog
        $crossOk = $false
    } else {
        Write-LogLine "WIN_CROSS_TOOLCHAIN_REJECT=PASS (rc=$($negCross.ExitCode))" $SummaryLog
    }
}

if (-not $msvcOk -or -not $clangOk -or -not $crossOk) {
    exit 1
}

Write-LogLine "`n--- 7. Negative Check: Extracted Source Tree Integrity Tamper Detection (R1-04) ---" $SummaryLog
$tamperSrcDir = Join-Path $WorkDir "tamper_src_test"
New-Item -ItemType Directory -Force -Path $tamperSrcDir | Out-Null
$prevSrcEnv = $env:ARCX_DEPS_SRC_DIR
$env:ARCX_DEPS_SRC_DIR = $tamperSrcDir
[bool]$srcTamperOk = $true
try {
    $initRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
        "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_archive_deps.ps1"),
        "-Mode", "offline", "-SkipBuild"
    ) -LogFile $SummaryLog
    if ($initRes.ExitCode -ne 0) { $srcTamperOk = $false }

    if ($srcTamperOk) {
        $nonMarkerFile = Join-Path $tamperSrcDir "libarchive-3.8.11\libarchive\archive_read.c"
        Add-Content -Path $nonMarkerFile -Value "`n/* TAMPER */" -Encoding ASCII
        $failRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
            "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_archive_deps.ps1"),
            "-Mode", "offline", "-SkipBuild", "-FailOnSrcMismatch"
        ) -LogFile $SummaryLog
        if ($failRes.ExitCode -eq 0 -or ($failRes.Combined -notmatch 'SOURCE_INTEGRITY_MISMATCH') -or ($failRes.Combined -notmatch 'modified file: libarchive/archive_read\.c')) {
            Write-LogLine "WIN_SRC_TAMPER_REJECT=FAIL" $SummaryLog
            $srcTamperOk = $false
        } else {
            Write-LogLine "WIN_SRC_TAMPER_REJECT=PASS (rc=$($failRes.ExitCode))" $SummaryLog
        }
    }

    if ($srcTamperOk) {
        $recRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
            "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_archive_deps.ps1"),
            "-Mode", "offline", "-SkipBuild"
        ) -LogFile $SummaryLog
        if ($recRes.ExitCode -ne 0 -or ($recRes.Combined -notmatch 'SOURCE_EXTRACTED_AND_HASHED')) {
            Write-LogLine "WIN_SRC_TAMPER_REEXTRACT=FAIL" $SummaryLog
            $srcTamperOk = $false
        } else {
            Write-LogLine "WIN_SRC_TAMPER_REEXTRACT=PASS" $SummaryLog
        }
    }

    if ($srcTamperOk) {
        $reverifyRes = Invoke-NativeLogged -FilePath "powershell" -ArgumentList @(
            "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\prepare_archive_deps.ps1"),
            "-Mode", "offline", "-SkipBuild", "-FailOnSrcMismatch"
        ) -LogFile $SummaryLog
        if ($reverifyRes.ExitCode -ne 0 -or ($reverifyRes.Combined -notmatch 'SRC_MANIFEST_VERIFIED')) {
            Write-LogLine "WIN_SRC_MANIFEST_REVERIFY=FAIL" $SummaryLog
            $srcTamperOk = $false
        } else {
            Write-LogLine "WIN_SRC_MANIFEST_REVERIFY=PASS" $SummaryLog
        }
    }
} finally {
    if ($null -eq $prevSrcEnv -or [string]::IsNullOrWhiteSpace($prevSrcEnv)) {
        Remove-Item Env:ARCX_DEPS_SRC_DIR -ErrorAction SilentlyContinue
    } else {
        $env:ARCX_DEPS_SRC_DIR = $prevSrcEnv
    }
}

if (-not $srcTamperOk) {
    exit 1
}

Write-LogLine "`n--- 4. Archive Dependency Download Regression Tests (R4-C3) ---" $SummaryLog
$depRegRes = Invoke-NativeLogged -FilePath $psHostCmd.Source -ArgumentList @(
    "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "scripts\test_prepare_archive_deps.ps1")
) -LogFile $SummaryLog
if ($depRegRes.ExitCode -ne 0 -or ($depRegRes.Combined -notmatch 'PS_CONTRACT_TESTS=PASS \(7/7 cases\)') -or ($depRegRes.Combined -notmatch 'DEP_REGRESSION_PASS=9/9') -or ($depRegRes.Combined -notmatch 'WINDOWS_DEP_REGRESSION_PASS=9/9')) {
    Write-LogLine "WIN_ARCHIVE_DEP_DOWNLOAD_REGRESSION=FAIL" $SummaryLog
    exit 1
}
Write-LogLine "WIN_ARCHIVE_DEP_DOWNLOAD_REGRESSION=PASS" $SummaryLog
exit 0
