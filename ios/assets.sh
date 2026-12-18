set -eu
cd "$(dirname "$0")/.."
dest=$1/Game
if [[ -n "${TARGET_BUILD_DIR:-}" && -n "${WRAPPER_NAME:-}" ]]; then dest="$TARGET_BUILD_DIR/$WRAPPER_NAME/Game"; fi
mkdir -p "$dest"
cp private/generated/{UserConfig.cfg,Keyboard.cfg} "$dest/"
if [[ "${2:-OFF}" == ON ]]; then
  for item in "Icon60@2x 120" "Icon60@3x 180" "Icon76@2x 152" "Icon83.5@2x 167"; do
    size=${item##* }
    sips -s format png -z "$size" "$size" ios/runtime-icon.svg --out "$dest/../${item% *}.png" >/dev/null
  done
else
  if [ ! -d "$dest/resource" ]; then
    cp -cR ../OpenSA2-input/resource "$dest/resource.new" && mv "$dest/resource.new" "$dest/resource"
  else
    rsync -rt ../OpenSA2-input/resource/ "$dest/resource/"
  fi
  cp ../OpenSA2-input/sonic2app.exe private/generated/game.ops "$dest/"
  cp private/generated/Icon*.png "$dest/../"
fi
licenses="$dest/../Licenses"
mkdir -p "$licenses"
cp LICENSE NOTICE THIRD_PARTY_NOTICES.md "$licenses/"
cp private/SDL3-3.4.2/LICENSE.txt "$licenses/SDL3.txt"
cp private/mojoshader-d4b40d87737d770fd62f256f9e718a65d223504f/LICENSE.txt "$licenses/MojoShader.txt"
cp private/libpng-1.6.55/LICENSE "$licenses/libpng.txt"
cp private/zstd-1.5.7/LICENSE "$licenses/zstd.txt"
mkdir -p "$licenses/upstream"
cp licenses/*.txt "$licenses/upstream/"
