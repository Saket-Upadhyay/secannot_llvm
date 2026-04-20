#!/usr/bin/env bash
set -euo pipefail

# ---- Config ----
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LLVM_SRC_DIR="$ROOT_DIR/llvm"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build}"
INSTALL_DIR="${INSTALL_DIR:-$ROOT_DIR/install}"
JOBS="${JOBS:-$(nproc)}"

# Targets: host (X86) + RISCV (+ optional BPF)
LLVM_TARGETS="${LLVM_TARGETS:-X86;RISCV}"

# ---- Sanity checks ----
command -v cmake >/dev/null || { echo "cmake not found"; exit 1; }
command -v ninja >/dev/null || { echo "ninja not found"; exit 1; }

# ---- Configure ----
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

cmake -G Ninja "$LLVM_SRC_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" \
  -DLLVM_ENABLE_PROJECTS="clang;lld" \
  -DLLVM_TARGETS_TO_BUILD="$LLVM_TARGETS" \
  -DLLVM_ENABLE_ASSERTIONS=ON \
  -DLLVM_ENABLE_TERMINFO=OFF \
  -DLLVM_ENABLE_ZLIB=ON \
  -DLLVM_ENABLE_ZSTD=ON

# ---- Build & install ----
ninja -j"$JOBS"
ninja install

# ---- Verify RISCV target ----
"$INSTALL_DIR/bin/clang" --target=riscv64-linux-gnu -v >/dev/null

echo "LLVM build complete"
echo "Install dir: $INSTALL_DIR"
