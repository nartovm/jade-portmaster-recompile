#!/bin/bash
# Run the pinned XboxRecomp pipeline on a checked user-supplied disc.
set -euo pipefail
cd "$(dirname "$0")/../local"
export PYTHONPATH="$PWD/deps/py"
export PYTHONDONTWRITEBYTECODE=1
xbe="$PWD/${1:-xbox-retail/default.xbe}"
case "$(sha256sum "$xbe" | cut -d' ' -f1)" in
  e033b6d8b768dbf38730a7d32a73161c47865d943a9b88fc72b2c68a6b5df567|753c58b191279bf4d1a8b28a936df36aa222ed566487ab1fbdfcd090e91ee379) ;;
  *) echo "Unsupported disc revision" >&2; exit 1 ;;
esac
out=$PWD/lift
up=$PWD/deps/upstream
target=$up/source/xbox-retail
mkdir -p "$out"
cd "$up/port/third_party/xboxrecomp"
python3 -m tools.xbe_parser "$xbe" --json "$out/analysis.json" >"$out/xbe-parser.log"
python3 -m tools.disasm "$xbe" -o "$out/disasm" --analysis-json "$out/analysis.json" --force --seed-functions "$target/seed_functions.json"
python3 -m tools.func_id "$xbe" --functions "$out/disasm/functions.json" --strings "$out/disasm/strings.json" --xrefs "$out/disasm/xrefs.json" -o "$out/func_id"
python3 -m tools.abi_analysis "$xbe" --disasm-dir "$out/disasm" --func-id-dir "$out/func_id" --output-dir "$out/abi"
python3 "$up/tools/sort-functions.py" "$xbe" --recomp "$out" -o "$out/folders.json"
python3 -m tools.recomp "$xbe" --game-name 'PoP SoT xbox-retail' --all --split 250 --gen-dir "$out/gen" --folders "$out/folders.json" --disasm-dir "$out/disasm" --func-id-dir "$out/func_id" --abi-dir "$out/abi" --exclude-manual "$target/target_hooks.c"
