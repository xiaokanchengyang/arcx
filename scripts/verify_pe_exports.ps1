param(
    [Parameter(Mandatory = $true)]
    [string]$DllPath
)

$ErrorActionPreference = "Stop"

try {
    if (-not (Test-Path $DllPath)) {
        throw "DLL not found for PE export audit: $DllPath"
    }

    $expected = @(
        "arcx_abi_is_frozen",
        "arcx_context_check_checkpoint",
        "arcx_context_create",
        "arcx_context_destroy",
        "arcx_context_get_limits",
        "arcx_context_is_cancelled",
        "arcx_context_monotonic_now_ns",
        "arcx_context_options_init",
        "arcx_context_request_cancel",
        "arcx_context_reset_cancel",
        "arcx_error_attach_cause",
        "arcx_error_category_name",
        "arcx_error_create",
        "arcx_error_free",
        "arcx_error_get_category",
        "arcx_error_get_cause",
        "arcx_error_get_code",
        "arcx_error_get_detail",
        "arcx_error_get_message",
        "arcx_error_get_os_code",
        "arcx_error_get_os_domain",
        "arcx_error_get_source",
        "arcx_error_get_stage",
        "arcx_get_version_info",
        "arcx_global_init",
        "arcx_os_error_domain_name",
        "arcx_resource_limits_init",
        "arcx_result_status_name",
        "arcx_version_numbers",
        "arcx_version_string"
    )

    $actual = New-Object System.Collections.Generic.List[string]
    $rawLines = @()

    if (Get-Command "llvm-readobj" -ErrorAction SilentlyContinue) {
        Write-Output "=== PE Export Whitelist Audit via llvm-readobj ($DllPath) ==="
        $rawLines = & llvm-readobj --coff-exports $DllPath 2>&1
        if ($LASTEXITCODE -ne 0) {
            $rawLines | ForEach-Object { Write-Output "$_" }
            throw "llvm-readobj failed with exit code $LASTEXITCODE"
        }
        foreach ($line in $rawLines) {
            $text = "$line"
            Write-Output $text
            if ($text -match '^\s*Name:\s*(\S+)\s*$') {
                $actual.Add($Matches[1])
            }
        }
    } elseif (Get-Command "dumpbin" -ErrorAction SilentlyContinue) {
        Write-Output "=== PE Export Whitelist Audit via dumpbin ($DllPath) ==="
        $rawLines = & dumpbin /EXPORTS $DllPath 2>&1
        if ($LASTEXITCODE -ne 0) {
            $rawLines | ForEach-Object { Write-Output "$_" }
            throw "dumpbin failed with exit code $LASTEXITCODE"
        }
        foreach ($line in $rawLines) {
            $text = "$line"
            Write-Output $text
            if ($text -match '^\s*\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?:=.*)?$') {
                $actual.Add($Matches[1])
            }
        }
    } else {
        throw "Neither llvm-readobj nor dumpbin was found in PATH."
    }

    $sortedActual = @($actual | Sort-Object -Unique)
    if (($rawLines -join "`n") -match 'arcx_internal_build_marker|utf8proc_|arcx_prepared_path|arcx_collision_|arcx_siphash|arcx_plat_|archive_|ZSTD_|lzma_|LZ4_|BZ2_|deflate|inflate' -or ($sortedActual -contains 'arcx_internal_build_marker')) {
        throw "FAIL: hidden internal or third-party symbol leaked into PE exports of $DllPath"
    }

    $expectedCount = $expected.Count
    $diff = Compare-Object -ReferenceObject $expected -DifferenceObject $sortedActual
    if ($diff -or $sortedActual.Count -ne $expectedCount -or $actual.Count -ne $expectedCount) {
        Write-Output "Expected exact $expectedCount exports: $($expected -join ', ')"
        Write-Output "Actual exports ($($actual.Count) entries, $($sortedActual.Count) unique): $($sortedActual -join ', ')"
        throw "FAIL: PE export table for $DllPath does not strictly match the $expectedCount-symbol whitelist."
    }

    Write-Output "PE_EXPORT_WHITELIST=PASS ($($sortedActual.Count)/$expectedCount exact symbols verified)"
    exit 0
} catch {
    Write-Output "PE_EXPORT_WHITELIST=FAIL ($($_.Exception.Message))"
    exit 1
}
