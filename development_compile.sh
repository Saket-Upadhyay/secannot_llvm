#!/usr/bin/env bash
set -euo pipefail

# ---- Config ----
unset ROOT_DIR BUILD_DIR INSTALL_DIR JOBS LLVM_TARGETS
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LLVM_SRC_DIR="$ROOT_DIR/llvm"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build}"
INSTALL_DIR="${INSTALL_DIR:-$ROOT_DIR/install}"
JOBS="${JOBS:-$(nproc)}"

LLVM_TARGETS="${LLVM_TARGETS:-X86;RISCV}"


# ---- Sanity checks ----
command -v cmake >/dev/null || { echo "cmake not found"; exit 1; }
command -v ninja >/dev/null || { echo "ninja not found"; exit 1; }

# ---- Configure ----
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

cmake -G Ninja "$LLVM_SRC_DIR" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD="$LLVM_TARGETS" -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_ZLIB=FORCE_ON -DLLVM_ENABLE_ZSTD=FORCE_ON -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF

#-G Ninja "/home/drdope/Developer/research/DARPA/secannot_llvm/llvm" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD="X86;RISCV" -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_ZLIB=FORCE_ON -DLLVM_ENABLE_ZSTD=FORCE_ON -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF

# ---- Build & install ----
ninja -j"$JOBS"
#ninja install

## ---- Verify RISCV target ----
#if [[ "$LLVM_TARGETS" == *"RISCV"* ]]; then
#  echo "Verifying RISCV target..."
#  "$INSTALL_DIR/bin/clang" --target=riscv64-linux-gnu -v || { echo "RISCV target verification failed"; exit 1; }
#fi