#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p private
clang++ -std=c++17 -fsanitize=address,undefined ios/test_audio.cpp -o private/audio-test
private/audio-test
clang++ -std=c++17 -Ihost/player -Ihost ios/test_pad.cpp host/player/{touch_overlay,texcodec}.cpp \
  $(pkg-config --cflags --libs sdl3 libpng) -o private/pad-test
private/pad-test
clang++ -O2 -std=c++17 ios/test_adx.cpp -o private/adx-test
private/adx-test ../OpenSA2-input/resource/gd_PC/ADX/*.[Aa][Dd][Xx]
clang++ -O2 -std=c++17 -fsanitize=address,undefined ios/test_channel.cpp ios/frame_channel.cpp -o private/channel-test
private/channel-test
echo "frame channel OK"
clang++ -O2 -std=c++17 ios/test_cadence.cpp -o private/cadence-test
private/cadence-test
clang++ -O2 -std=c++17 -Iruntime ios/test_touch_pad.cpp -o private/touch-test
private/touch-test
clang++ -O2 -std=c++17 -fsanitize=address,undefined ios/test_compare.cpp -o private/compare-test
private/compare-test
clang++ -O2 -std=c++17 -Ihost/player ios/test_power.cpp -o private/power-test
private/power-test
