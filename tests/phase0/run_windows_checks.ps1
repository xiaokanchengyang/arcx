$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root

$LogDir = Join-Path $Root "win_logs"
$BuildDir = Join-Path $Root "win_build"
New-Item -ItemType Directory -Force -Path $LogDir, $BuildDir | Out-Null

$SummaryLog = Join-Path $LogDir "win_env_and_summary.log"
"=== ARCX Windows Phase 0 Execution ===" | Tee-Object -FilePath $SummaryLog
"WorkingDir: $Root" | Tee-Object -FilePath $SummaryLog -Append
"OS: $([System.Environment]::OSVersion.VersionString)" | Tee-Object -FilePath $SummaryLog -Append

foreach ($tool in @("clang", "clang-cl", "lld-link", "cl", "cmake", "ninja", "llvm-nm", "llvm-readobj")) {
    $cmd = Get-Command $tool -ErrorAction SilentlyContinue
    if ($cmd) {
        "FOUND $tool -> $($cmd.Source)" | Tee-Object -FilePath $SummaryLog -Append
    } else {
        "MISSING $tool" | Tee-Object -FilePath $SummaryLog -Append
    }
}

$ClangCmd = Get-Command "clang" -ErrorAction SilentlyContinue
if (-not $ClangCmd) {
    Write-Error "clang.exe not found in PATH on Windows."
    exit 1
}

"`n=== clang --version & target ===" | Tee-Object -FilePath $SummaryLog -Append
& clang --version 2>&1 | Tee-Object -FilePath $SummaryLog -Append
$TargetTriple = (& clang -dumpmachine 2>&1).Trim()
"TargetTriple: $TargetTriple" | Tee-Object -FilePath $SummaryLog -Append
$IsMsvcTarget = ($TargetTriple -match "msvc")

$ErrorActionPreference = "Continue"

# Build & Run P0-09
$P09Log = Join-Path $LogDir "p0_09_windows_safety.log"
$P09Exe = Join-Path $BuildDir "p0_09_windows_safety.exe"
$P09Src = Join-Path $Root "p0_09_windows_safety\src\main.c"

"=== Building P0-09 (clang -std=c11) ===" | Tee-Object -FilePath $P09Log
& clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS $P09Src -lkernel32 -o $P09Exe 2>&1 | Tee-Object -FilePath $P09Log -Append
$p09BuildRc = $LASTEXITCODE
"P09_BUILD_RC=$p09BuildRc" | Tee-Object -FilePath $SummaryLog -Append

if ($p09BuildRc -eq 0 -and (Test-Path $P09Exe)) {
    "`n=== Running P0-09 on NTFS ===" | Tee-Object -FilePath $P09Log -Append
    & $P09Exe 2>&1 | Tee-Object -FilePath $P09Log -Append
    "P09_RUN_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
}

if (Get-Command "cl" -ErrorAction SilentlyContinue) {
    $P09ClLog = Join-Path $LogDir "p0_09_cl.log"
    $P09ClExe = Join-Path $BuildDir "p0_09_cl.exe"
    $P09ClObj = Join-Path $BuildDir "p0_09_cl.obj"
    "=== Building P0-09 (MSVC cl /std:c11 /W4 /WX) ===" | Tee-Object -FilePath $P09ClLog
    & cl /nologo /std:c11 /W4 /WX /D_CRT_SECURE_NO_WARNINGS $P09Src kernel32.lib "/Fo:$P09ClObj" "/Fe:$P09ClExe" 2>&1 | Tee-Object -FilePath $P09ClLog -Append
    $p09ClBuildRc = $LASTEXITCODE
    "P09_CL_BUILD_RC=$p09ClBuildRc" | Tee-Object -FilePath $SummaryLog -Append
    if ($p09ClBuildRc -eq 0 -and (Test-Path $P09ClExe)) {
        "`n=== Running P0-09 (MSVC cl build) on NTFS ===" | Tee-Object -FilePath $P09ClLog -Append
        & $P09ClExe 2>&1 | Tee-Object -FilePath $P09ClLog -Append
        "P09_CL_RUN_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
    }
}

# Build & Run P0-11 Windows DLL + C11/C++17 consumers
$P11Dir = Join-Path $Root "p0_11_abi_prototype"
if ((Test-Path $P11Dir) -and $p09BuildRc -eq 0) {
    $P11Log = Join-Path $LogDir "p0_11_windows_dll.log"
    $Inc = Join-Path $P11Dir "include"
    $DllC = Join-Path $P11Dir "src\arcx_proto.c"
    $DllCpp = Join-Path $P11Dir "src\arcx_proto_cpp_impl.cpp"
    $ConC = Join-Path $P11Dir "tests\consumer_c11.c"
    $ConCpp = Join-Path $P11Dir "tests\consumer_cpp17.cpp"

    "=== Building P0-11 Windows DLL & Consumers (clang / clang++) ===" | Tee-Object -FilePath $P11Log
    Push-Location $BuildDir

    $ImplibC = if ($IsMsvcTarget) { "-Wl,/IMPLIB:arcx_proto.lib" } else { "-Wl,--out-implib,arcx_proto.lib" }
    $ImplibCpp = if ($IsMsvcTarget) { "-Wl,/IMPLIB:arcx_proto_cpp.lib" } else { "-Wl,--out-implib,arcx_proto_cpp.lib" }

    & clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS -DARCX_PROTO_BUILDING_DLL -I"$Inc" -shared "$DllC" $ImplibC -o arcx_proto.dll 2>&1 | Tee-Object -FilePath $P11Log -Append
    "P11_DLL_C_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append

    & clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS -I"$Inc" "$ConC" arcx_proto.lib -o consumer_c11_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
    "P11_CON_C_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append

    & clang++ -std=c++17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS -I"$Inc" "$ConCpp" arcx_proto.lib -o consumer_cpp17_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
    "P11_CON_CPP_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append

    & clang++ -std=c++17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS -DARCX_PROTO_BUILDING_DLL -I"$Inc" -shared "$DllCpp" $ImplibCpp -o arcx_proto_cpp.dll 2>&1 | Tee-Object -FilePath $P11Log -Append
    "P11_DLL_CPP_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append

    & clang -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror -D_CRT_SECURE_NO_WARNINGS -I"$Inc" "$ConC" arcx_proto_cpp.lib -o consumer_c11_calls_cpp17_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
    "P11_CON_C_CALLS_CPP_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append

    "`n=== Running P0-11 Windows DLL Consumers ===" | Tee-Object -FilePath $P11Log -Append
    if (Test-Path "consumer_c11_dll.exe") {
        .\consumer_c11_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
        "P11_RUN_C_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
    }
    if (Test-Path "consumer_cpp17_dll.exe") {
        .\consumer_cpp17_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
        "P11_RUN_CPP_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
    }
    if (Test-Path "consumer_c11_calls_cpp17_dll.exe") {
        .\consumer_c11_calls_cpp17_dll.exe 2>&1 | Tee-Object -FilePath $P11Log -Append
        "P11_RUN_C_CALLS_CPP_RC=$LASTEXITCODE" | Tee-Object -FilePath $SummaryLog -Append
    }

    if (Get-Command "llvm-readobj" -ErrorAction SilentlyContinue) {
        "`n=== PE Export Table Audit (llvm-readobj --coff-exports) ===" | Tee-Object -FilePath $P11Log -Append
        & llvm-readobj --coff-exports arcx_proto.dll 2>&1 | Tee-Object -FilePath $P11Log -Append
        & llvm-readobj --coff-exports arcx_proto_cpp.dll 2>&1 | Tee-Object -FilePath $P11Log -Append
    }
    Pop-Location
}
$ErrorActionPreference = "Stop"
Write-Host "Done. Check logs in $LogDir"
