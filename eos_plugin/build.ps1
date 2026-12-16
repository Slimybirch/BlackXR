# the room codes' add-on for every target, staged in prebuilt\eos (git-ignored; the release zip and the apk builds take
# it from there). needs: the epic online services sdks (-Sdk, -AndroidSdk), coop-online.toml at the repo's root, the
# desktop tools (env-desktop.ps1) and the ndk. run from anywhere: powershell -File eos_plugin\build.ps1
param(
    [string]$Sdk = "S:\tools\eos\EOS-SDK-61511980-Release-v1.20.1.3\SDK",
    [string]$AndroidSdk = "S:\tools\eos\EOS-SDK-Android-61511980-Release-v1.20.1.3\SDK",
    [string]$Ndk = "S:\BlackQuest\toolchain\android-sdk\ndk\28.2.13676358"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
. (Join-Path $root "env-desktop.ps1")
$out = Join-Path $root "out\eos"
$stage = Join-Path $root "prebuilt\eos"
$sdkF = $Sdk -replace '\\', '/'
$llvm = "S:/tools/llvm/bin"

function Build($dir, [string[]]$extra) {
    cmake -S (Join-Path $root "eos_plugin") -B (Join-Path $out $dir) -G Ninja "-DCMAKE_BUILD_TYPE=Release" "-DEOS_SDK=$sdkF" @extra
    if ($LASTEXITCODE) { throw "configure $dir failed" }
    cmake --build (Join-Path $out $dir)
    if ($LASTEXITCODE) { throw "build $dir failed" }
}

# epic's android library and java side, from its aar
$aar = Get-ChildItem (Join-Path $AndroidSdk "Bin\Android\static-stdc++\aar") -Filter *.aar | Select-Object -First 1
$unpacked = Join-Path $out "aar"
if (Test-Path $unpacked) { Remove-Item -Recurse -Force $unpacked }
$zip = Join-Path $out "eossdk-aar.zip"  # (an aar is a zip; expand-archive wants the name)
Copy-Item $aar.FullName $zip -Force
Expand-Archive -Force $zip $unpacked

Build "win64" @("-DCMAKE_CXX_COMPILER=$llvm/clang++.exe")
Build "linux-arm64" @("-DCMAKE_TOOLCHAIN_FILE=$(($root -replace '\\','/'))/cmake/aarch64-linux.cmake",
                      "-DCMAKE_C_COMPILER=$llvm/clang.exe", "-DCMAKE_CXX_COMPILER=$llvm/clang++.exe")
Build "android-arm64" @("-DCMAKE_TOOLCHAIN_FILE=$(($Ndk -replace '\\','/'))/build/cmake/android.toolchain.cmake",
                        "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-29", "-DANDROID_STL=c++_static",
                        "-DEOS_ANDROID_SDK=$(($AndroidSdk -replace '\\','/'))",
                        "-DEOS_ANDROID_LIB=$(($unpacked -replace '\\','/'))/jni/arm64-v8a/libEOSSDK.so")

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage\win64", "$stage\linux-arm64", "$stage\android\jniLibs\arm64-v8a" | Out-Null
Copy-Item "$out\win64\blackxr_eos.dll", "$Sdk\Bin\EOSSDK-Win64-Shipping.dll" "$stage\win64"
Copy-Item "$out\linux-arm64\libblackxr_eos.so", "$Sdk\Bin\libEOSSDK-LinuxArm64-Shipping.so" "$stage\linux-arm64"
Copy-Item "$out\android-arm64\libblackxr_eos.so" "$stage\android\jniLibs\arm64-v8a"
Copy-Item $aar.FullName "$stage\android\eossdk.aar"
# the string epic's manifest asks for (its account login's redirect, unused here: device-id sign-in), from the client id
$client = (Select-String -Path (Join-Path $root "coop-online.toml") -Pattern '^\s*client_id\s*=\s*"([^"]+)"').Matches[0].Groups[1].Value
New-Item -ItemType Directory -Force "$stage\android\res\values" | Out-Null
Set-Content -Encoding utf8 "$stage\android\res\values\eos.xml" ("<?xml version=`"1.0`" encoding=`"utf-8`"?>`n<resources>`n    <string name=`"eos_login_protocol_scheme`" translatable=`"false`">eos." + $client.ToLower() + "</string>`n</resources>`n")
Get-ChildItem -Recurse $stage -File | ForEach-Object { "{0,10}  {1}" -f $_.Length, $_.FullName.Substring($stage.Length + 1) }
