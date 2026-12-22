<#
Builds the Faider-next installer: build\package\installer\Faider-next-<version>-Setup.exe.

  powershell -ExecutionPolicy Bypass -File tools\build-installer.ps1 [-WithAsio]

It builds Release in its own folder (build\package), checks what it's about to pack, lays the files
out (build\package\stage) and runs Inno Setup 6 (installer\Faider.iss) on them. It installs
nothing and runs nothing it built.

ASIO is left out unless -WithAsio is given. The Steinberg ASIO SDK in third_party is under
Steinberg's own licence agreement, not the AGPL, so whether a build with it compiled in may be
given to others is a decision for whoever publishes it. This script doesn't make that decision, but
it names that installer Faider-next-<version>-Setup-ASIO-private.exe, so it never takes the place of
the one to publish.
#>
param([switch]$WithAsio)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root 'build\package'

# The version: CMakeLists.txt's project(), the only place it's written.
$m = Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'project\(Faider VERSION ([0-9]+\.[0-9]+\.[0-9]+)'
if (-not $m) { throw 'No version in CMakeLists.txt' }
$version = $m.Matches[0].Groups[1].Value

# The tools: CMake (on PATH, or Visual Studio's), Inno Setup 6 (for everyone, or for this user).
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $cmake = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio", "$env:ProgramFiles\Microsoft Visual Studio" -Recurse -Filter cmake.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match 'CMake\\bin\\cmake.exe$' } | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $cmake) { throw 'CMake not found' }
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 (ISCC.exe) not found' }

Write-Host "Faider-next $version, ASIO $(if ($WithAsio) { 'in' } else { 'left out' })"
& $cmake -S $root -B $build "-DFAIDER_WITH_ASIO=$(if ($WithAsio) { 'ON' } else { 'OFF' })" -DFAIDER_WARNINGS_AS_ERRORS=ON | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
& $cmake --build $build --config Release --target FaiderConsole faider-scan faider-boost faider_clap faider_vst3 faider_lv2
if ($LASTEXITCODE -ne 0) { throw 'The build failed' }

$console = Join-Path $build 'FaiderConsole_artefacts\Release\Faider Console.exe'
$files = @{
    app = @($console, (Join-Path $build 'Release\faider-scan.exe'), (Join-Path $build 'Release\faider-boost.exe'), (Join-Path $build '_deps\openvr-2.18.4\bin\win64\openvr_api.dll'))
    clap = Join-Path $build 'Release\Faider.clap'
    vst3 = Join-Path $build 'vst3\Release\Faider.vst3'
    lv2 = Join-Path $build 'lv2\Release\Faider.lv2'
}
foreach ($f in @($files.app) + $files.clap, $files.vst3, $files.lv2) { if (-not (Test-Path $f)) { throw "Missing: $f" } }

# Checks before packing.
# 1. The console says this version.
$said = (Get-Item $console).VersionInfo.FileVersion
if ($said -ne $version) { throw "Faider Console.exe says $said, the build is ${version}: not packed" }
# 2. ASIO as asked: the cache says what was built.
$asioBuilt = [bool](Select-String -Path (Join-Path $build 'CMakeCache.txt') -Pattern '^FAIDER_WITH_ASIO:BOOL=ON') -and
             [bool](Select-String -Path (Join-Path $build 'CMakeCache.txt') -Pattern '^ASIO_SDK_DIR:PATH=.+')
if ($asioBuilt -ne [bool]$WithAsio) { throw "ASIO is $(if ($asioBuilt) { 'in' } else { 'out' }) of the build, not as asked: not packed" }
# 3. No C++ runtime DLL is needed (it's linked in), if dumpbin is there to say.
$dumpbin = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio", "$env:ProgramFiles\Microsoft Visual Studio" -Recurse -Filter dumpbin.exe -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match 'Hostx64\\x64' } | Select-Object -First 1 -ExpandProperty FullName
$binaries = @($files.app) + $files.clap + @(Get-ChildItem $files.vst3, $files.lv2 -Recurse -Include *.vst3, *.dll | ForEach-Object { $_.FullName })
if ($dumpbin) {
    foreach ($b in $binaries) {
        $deps = & $dumpbin /dependents $b | Select-String -Pattern '(msvcp|vcruntime)\d+.*\.dll' -AllMatches
        if ($deps) { throw "$b needs the C++ runtime DLLs ($($deps.Matches.Value -join ', ')): not packed" }
    }
} else {
    Write-Host '(dumpbin not found: the runtime check is skipped)'
}
# 4. Nothing from this machine (its user folder, the source folder) is written into what ships.
foreach ($b in $binaries) {
    $bytes = [IO.File]::ReadAllBytes($b)
    $texts = @([Text.Encoding]::ASCII.GetString($bytes), [Text.Encoding]::Unicode.GetString($bytes))
    foreach ($path in @($env:USERPROFILE, $root) | Where-Object { $_ }) {
        foreach ($form in $path, $path.Replace('\', '/')) {
            foreach ($text in $texts) {
                if ($text.IndexOf($form, [StringComparison]::OrdinalIgnoreCase) -ge 0) { throw "$b contains a path on this machine ($form): not packed" }
            }
        }
    }
}

# The files, laid out as the installer takes them.
$stage = Join-Path $build 'stage'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $stage 'app'), (Join-Path $stage 'plugins'), (Join-Path $stage 'licences') | Out-Null
Copy-Item $files.app (Join-Path $stage 'app')
Copy-Item $files.clap (Join-Path $stage 'plugins')
Copy-Item $files.vst3 (Join-Path $stage 'plugins') -Recurse
Copy-Item $files.lv2 (Join-Path $stage 'plugins') -Recurse
Get-ChildItem (Join-Path $stage 'plugins') -Recurse -Include *.lib, *.exp, *.pdb | Remove-Item -Force
Copy-Item (Join-Path $root 'CHANGELOG.md') $stage
$deps = Join-Path $build '_deps'
$licences = [ordered]@{
    'Faider (AGPL-3.0).txt'           = Join-Path $root 'LICENSE'
    'Faider SDK (MIT).txt'            = Join-Path $root 'sdk\LICENSE'
    'JUCE (AGPL-3.0).txt'             = Join-Path $deps 'juce-src\LICENSE.md'
    'RNNoise (BSD-3-Clause).txt'      = Join-Path $root 'third_party\rnnoise\COPYING'
    'CLAP (MIT).txt'                  = Join-Path $deps 'clap-src\LICENSE'
    'VST3 interfaces (MIT).txt'       = Join-Path $deps 'vst3_pluginterfaces-src\LICENSE.txt'
    'LV2 (ISC).txt'                   = Join-Path $deps 'lv2-src\COPYING'
    'nlohmann json (MIT).txt'         = Join-Path $deps 'nlohmann_json-src\LICENSE.MIT'
    'WebRTC audio processing (BSD-3-Clause).txt' = Join-Path $deps 'webrtc_apm_src-src\webrtc\LICENSE'
    'WebRTC patent grant.txt'         = Join-Path $deps 'webrtc_apm_src-src\webrtc\PATENTS'
    'Abseil (Apache-2.0).txt'         = Join-Path $deps 'abseil-src\LICENSE'
    'OpenVR (BSD-3-Clause).txt'       = Join-Path $deps 'openvr-2.18.4\LICENSE'
    'FLAC (BSD-3-Clause).txt'         = Join-Path $deps 'juce-src\modules\juce_audio_formats\codecs\flac\Flac Licence.txt'
    'Ogg Vorbis (BSD-3-Clause).txt'   = Join-Path $deps 'juce-src\modules\juce_audio_formats\codecs\oggvorbis\Ogg Vorbis Licence.txt'
}
foreach ($name in $licences.Keys) {
    if (-not (Test-Path $licences[$name])) { throw "Licence missing: $($licences[$name])" }
    Copy-Item $licences[$name] (Join-Path $stage "licences\$name")
}

# The installer's icon: the console's, as an .ico (PNG images inside, 16 to 256 pixels).
Add-Type -AssemblyName System.Drawing
$icon = Join-Path $build 'faider.ico'
$source = [Drawing.Image]::FromFile((Join-Path $root 'ui\assets\faider.png'))
$images = foreach ($size in 16, 32, 48, 256) {
    $bmp = New-Object Drawing.Bitmap $size, $size
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.DrawImage($source, 0, 0, $size, $size)
    $g.Dispose()
    $ms = New-Object IO.MemoryStream
    $bmp.Save($ms, [Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    , @($size, $ms.ToArray())
}
$source.Dispose()
$out = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter $out
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($i in $images) {
    $s = $i[0]; $data = $i[1]
    $w.Write([byte]($s % 256)); $w.Write([byte]($s % 256)); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32); $w.Write([uint32]$data.Length); $w.Write([uint32]$offset)
    $offset += $data.Length
}
foreach ($i in $images) { $w.Write([byte[]]$i[1]) }
$w.Flush()
[IO.File]::WriteAllBytes($icon, $out.ToArray())

$output = Join-Path $build 'installer'
$name = "Faider-next-$version-Setup$(if ($WithAsio) { '-ASIO-private' })"
& $iscc /Q "/F$name" "/DAppVersion=$version" "/DStage=$stage" "/DIcon=$icon" "/DOutput=$output" (Join-Path $root 'installer\Faider.iss')
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup failed' }
$setup = Join-Path $output "$name.exe"
Get-Item $setup | ForEach-Object { '{0}  {1:N1} MB' -f $_.FullName, ($_.Length / 1MB) }
