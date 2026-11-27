#!/usr/bin/env bash
# Compila y pasa los tests. Uso:
#   scripts/build.sh            release
#   scripts/build.sh debug      debug + ASan/UBSan + -Werror
set -euo pipefail

cd "$(dirname "$0")/.."
export PATH="/c/msys64/ucrt64/bin:$PATH"

MODE="${1:-release}"
if [ "$MODE" = "debug" ]; then
  DIR=build-debug
  FLAGS="-DCMAKE_BUILD_TYPE=Debug -DINVEST_SANITIZE=ON -DINVEST_WERROR=ON"
else
  DIR=build
  FLAGS="-DCMAKE_BUILD_TYPE=Release"
fi

cmake -S . -B "$DIR" -G "MinGW Makefiles" $FLAGS
cmake --build "$DIR" -j"$(nproc)"

echo
echo "== tests =="
for t in test_core test_data test_json test_edgar test_analytics test_model test_portfolio test_optimize test_backtest; do "./$DIR/$t.exe"; done
