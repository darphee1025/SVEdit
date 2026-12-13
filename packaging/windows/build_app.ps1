param([ValidatePattern('^[a-zA-Z0-9._-]+$')][string]$Version='dev',
      [int]$Jobs=4, [string]$Build='build-win', [string]$Output='dist')
$ErrorActionPreference='Stop'
Set-Location "$PSScriptRoot/../.."
cmake -S . -B $Build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSVEDIT_BUILD_TESTS=OFF -DSVEDIT_QT_MAJOR=6 "-DSVEDIT_VERSION_OVERRIDE=$Version"
if ($LASTEXITCODE) { throw 'CMake configuration failed' }
cmake --build $Build --target svedit -j $Jobs
if ($LASTEXITCODE) { throw 'Compilation failed' }
$stage = Join-Path $env:TEMP ("svedit-stage-" + [guid]::NewGuid())
$app = "$stage/SVEdit"
New-Item -Type Directory -Path $app | Out-Null
try {
    Copy-Item "$Build/bin/SVEdit.exe" $app
    strip --strip-unneeded "$app/SVEdit.exe"
    if ($LASTEXITCODE) { throw 'strip failed' }
    windeployqt --release --no-translations --no-opengl-sw --compiler-runtime "$app/SVEdit.exe"
    if ($LASTEXITCODE) { throw 'windeployqt failed' }
    foreach ($lib in 'libgcc_s_seh-1.dll','libstdc++-6.dll','libwinpthread-1.dll') {
        Copy-Item (Join-Path (Split-Path (Get-Command g++.exe).Source) $lib) $app -Force
    }
    New-Item -Type Directory "$app/resources" | Out-Null
    foreach ($item in 'fonts','data','elk','icons','licenses','changelog.txt') {
        Copy-Item "resources/$item" "$app/resources" -Recurse
    }
    Copy-Item "$Build/resources/usage-guide.html" "$app/resources"
    Copy-Item "$Build/bin/pdfium.dll" $app
    Copy-Item "$Build/resources/data/pinyin_full.index" "$app/resources/data"
    foreach ($name in 'lexilla','scintilla') {
        Copy-Item "third_party/$name/License.txt" "$app/resources/licenses/$name.txt"
    }
    $zip = "$stage/SVEdit-Windows-x64-$Version.zip"
    Compress-Archive -Path $app -DestinationPath $zip
    & "$PSScriptRoot/verify_bundle.ps1" $zip
    New-Item -Type Directory -Force $Output | Out-Null
    $hash = (Get-FileHash $zip).Hash.ToLower()
    [IO.File]::WriteAllText("$zip.sha256", "$hash  $(Split-Path $zip -Leaf)`n", [Text.Encoding]::ASCII)
    Copy-Item $zip,"$zip.sha256" $Output
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
