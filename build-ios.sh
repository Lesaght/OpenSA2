#!/bin/bash
# Builds from an untouched sibling OpenSA2-input. No Xcode account required.
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=en_US.UTF-8
if [[ -z "${DEVELOPER_DIR:-}" ]]; then
    for xcode in "$(xcode-select -p)" /Applications/Xcode.app/Contents/Developer "$HOME/Desktop/Xcode.app/Contents/Developer"; do
        if [[ -x "$xcode/usr/bin/xcodebuild" ]]; then export DEVELOPER_DIR="$xcode"; break; fi
    done
fi
sdk=iphoneos
runtime=OFF
case "${1:-device}" in
    device) destination=generic/platform=iOS ;;
    runtime) runtime=ON; destination=generic/platform=iOS ;;
    runtime-simulator) runtime=ON; sdk=iphonesimulator; destination='generic/platform=iOS Simulator' ;;
    simulator) sdk=iphonesimulator; destination='generic/platform=iOS Simulator' ;;
    *) echo "Usage: $0 [device|simulator|runtime|runtime-simulator]" >&2; exit 2 ;;
esac
xcrun --sdk "$sdk" --show-sdk-version
for tool in cmake ninja python3; do command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 1; }; done
if [[ "$runtime" == OFF ]]; then
    src=../OpenSA2-input
    [[ -d "$src/resource/gd_PC" && -f "$src/resource/Shader/win32/obj.pak" ]]
    exe="$src/sonic2app.exe"
    hash=$(shasum -a 256 "$exe" | awk '{print $1}')
    [[ "$hash" == 543d50b4180d0a1119d102f174a2fb66394d284d565a55b2741f0bb01bce993a ]] || { echo "Unexpected PE build" >&2; exit 1; }
fi
mkdir -p private/generated build
fetch_source() {
    local file="private/$1.tar.gz" expected=$2 url=$3 folder="private/$4"
    if [[ ! -f "$file" ]]; then curl --fail --location --retry 3 "$url" -o "$file.part"; mv "$file.part" "$file"; fi
    echo "$expected  $file" | shasum -a 256 -c -
    if [[ ! -d "$folder" ]]; then tar -xf "$file" -C private; fi
    [[ -d "$folder" ]]
}
fetch_source SDL ef39a2e3f9a8a78296c40da701967dd1b0d0d6e267e483863ce70f8a03b4050c https://github.com/libsdl-org/SDL/releases/download/release-3.4.2/SDL3-3.4.2.tar.gz SDL3-3.4.2
fetch_source png 71a2c5b1218f60c4c6d2f1954c7eb20132156cae90bdb90b566c24db002782a6 https://codeload.github.com/pnggroup/libpng/tar.gz/refs/tags/v1.6.55 libpng-1.6.55
fetch_source zstd 37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3 https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7 zstd-1.5.7
mojo=d4b40d87737d770fd62f256f9e718a65d223504f
fetch_source mojopin 5208f406f2863fead3e976d55ffbd8280d5213f960cdec17c13c8496f913596a "https://codeload.github.com/icculus/mojoshader/tar.gz/$mojo" "mojoshader-$mojo"
py=private/venv/bin/python
if [[ ! -x "$py" ]]; then python3 -m venv private/venv; fi
if ! "$py" -c 'from importlib.metadata import version; assert version("iced-x86")=="1.22.0"' 2>/dev/null; then
    "$py" -m pip install iced-x86==1.22.0
fi
gen=private/generated
dir=build/$sdk
"$py" ios/prepare.py
if [[ "$runtime" == ON ]]; then
    dir=build/runtime-$sdk
    "$py" ios/translate.py --header-only "$gen"
else
    if ! "$py" -c 'from importlib.metadata import version; assert version("pefile")=="2024.8.26"' 2>/dev/null; then
        "$py" -m pip install pefile==2024.8.26
    fi
    "$py" ios/icon.py
    if [[ ! -f "$gen/opcodes.h" || ! -f "$gen/game.ops" || ios/translate.py -nt "$gen/game.ops" || "$exe" -nt "$gen/game.ops" ]]; then
        "$py" ios/translate.py "$exe" "$gen"
    fi
    "$py" ios/compile_hot.py
fi
options=(-DOPENSA2_RUNTIME_ONLY="$runtime" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
if [[ -f "$dir/OpenSA2.xcodeproj/project.pbxproj" ]]; then
    team=$(awk '/DEVELOPMENT_TEAM = / {gsub(";", "", $3); print $3; exit}' "$dir/OpenSA2.xcodeproj/project.pbxproj")
    if [[ "$team" =~ ^[A-Z0-9]{10}$ ]]; then options+=("-DOPENSA2_TEAM=$team"); fi
fi
# Run SDL's numerous independent SDK checks through Ninja before generating Xcode.
probe=private/fast-$sdk
cmake -S . -B "$probe" -G Ninja -DCMAKE_BUILD_TYPE=Release "${options[@]}" >"private/$sdk-probes.log"
"$py" ios/probes.py "$probe/CMakeCache.txt" > "private/$sdk.cmake"
cmake -S . -B "$dir" -G Xcode -C "private/$sdk.cmake" "${options[@]}" >"private/$sdk-project.log"
proj="$dir/OpenSA2.xcodeproj"
xcodebuild -project "$proj" -scheme OpenSA2 -configuration Release -destination "$destination" \
    -derivedDataPath "$PWD/private/DerivedData" -jobs "${JOBS:-6}" ARCHS=arm64 CODE_SIGNING_ALLOWED=NO >"private/$sdk-build.log" 2>&1 || {
    tail -60 "private/$sdk-build.log" >&2; exit 1;
}
app="$dir/Release-$sdk/OpenSA2.app"
test -x "$app/OpenSA2"
if [[ "$runtime" == ON ]]; then
    if [[ "$sdk" == iphoneos ]]; then
        "$py" ios/package_runtime.py "$app" build/OpenSA2-iOS-runtime.ipa
    fi
else
    cmp "$exe" "$app/Game/sonic2app.exe"
    cmp "$gen/game.ops" "$app/Game/game.ops"
fi
plutil -lint "$app/Info.plist"
xcrun vtool -show-build "$app/OpenSA2"
printf 'Project  %s\nApp      %s\n' "$PWD/$proj" "$PWD/$app"
if [[ "$runtime" == OFF && "$sdk" == iphoneos ]]; then
    stage=$(mktemp -d "$PWD/private/ipa.XXXXXXXX")
    trap 'rm -rf "$stage"' EXIT
    mkdir "$stage/Payload"
    cp -cR "$app" "$stage/Payload/"
    # Reuse Deflate streams for unchanged game files on incremental builds.
    if [[ -f build/OpenSA2-unsigned.ipa ]]; then cp -c build/OpenSA2-unsigned.ipa "$stage/archive.zip"; fi
    (cd "$stage" && COPYFILE_DISABLE=1 /usr/bin/zip -q -1 -FS -r archive.zip Payload)
    "$py" ios/check.py "$app" "$stage/archive.zip"
    mv "$stage/archive.zip" build/OpenSA2-unsigned.ipa
    echo "Unsigned IPA  $PWD/build/OpenSA2-unsigned.ipa"
fi
