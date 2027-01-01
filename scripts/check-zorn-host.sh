#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Run self-contained K80 host checks using only UniXNU-zorn and official ../UniXNU.
set -euo pipefail

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
UNIXNU="${UNIXNU_ROOT:-$REPO/../UniXNU}"
AUDIO="$REPO/drivers/ZornAudio"
TESTS="$REPO/tests"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/zorn-host-tests.XXXXXX")
trap 'rm -rf "$TMP"' EXIT

echo "== python syntax checks =="
python3 -m py_compile \
  "$REPO/scripts/build-zorn-bt27.py" \
  "$REPO/scripts/build-zorn-wifi27.py" \
  "$REPO/scripts/zorn_xnu_compile.py" \
  "$REPO/scripts/stage-zorn-wifi27-addon.py" \
  "$REPO/scripts/package-zorn-ios27-boot.py" \
  "$REPO/tests/zorn-bt27.py" \
  "$REPO/scripts/prepare-zorn-baseband.py" \
  "$REPO/scripts/build-zorn-audio.py" \
  "$REPO/scripts/build-zorn-native-metal-r3.py" \
  "$REPO/native/audio/build-zorn-audio-hal.py"

python3 -B "$TESTS/zorn-bt27.py"

if [ -d "$UNIXNU/drivers/RamBlock" ]; then
  echo "== persistent Data geometry check =="
  (cd "$REPO" && python3 -B patches/storage/ios26-unixnu-ramblock/check-data-size.py)
else
  echo "== skipping check-data-size.py (missing $UNIXNU/drivers/RamBlock) =="
fi

echo "== compiling bundled QRTR / GLINK objects =="
clang -c -I"$AUDIO" "$AUDIO/QcomQrtr.c" -o "$TMP/QcomQrtr.o"
clang -c -I"$AUDIO" "$AUDIO/QcomGlink.c" -o "$TMP/QcomGlink.o"
python3 - "$REPO" "$TMP" <<'PY'
import runpy, sys
from pathlib import Path
repo, tmp = Path(sys.argv[1]), Path(sys.argv[2])
mod = runpy.run_path(str(repo / 'scripts/build-zorn-audio.py'))
mod['modem_poll'](repo / 'drivers/ZornAudio/QcomGlink.c', repo / 'drivers/ZornAudio', tmp)
PY
clang -c -I"$AUDIO" "$TMP/ZornMpssGlink.c" -o "$TMP/ZornMpssGlink.o"

run_cxx() {
  local name=$1; shift
  clang++ -std=c++17 -I"$AUDIO" "$@" "$TESTS/$name" -o "$TMP/${name%.cpp}"
  "$TMP/${name%.cpp}"
  echo "PASS $name"
}

echo "== running standalone host tests =="
clang++ -std=c++17 -I"$AUDIO" "$TESTS/zorn-mpss-qmi.cpp" "$TMP/QcomQrtr.o" -o "$TMP/zorn-mpss-qmi"
"$TMP/zorn-mpss-qmi"
echo "PASS zorn-mpss-qmi.cpp"

run_cxx zorn-mpss-ether.cpp
run_cxx zorn-mpss-qmap.cpp
run_cxx zorn-mpss-window.cpp
run_cxx zorn-mpss-tftp.cpp
run_cxx zorn-mpss-web.cpp
run_cxx zorn-mpss-gsi.cpp

clang -std=gnu11 -I"$AUDIO" "$TESTS/zorn-mpss-glink.c" "$TMP/QcomGlink.o" "$TMP/ZornMpssGlink.o" -o "$TMP/zorn-mpss-glink"
"$TMP/zorn-mpss-glink"
echo "PASS zorn-mpss-glink.c"

clang -std=gnu11 -Wall -Wextra -Werror -I"$AUDIO" "$AUDIO/ShengGpr.c" "$AUDIO/ShengAudioReach.c" "$TESTS/zorn-audioreach-voice.c" -o "$TMP/zorn-audioreach-voice"
"$TMP/zorn-audioreach-voice"
echo "PASS zorn-audioreach-voice.c"

IPA_INC="$UNIXNU/drivers/QcomBaseband/ipa"
if [ -d "$IPA_INC" ]; then
  run_cxx zorn-mpss-packets.cpp -I"$IPA_INC"
  run_cxx zorn-mpss-ipa-commands.cpp -I"$IPA_INC"
  run_cxx zorn-mpss-ipa-qmi.cpp -I"$IPA_INC"
else
  echo "== skipping IPA header tests (missing $IPA_INC) =="
fi

SMMU_DIR="$UNIXNU/kits/ArmSmmu4K"
if [ -d "$SMMU_DIR" ]; then
  SMMU_OBJS=()
  for f in ArmSmmu4K.c ArmSmmu4KContext.c ArmSmmu4KProgram.c ArmSmmu4KLive.c ArmSmmu4KStreams.c; do
    obj="$TMP/${f%.c}.o"
    clang -c -I"$SMMU_DIR" "$SMMU_DIR/$f" -o "$obj"
    SMMU_OBJS+=("$obj")
  done
  clang++ -std=c++17 -I"$AUDIO" -I"$SMMU_DIR" "$TESTS/zorn-mpss-ipa-routes.cpp" "${SMMU_OBJS[@]}" -o "$TMP/zorn-mpss-ipa-routes"
  "$TMP/zorn-mpss-ipa-routes"
  echo "PASS zorn-mpss-ipa-routes.cpp"
else
  echo "== skipping ArmSmmu4K tests (missing $SMMU_DIR) =="
fi

echo "== iOS 27 SEE / QRTR =="
cc -std=c11 -c "$AUDIO/QcomQrtr.c" -o "$TMP/sns-qrtr.o"
sns_objects=()
for src in SensorsCompass SensorsFixed SensorsOrient SensorsHid; do
  cc -std=c11 -Wall -Wextra -Werror -c "$REPO/drivers/ZornSensors/$src.c" -o "$TMP/$src.o"
  sns_objects+=("$TMP/$src.o")
done
c++ -std=c++17 -Wall -Wextra -Werror -DZORN_SNS_HOST -I"$AUDIO" -I"$REPO/drivers/ZornSensors" \
  "$TESTS/zorn-sensors27.cpp" "$REPO/drivers/ZornSensors/ZornSensors.cpp" \
  "${sns_objects[@]}" "$TMP/sns-qrtr.o" -o "$TMP/sns-test"
"$TMP/sns-test"

c++ -std=c++17 -I"$AUDIO" -I"$REPO/drivers/ZornSensors" "$TESTS/zorn-fastrpc27.cpp" -o "$TMP/rpc-test"
"$TMP/rpc-test"

echo "== all K80 host checks passed =="
