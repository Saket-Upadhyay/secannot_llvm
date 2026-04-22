#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(git -C "${script_dir}" rev-parse --show-toplevel 2>/dev/null || true)"
proto_file="${repo_root}/cpm_proto/privilege_domains.proto"
dest_dir="${repo_root}/llvm/lib/Transforms/Instrumentation"

[[ -n "${repo_root}" ]] || {
  echo "Error: could not determine git repository root" >&2
  exit 1
}

command -v protoc >/dev/null 2>&1 || {
  echo "Error: protoc not found in PATH" >&2
  exit 1
}

[[ -f "${proto_file}" ]] || {
  echo "Error: missing proto file at ${proto_file}" >&2
  exit 1
}

protoc --cpp_out="${dest_dir}" --proto_path="${repo_root}/cpm_proto" "${proto_file}"

headers=("${dest_dir}"/*.pb.h)
sources=("${dest_dir}"/*.pb.cc)

(( ${#headers[@]} > 0 || ${#sources[@]} > 0 )) || {
  echo "Error: protoc did not produce .pb.h/.pb.cc files" >&2
  exit 1
}
