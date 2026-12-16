$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Targets = @(
    "scripts\prepare_archive_deps.ps1",
    "scripts\test_prepare_archive_deps.ps1",
    "scripts\prepare_utf8proc.ps1",
    "scripts\verify_p1_03_01_windows.ps1",
    "scripts\check_ps_parser.ps1"
)

$hasErrors = $false
foreach ($rel in $Targets) {
    $full = Join-Path $Root $rel
    if (-not (Test-Path $full)) {
        Write-Host ("PARSER_ERROR file={0} line=0 col=0 message=Missing file" -f $rel)
        $hasErrors = $true
        continue
    }
    $tokens = $null
    $errors = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile($full, [ref]$tokens, [ref]$errors)
    if ($null -ne $errors -and $errors.Count -gt 0) {
        $hasErrors = $true
        foreach ($err in $errors) {
            $loc = $err.Extent
            Write-Host ("PARSER_ERROR file={0} line={1} col={2} message={3}" -f $rel, $loc.StartLineNumber, $loc.StartColumnNumber, $err.Message)
        }
    } else {
        $leaf = Split-Path -Leaf $rel
        Write-Host "POWERSHELL_PARSE_PASS=$leaf"
    }
}

if ($hasErrors) {
    exit 1
}
exit 0
