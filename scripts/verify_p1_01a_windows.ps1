$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Test-Path (Join-Path $Root "CMakeLists.txt"))) {
    $Root = Split-Path -Parent $Root
}
Set-Location $Root

$LogDir = Join-Path $Root "win_logs"
$WorkDir = Join-Path $Root "win_build"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
if (Test-Path $WorkDir) {
    Remove-Item -Recurse -Force $WorkDir
}
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

$SummaryLog = Join-Path $LogDir "p1_01a_win_summary.log"
"=== ARCX P1-01A Windows CMake + Ninja Verification ===" | Tee-Object -FilePath $SummaryLog
"Root: $Root" | Tee-Object -FilePath $SummaryLog -Append
"OS: $([System.Environment]::OSVersion.VersionString)" | Tee-Object -FilePath $SummaryLog -Append

foreach ($t in @("cmake", "ninja", "cl", "clang", "clang++", "llvm-readobj", "dumpbin")) {
    $cmd = Get-Command $t -ErrorAction SilentlyContinue
    if ($cmd) {
        "FOUND $t -> $($cmd.Source)" | Tee-Object -FilePath $SummaryLog -Append
    } else {
        "MISSING $t" | Tee-Object -FilePath $SummaryLog -Append
    }
}

function Invoke-WinToolchainLane {
    param(
        [string]$LaneName,
        [string]$CompilerC,
        [string]$CompilerCxx
    )

    $LaneLog = Join-Path $LogDir "p1_01a_win_${LaneName}.log"
    $BuildDir = Join-Path $WorkDir "build_${LaneName}"
    $InstallDir = Join-Path $WorkDir "install_${LaneName}"
    $SmokeDefDir = Join-Path $WorkDir "smoke_${LaneName}_default"
    $SmokeStaticDir = Join-Path $WorkDir "smoke_${LaneName}_static"

    "=== P1-01A Windows Lane: $LaneName (CC=$CompilerC, CXX=$CompilerCxx) ===" | Tee-Object -FilePath $LaneLog

    $prevCC = $env:CC
    $prevCXX = $env:CXX
    $env:CC = $CompilerC
    $env:CXX = $CompilerCxx

    $laneOk = $true
    try {
        "`n--- 1. CMake Configure & Ninja Build (DLL + Static + CLI + Tests) ---" | Tee-Object -FilePath $LaneLog -Append
        & cmake -S $Root -B $BuildDir -G Ninja `
            -DCMAKE_BUILD_TYPE=Release `
            -DARCX_BUILD_SHARED=ON `
            -DARCX_BUILD_STATIC=ON `
            -DARCX_BUILD_CLI=ON `
            -DARCX_BUILD_TESTS=ON `
            -DARCX_WARNINGS_AS_ERRORS=ON 2>&1 | Tee-Object -FilePath $LaneLog -Append
        "${LaneName}_CONFIGURE_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
        if ($LASTEXITCODE -ne 0) { $laneOk = $false }

        if ($laneOk) {
            & cmake --build $BuildDir --verbose 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_BUILD_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            $hasDll = Test-Path (Join-Path $BuildDir "arcx.dll")
            $hasStatic = Test-Path (Join-Path $BuildDir "arcx_static.lib")
            "OUTPUT_CHECK: arcx.dll=$hasDll arcx_static.lib=$hasStatic" | Tee-Object -FilePath $LaneLog -Append
            if (-not $hasDll -or -not $hasStatic) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 2. CTest ---" | Tee-Object -FilePath $LaneLog -Append
            & ctest --test-dir $BuildDir --output-on-failure 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_CTEST_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 3. PE Export Table Audit (llvm-readobj / dumpbin) ---" | Tee-Object -FilePath $LaneLog -Append
            $dllPath = Join-Path $BuildDir "arcx.dll"
            if (Get-Command "llvm-readobj" -ErrorAction SilentlyContinue) {
                $expOut = & llvm-readobj --coff-exports $dllPath 2>&1
            } else {
                $expOut = & dumpbin /EXPORTS $dllPath 2>&1
            }
            $expOut | Tee-Object -FilePath $LaneLog -Append
            $expText = $expOut -join "`n"
            $hasLeak = $expText -match "arcx_internal_build_marker"
            $hasFour = ($expText -match "arcx_get_version_info") -and ($expText -match "arcx_version_string") -and ($expText -match "arcx_version_numbers") -and ($expText -match "arcx_abi_is_frozen")
            "EXPORT_AUDIT: has_4_symbols=$hasFour internal_leak=$hasLeak" | Tee-Object -FilePath $LaneLog -Append
            if ($hasLeak -or -not $hasFour) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 4. cmake --install ---" | Tee-Object -FilePath $LaneLog -Append
            & cmake --install $BuildDir --prefix $InstallDir 2>&1 | Tee-Object -FilePath $LaneLog -Append
            "${LaneName}_INSTALL_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
        }

        if ($laneOk) {
            "`n--- 5. Standalone Consumer Smoke (find_package Default + Shared + Static) ---" | Tee-Object -FilePath $LaneLog -Append
            & cmake -S (Join-Path $Root "tests\consumer_smoke") -B $SmokeDefDir -G Ninja -DCMAKE_PREFIX_PATH="$InstallDir" 2>&1 | Tee-Object -FilePath $LaneLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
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
        }

        if ($laneOk) {
            "`n--- 6. Standalone Consumer Smoke (-DARCX_USE_STATIC_LIBS=ON -> arcx::libarcx) ---" | Tee-Object -FilePath $LaneLog -Append
            & cmake -S (Join-Path $Root "tests\consumer_smoke") -B $SmokeStaticDir -G Ninja -DCMAKE_PREFIX_PATH="$InstallDir" -DARCX_USE_STATIC_LIBS=ON 2>&1 | Tee-Object -FilePath $LaneLog -Append
            if ($LASTEXITCODE -ne 0) { $laneOk = $false }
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

    "${LaneName}_OVERALL=$(if ($laneOk) { 'PASS' } else { 'FAIL' })" | Tee-Object -FilePath $SummaryLog -Append
    return $laneOk
}

$ErrorActionPreference = "Continue"
$okMsvc = $false
$okClang = $false

if (Get-Command "cl" -ErrorAction SilentlyContinue) {
    $okMsvc = Invoke-WinToolchainLane -LaneName "msvc" -CompilerC "cl" -CompilerCxx "cl"
} else {
    "MSVC_SKIPPED=cl_not_found" | Tee-Object -FilePath $SummaryLog -Append
}

if ((Get-Command "clang" -ErrorAction SilentlyContinue) -and (Get-Command "clang++" -ErrorAction SilentlyContinue)) {
    $okClang = Invoke-WinToolchainLane -LaneName "clang" -CompilerC "clang" -CompilerCxx "clang++"
} else {
    "CLANG_SKIPPED=clang_not_found" | Tee-Object -FilePath $SummaryLog -Append
}

$ErrorActionPreference = "Stop"
Write-Host "Done. Check logs under $LogDir"
if (-not $okMsvc -or -not $okClang) {
    exit 1
}
exit 0
