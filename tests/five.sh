#!/bin/bash
# Run from the combined source tree. Legacy binary directories are read-only.
set -euo pipefail
: "${RACK_DIR:?Set RACK_DIR to the absolute SDK path}"
old=${1:?Pass the prior four-model plugin directory}
standalone=${2:?Pass the legacy standalone Hyperplane plugin directory}
candidate=${3:-.}
hp=hyperplane
export DYLD_LIBRARY_PATH="$RACK_DIR"
make -j6 all
out=$(mktemp -d "$PWD/build/five.XXXXXX")
echo "Disposable fixtures: $out"
sdk=(-isystem "$RACK_DIR/include" -isystem "$RACK_DIR/dep/include" -L"$RACK_DIR" -lRack)
c++ -std=c++17 tests/five.cpp "${sdk[@]}" -o "$out/five"
"$out/five" "$old" "$out" fixture
"$out/five" "$standalone" "$out" fixture
"$out/five" "$candidate" "$out" verify

c++ -std=c++17 -O2 -ffp-contract=off -Ibuild/beau_gen -Ivendor/beau/nt \
    -Ivendor/beau/experiments/cello/student tests/beau_gate.cpp "${sdk[@]}" -o "$out/beau"
"$out/beau"

flags=(-std=c++11 -O2 -ffp-contract=off -I"$hp/dsp" -I"$hp/third_party/aln/plugins")
for test in host_tests concurrency_tests; do
    c++ "${flags[@]}" -pthread "$hp/tests/$test.cpp" "$hp"/dsp/*.cpp -o "$out/$test"
    "$out/$test"
done
c++ "${flags[@]}" -I"$hp/src" -DRACK_HOST_REGISTRY_HEADER="\"$RACK_DIR/include/plugin.hpp\"" \
    "$hp/tests/rack_tests.cpp" "$hp"/dsp/*.cpp "${sdk[@]}" -o "$out/combined"
# The harness reads plugin.json and writes build/roundtrip-module.json.
mkdir "$out/build"
cp "$candidate"/{plugin.json,plugin.dylib} "$out/"
(cd "$out" && ./combined)
