param([Parameter(Mandatory)][string]$Zip)
$ErrorActionPreference='Stop'
$dir = Join-Path $env:TEMP ("SVEdit " + [char]0x4e2d + [char]0x6587 + ' ' + [guid]::NewGuid())
$old = @{}
try {
    Expand-Archive -LiteralPath $Zip -DestinationPath $dir
    $app = "$dir/SVEdit"
    foreach ($file in 'SVEdit.exe','pdfium.dll','platforms/qwindows.dll','resources/usage-guide.html','resources/data/pinyin_full.index','resources/elk/elk.bundled.js') {
        if (!(Test-Path "$app/$file")) { throw "Missing $file" }
    }
    if (Test-Path "$app/data") { throw 'User state found in archive' }
    foreach ($name in 'PATH','QT_PLUGIN_PATH','QT_QPA_PLATFORM_PLUGIN_PATH','QT_QPA_PLATFORM','SVEDIT_STATE_DIR','SVEDIT_RESOURCE_DIR','SVEDIT_FONT_DIR','SVEDIT_EXIT_AFTER_MS','SVEDIT_SNAPSHOT') {
        $old[$name] = [Environment]::GetEnvironmentVariable($name)
        [Environment]::SetEnvironmentVariable($name,$null)
    }
    $env:PATH="$env:SystemRoot\System32;$env:SystemRoot"
    $env:SVEDIT_EXIT_AFTER_MS='3500'
    $env:SVEDIT_SNAPSHOT="$dir/window.png"
    'module demo; endmodule' | Set-Content "$dir/demo.sv" -Encoding ASCII
    $p = Start-Process "$app/SVEdit.exe" -WorkingDirectory $dir -ArgumentList 'demo.sv' -PassThru
    if (!$p.WaitForExit(60000)) { $p.Kill(); throw 'Launch timed out' }
    if ($p.ExitCode -ne 0) { throw "Exit $($p.ExitCode)" }
    if (!(Test-Path "$app/data/recovery") -or !(Test-Path "$dir/window.png")) { throw 'Missing state or screenshot' }
    if ($env:SVEDIT_VERIFY_REPORT) {
        Copy-Item "$dir/window.png" "$env:SVEDIT_VERIFY_REPORT/window.png"
        Get-ChildItem "$app/data" -Recurse -Name | Set-Content "$env:SVEDIT_VERIFY_REPORT/state.txt"
    }
    Write-Host 'Windows portable smoke test passed'
} finally {
    foreach ($key in $old.Keys) { [Environment]::SetEnvironmentVariable($key,$old[$key]) }
    # Windows can hold image mappings briefly after process exit.
    for ($i = 0; $i -lt 8 -and (Test-Path $dir); $i++) {
        Start-Sleep -Milliseconds 500
        try { Remove-Item -LiteralPath $dir -Recurse -Force }
        catch { if ($i -eq 7) { Write-Warning "Temporary files remain in $dir" } }
    }
}
