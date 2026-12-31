#!/usr/bin/env bash
# hsaqmaodv-build.sh -- create (first time) and build the isolated ns-3.48 tree, linked to the repo.
#   first time: clone ns-3.48, apply ns3-patches/, link src/ and scratch/, configure (optimized)
#   every time: refresh the links and build
set -euo pipefail
source "$(dirname "$(readlink -f "$0")")/hsaqmaodv-env.sh"
JOBS=${JOBS:-$(nproc)}
mkdir -p "$HSA_HOME" "$HSA_RESULTS"
if [ ! -d "$HSA_NS3/src" ]; then
  echo "== clone $NS3_TAG"
  git clone -q --depth 1 --branch "$NS3_TAG" https://gitlab.com/nsnam/ns-3-dev.git "$HSA_NS3" 2>/dev/null \
    || git clone -q --depth 1 --branch "$NS3_TAG" https://github.com/nsnam/ns-3-dev-git.git "$HSA_NS3"
  echo "ns-3 commit: $(git -C "$HSA_NS3" rev-parse HEAD)" | tee "$HSA_HOME/ns3-commit.txt"
  echo "== apply ns3-patches"
  for p in "$HSA_REPO"/ns3-patches/*.patch; do
    git -C "$HSA_NS3" apply --check "$p" && git -C "$HSA_NS3" apply "$p" && echo "applied $(basename "$p")"
  done
  FRESH=1
fi
echo "== link modules and scratch files"
for m in "$HSA_REPO"/src/*/; do
  m=${m%/}; ln -sfn "$m" "$HSA_NS3/src/$(basename "$m")"
done
for f in "$HSA_REPO"/scratch/hsaqmaodv-*; do ln -sfn "$f" "$HSA_NS3/scratch/$(basename "$f")"; done
for l in "$HSA_NS3"/scratch/* "$HSA_NS3"/src/*; do [ -L "$l" ] && [ ! -e "$l" ] && rm "$l"; done  # stale links
cd "$HSA_NS3"
MODS="$HSA_BASE_MODULES"
for m in "$HSA_REPO"/src/*/; do MODS="$MODS;$(basename "$m")"; done
# configure the first time and whenever the set of project modules changes (e.g. after a module is renamed)
if [ "${FRESH:-0}" = 1 ] || [ ! -d build ] || [ "$(cat .hsa-modules 2>/dev/null)" != "$MODS" ]; then
  echo "== configure (optimized): $MODS"
  ./ns3 configure --build-profile=optimized --disable-examples --disable-tests --enable-modules="$MODS"
  echo "$MODS" > .hsa-modules
fi
echo "== build (-j $JOBS)"
nice -n 19 ./ns3 build -j "$JOBS" hsaqmaodv-sim
ls -la "$HSA_BIN"
