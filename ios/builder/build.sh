#!/bin/bash
# Developer packaging on an Apple Silicon Mac with Rust, Xcode and MinGW-w64.
set -euo pipefail
cd "$(dirname "$0")/../.."
export CARGO_TARGET_DIR="$PWD/private/pc-target"
export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER=x86_64-w64-mingw32-gcc
export CARGO_ENCODED_RUSTFLAGS="--remap-path-prefix=$HOME=~"$'\x1f'"--remap-path-prefix=$PWD=."
export MACOSX_DEPLOYMENT_TARGET=11.0
python3 ios/builder/prepare.py
manifest=ios/builder/Cargo.toml
cargo test --release --locked --manifest-path "$manifest"
for arch in aarch64-apple-darwin x86_64-apple-darwin x86_64-pc-windows-gnu; do
    cargo build --locked --release --target "$arch" --manifest-path "$manifest"
done
xcrun lipo -create "$CARGO_TARGET_DIR"/{aarch64,x86_64}-apple-darwin/release/opensa2-builder \
    -output "$CARGO_TARGET_DIR/Build"
codesign --force --sign - --identifier org.opensa2.builder "$CARGO_TARGET_DIR/Build"
codesign --verify --strict "$CARGO_TARGET_DIR/Build"
python3 ios/builder/package.py Mac "$CARGO_TARGET_DIR/Build"
python3 ios/builder/package.py Windows "$CARGO_TARGET_DIR/x86_64-pc-windows-gnu/release/opensa2-builder.exe"
