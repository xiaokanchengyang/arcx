param(
    [Parameter(Mandatory = $true)]
    [string]$DllPath
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $DllPath)) {
    throw "DLL not found for PE export audit: $DllPath"
}

$expected = @(
    "arcx_abi_is_frozen",
    "arcx_get_version_info",
    "arcx_version_numbers",
    "arcx_version_string"
)

$actual = New-Object System.Collections.Generic.List[string]
$rawLines = @()

if (Get-Command "llvm-readobj" -ErrorAction SilentlyContinue) {
    Write-Host "=== PE Export Whitelist Audit via llvm-readobj ($DllPath) ==="
    $rawLines = & llvm-readobj --coff-exports $DllPath 2>&1
    if ($LASTEXITCODE -ne 0) {
        $rawLines | Write-Host
        throw "llvm-readobj failed with exit code $LASTEXITCODE"
    }
    foreach ($line in $rawLines) {
        $text = "$line"
        Write-Host $text
        if ($text -match '^\s*Name:\s*(\S+)\s*$') {
            $actual.Add($Matches[1])
        }
    }
} elseif (Get-Command "dumpbin" -ErrorAction SilentlyContinue) {
    Write-Host "=== PE Export Whitelist Audit via dumpbin ($DllPath) ==="
    $rawLines = & dumpbin /EXPORTS $DllPath 2>&1
    if ($LASTEXITCODE -ne 0) {
        $rawLines | Write-Host
        throw "dumpbin failed with exit code $LASTEXITCODE"
    }
    foreach ($line in $rawLines) {
        $text = "$line"
        Write-Host $text
        if ($text -match '^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?:=.*)?$') {
            $actual.Add($Matches[1])
        }
    }
} else {
    throw "Neither llvm-readobj nor dumpbin was found in PATH."
}

$sortedActual = @($actual | Sort-Object -Unique)
if (($rawLines -join "`n") -match 'arcx_internal_build_marker' -or ($sortedActual -contains 'arcx_internal_build_marker')) {
    throw "FAIL: internal hidden symbol 'arcx_internal_build_marker' leaked into PE exports of $DllPath"
}

$diff = Compare-Object -ReferenceObject $expected -DifferenceObject $sortedActual
if ($diff -or $sortedActual.Count -ne 4 -or $actual.Count -ne 4) {
    Write-Host "Expected exact 4 exports: $($expected -join ', ')"
    Write-Host "Actual exports ($($actual.Count) entries, $($sortedActual.Count) unique): $($sortedActual -join ', ')"
    throw "FAIL: PE export table for $DllPath does not strictly match the 4-symbol whitelist."
}

Write-Host "PE_EXPORT_WHITELIST=PASS ($($sortedActual.Count)/4 exact symbols: $($sortedActual -join ', '))"
