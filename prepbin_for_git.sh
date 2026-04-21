#!/usr/bin/env bash
set -euo pipefail


INSTALL_DIR="$1"
if [ -z "$INSTALL_DIR" ]; then
  echo "Usage: $0 <install_dir>"
  exit 1
fi

BIN_DIR="$INSTALL_DIR/bin"
if [ ! -d "$BIN_DIR" ]; then
  echo "Error: $BIN_DIR does not exist"
  exit 1
fi

DEBUG_DIR="$INSTALL_DIR/debug"

if [ ! -d "$DEBUG_DIR" ]; then
  mkdir -p "$DEBUG_DIR"

  find "$BIN_DIR" -type f -executable -print0 | while IFS= read -r -d '' bin; do
    if file "$bin" | grep -q "ELF"; then
      base="$(basename "$bin")"
      debug_file="$DEBUG_DIR/$base.debug"

      echo "Splitting debug: $base"

      # 1. Extract debug symbols
      "$INSTALL_DIR/bin/llvm-objcopy" --only-keep-debug "$bin" "$debug_file"

      # 2. Strip debug info
      "$INSTALL_DIR/bin/llvm-strip" --strip-debug "$bin"

      # 3. Attach debug link
      "$INSTALL_DIR/bin/llvm-objcopy" \
        --add-gnu-debuglink="$debug_file" \
        "$bin"
    fi
  done
fi



# compress to tar
TAR_FILE_NAME="${INSTALL_DIR}_$(date +%d_%m_%Y).tar"
tar --exclude="$INSTALL_DIR/debug" -cvf "$TAR_FILE_NAME" "$INSTALL_DIR"
xz -T0 -v "$TAR_FILE_NAME"