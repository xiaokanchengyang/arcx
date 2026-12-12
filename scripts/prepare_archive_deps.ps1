param(
    [ValidateSet("offline", "download")]
    [string]$Mode = "offline",
    [ValidateSet("win-msvc", "win-clang")]
    [string]$Toolchain = "win-msvc",
    [ValidateSet("Release", "Debug", "RelWithDebInfo")]
    [string]$BuildType = "Release",
    [ValidateSet("ON", "OFF")]
    [string]$EnableBZip2 = "ON",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$CacheDir = if ($env:ARCX_DEPS_CACHE_DIR) { $env:ARCX_DEPS_CACHE_DIR } else { Join-Path $Root "third_party\cache" }
$SrcBase = if ($env:ARCX_DEPS_SRC_DIR) { $env:ARCX_DEPS_SRC_DIR } else { Join-Path $Root "third_party\src" }
$BuildBase = if ($env:ARCX_DEPS_BUILD_DIR) { $env:ARCX_DEPS_BUILD_DIR } else { Join-Path $Root "third_party\build" }
$LicenseDir = Join-Path $Root "third_party\licenses"
$BZip2CMake = Join-Path $Root "scripts\cmake\bzip2_1.0.8_CMakeLists.txt"

$StagedPrefix = if ($env:ARCX_ARCHIVE_STAGED_PREFIX) { $env:ARCX_ARCHIVE_STAGED_PREFIX } else { Join-Path $Root "third_party\staged\$Toolchain" }
$ToolBuildDir = Join-Path $BuildBase $Toolchain
$LogDir = if ($env:ARCX_DEPS_LOG_DIR) { $env:ARCX_DEPS_LOG_DIR } else { Join-Path $ToolBuildDir "logs" }

foreach ($d in @($CacheDir, $SrcBase, $ToolBuildDir, $StagedPrefix, $LicenseDir, $LogDir)) {
    New-Item -ItemType Directory -Path $d -Force | Out-Null
}

function Get-FileHashLower {
    param([string]$Path, [string]$Algorithm)
    return (Get-FileHash -Path $Path -Algorithm $Algorithm).Hash.ToLowerInvariant()
}

function Invoke-FetchAndVerify {
    param(
        [string]$Name,
        [string]$Version,
        [string]$FileName,
        [string]$Url,
        [string]$Algo,
        [string]$ExpectedHash,
        [string]$CustomTarball,
        [string]$SubDir,
        [string]$CheckRel
    )

    $TargetTar = Join-Path $CacheDir $FileName

    if (-not [string]::IsNullOrWhiteSpace($CustomTarball)) {
        if (-not (Test-Path $CustomTarball)) {
            throw "[$Name] Provided tarball does not exist: $CustomTarball"
        }
        $Got = Get-FileHashLower -Path $CustomTarball -Algorithm $Algo
        if ($Got -ne $ExpectedHash) {
            throw "[$Name] Hash mismatch for user-supplied tarball '$CustomTarball' ($Algo=$Got, expected=$ExpectedHash). Refusing to overwrite or proceed."
        }
        Copy-Item -Path $CustomTarball -Destination $TargetTar -Force
    } elseif (Test-Path $TargetTar) {
        $Got = Get-FileHashLower -Path $TargetTar -Algorithm $Algo
        if ($Got -ne $ExpectedHash) {
            throw "[$Name] Hash mismatch for existing cached tarball '$TargetTar' ($Algo=$Got, expected=$ExpectedHash). Refusing to overwrite corrupted file."
        }
    } else {
        if ($Mode -ne "download") {
            throw "[$Name] Missing '$TargetTar' in offline mode. Re-run with -Mode download or pre-populate cache."
        }
        $TmpDl = "$TargetTar.tmp.$([System.Guid]::NewGuid().ToString('N'))"
        try {
            Write-Host "Downloading $Name $Version from $Url ..."
            $ProgressPreference = "SilentlyContinue"
            Invoke-WebRequest -Uri $Url -OutFile $TmpDl -UseBasicParsing
            $Got = Get-FileHashLower -Path $TmpDl -Algorithm $Algo
            if ($Got -ne $ExpectedHash) {
                throw "[$Name] Downloaded archive FAILED $Algo verification (got=$Got, expected=$ExpectedHash). Aborted before extraction."
            }
            Move-Item -Path $TmpDl -Destination $TargetTar -Force
        } finally {
            Remove-Item -Path $TmpDl -Force -ErrorAction SilentlyContinue
        }
    }

    Write-Output "DEP_VERIFIED name=$Name version=$Version url=$Url algo=$Algo hash=$ExpectedHash cache=$TargetTar"

    $OutDir = Join-Path $SrcBase $SubDir
    $StampFile = Join-Path $OutDir ".arcx_src_hash"
    $CheckFile = Join-Path $OutDir $CheckRel
    if ((Test-Path $StampFile) -and (Test-Path $CheckFile)) {
        $Existing = (Get-Content -Path $StampFile -Raw).Trim()
        if ($Existing -eq "$($Algo.ToLowerInvariant()):$ExpectedHash") {
            return
        }
    }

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
}

$Deps = @(
    @{ Name="zlib";       Ver="1.4";    File="zlib-1.4.tar.xz";          Url="https://zlib.net/zlib-1.4.tar.xz";                                                      Algo="SHA256"; Hash="4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c"; Env="ARCX_ZLIB_TARBALL";       Sub="zlib-1.4";          Chk="zlib.h" },
    @{ Name="zstd";       Ver="1.5.7";  File="zstd-1.5.7.tar.gz";        Url="https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz";            Algo="SHA256"; Hash="eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"; Env="ARCX_ZSTD_TARBALL";       Sub="zstd-1.5.7";        Chk="lib\zstd.h" },
    @{ Name="xz";         Ver="5.8.5";  File="xz-5.8.5.tar.xz";          Url="https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.xz";        Algo="SHA256"; Hash="753b33d20371fc0765e202763ef7771000b255fcb0b73951cf8c2baa86be47d2"; Env="ARCX_XZ_TARBALL";         Sub="xz-5.8.5";          Chk="src\liblzma\api\lzma.h" },
    @{ Name="lz4";        Ver="1.10.0"; File="lz4-1.10.0.tar.gz";        Url="https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz";               Algo="SHA256"; Hash="537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b"; Env="ARCX_LZ4_TARBALL";        Sub="lz4-1.10.0";        Chk="lib\lz4.h" },
    @{ Name="bzip2";      Ver="1.0.8";  File="bzip2-1.0.8.tar.gz";       Url="https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz";                                   Algo="SHA512"; Hash="083f5e675d73f3233c7930ebe20425a533feedeaaa9d8cc86831312a6581cefbe6ed0d08d2fa89be81082f2a5abdabca8b3c080bf97218a1bd59dc118a30b9f3"; Env="ARCX_BZIP2_TARBALL";      Sub="bzip2-1.0.8";       Chk="bzlib.h" },
    @{ Name="libarchive"; Ver="3.8.11"; File="libarchive-3.8.11.tar.xz"; Url="https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz"; Algo="SHA256"; Hash="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"; Env="ARCX_LIBARCHIVE_TARBALL"; Sub="libarchive-3.8.11"; Chk="libarchive\archive.h" }
)

foreach ($d in $Deps) {
    if ($d.Name -eq "bzip2" -and $EnableBZip2 -ne "ON") { continue }
    $custom = [System.Environment]::GetEnvironmentVariable($d.Env)
    Invoke-FetchAndVerify -Name $d.Name -Version $d.Ver -FileName $d.File -Url $d.Url -Algo $d.Algo -ExpectedHash $d.Hash -CustomTarball $custom -SubDir $d.Sub -CheckRel $d.Chk
}

Copy-Item (Join-Path $SrcBase "zlib-1.4\LICENSE") (Join-Path $LicenseDir "zlib-1.4-LICENSE") -Force
Copy-Item (Join-Path $SrcBase "zstd-1.5.7\LICENSE") (Join-Path $LicenseDir "zstd-1.5.7-LICENSE") -Force
Copy-Item (Join-Path $SrcBase "xz-5.8.5\COPYING") (Join-Path $LicenseDir "xz-5.8.5-COPYING") -Force
if (Test-Path (Join-Path $SrcBase "xz-5.8.5\COPYING.0BSD")) {
    Copy-Item (Join-Path $SrcBase "xz-5.8.5\COPYING.0BSD") (Join-Path $LicenseDir "xz-5.8.5-COPYING.0BSD") -Force
}
Copy-Item (Join-Path $SrcBase "lz4-1.10.0\lib\LICENSE") (Join-Path $LicenseDir "lz4-1.10.0-LICENSE") -Force
if ($EnableBZip2 -eq "ON") {
    Copy-Item (Join-Path $SrcBase "bzip2-1.0.8\LICENSE") (Join-Path $LicenseDir "bzip2-1.0.8-LICENSE") -Force
}
Copy-Item (Join-Path $SrcBase "libarchive-3.8.11\COPYING") (Join-Path $LicenseDir "libarchive-3.8.11-COPYING") -Force

if ($SkipBuild) {
    Write-Output "SKIP_BUILD=1; sources and licenses verified."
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
$CCNorm = $CCPath.Replace('\', '/')
$CXXNorm = $CXXPath.Replace('\', '/')
$PrefixNorm = $StagedPrefix.Replace('\', '/')

Write-Output "BUILDING_TOOLCHAIN=$Toolchain CC=$CCPath ($CcVerStr) BUILD_TYPE=$BuildType STAGED_PREFIX=$StagedPrefix"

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
    $NinjaNorm = ((Get-Command "ninja" -ErrorAction Stop).Source).Replace('\', '/')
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

# Resolve actual installed static .lib filenames explicitly (never guess without filesystem verification)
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

$ProvObj = [ordered]@{
    toolchain = $Toolchain
    compiler = $CCNorm
    compiler_version = $CcVerStr
    build_type = $BuildType
    enable_bzip2 = ($EnableBZip2 -eq "ON")
    libarchive_version = "3.8.11"
    libarchive_version_number = 3008011
    libs = [ordered]@{
        libarchive = $LaRel
        zlib = $ZlibRel
        zstd = $ZstdRel
        lzma = $LzmaRel
        lz4 = $Lz4Rel
        bzip2 = $Bz2Rel
    }
    artifact_sha256 = $ArtifactHashes
}
($ProvObj | ConvertTo-Json -Depth 5) | Set-Content -Path (Join-Path $StagedPrefix ".arcx_deps_provenance.json") -Encoding UTF8

Write-Output "STAGED_MANIFEST_OK prefix=$StagedPrefix libarchive=$LaRel zlib=$ZlibRel zstd=$ZstdRel lzma=$LzmaRel lz4=$Lz4Rel bzip2=$Bz2Rel"
