# make_release.ps1 - package a Release build: dist/Hook-<version>-win64.zip
#   cmake --build build/msvc --config Release ; pwsh tools/make_release.ps1
# Note: the executable contains the program translated from the ROM set it
# was built from; whether you may distribute it is for you to decide.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$ver = (Select-String -Path "$root/CMakeLists.txt" -Pattern 'project\(hook_recomp VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$bin = "$root/build/bin"
$stage = "$root/dist/Hook-$ver-win64"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item "$bin/hook.exe", "$bin/SDL2.dll" $stage
Copy-Item "$root/ports/sdl2/release/README.txt" $stage
Copy-Item -Recurse "$root/assets" "$stage/assets"
Copy-Item "$root/NOTICES.md" "$stage/NOTICES.txt"
Copy-Item "$root/LICENSE" "$stage/LICENSE.txt"
Copy-Item "$root/third_party/ymfm/LICENSE" "$stage/ymfm-LICENSE.txt"
Copy-Item "$root/third_party/rcheevos/LICENSE" "$stage/rcheevos-LICENSE.txt"
$zip = "$root/dist/Hook-$ver-win64.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path "$stage/*" -DestinationPath $zip
Write-Host "wrote $zip"
