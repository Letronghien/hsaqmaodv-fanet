#!/usr/bin/env bash
# hsaqmaodv-stage.sh STAGE -- one stage on the VM: build, run, summarise, archive, power off.
#   STAGE = check | arp | screen | screen2 | screen3 | screen4 | screen5 | dev | test-t1 | test-t4 | test-t2 | test-t3 | supp | supp2a | supp2b | supp2c
#   NO_POWEROFF=1 keeps the VM on (for a run you watch yourself).
# The archive ~/hsaqmaodv-STAGE.tgz (fixed name, replaced by a rerun of the stage) holds results/STAGE (raw outputs, runs.csv, summary.txt, stage.log).
# The VM powers off 2 minutes after the end, also after an error (cancel with: sudo shutdown -c).
set -uo pipefail
STAGE=${1:?usage: hsaqmaodv-stage.sh check|arp|screen|screen2|screen3|screen4|screen5|dev|test-t1|test-t4|test-t2|test-t3|supp|supp2a|supp2b|supp2c}
TOOLS="$(dirname "$(readlink -f "$0")")"
source "$TOOLS/hsaqmaodv-env.sh"
STAMP=$(date +%Y%m%d-%H%M)
OUT="$HSA_RESULTS/$STAGE"
mkdir -p "$OUT"
LOG="$OUT/stage.log"
ARCHIVE="$HOME/hsaqmaodv-$STAGE.tgz"   # fixed name; a rerun of the same stage replaces it

finish() {
  rc=$?
  echo "== end $(date '+%F %T'), exit code $rc" >> "$LOG"
  tar czf "$ARCHIVE" -C "$HSA_RESULTS" "$STAGE" && echo "archive: $ARCHIVE ($(du -h "$ARCHIVE" | cut -f1))" | tee -a "$LOG"
  if [ "${NO_POWEROFF:-0}" != 1 ]; then
    echo "VM powers off in 2 minutes (cancel: sudo shutdown -c)"
    sudo shutdown -h +2
  fi
}
trap finish EXIT

{
  echo "== stage $STAGE, start $(date '+%F %T'), host $(hostname), user $(whoami), $(nproc) CPU"
  echo "== repo commit $(git -C "$HSA_REPO" rev-parse --short HEAD) $(git -C "$HSA_REPO" log -1 --format=%s)"
  if [[ "$STAGE" == test* ]]; then
    git -C "$HSA_REPO" describe --exact-match --tags HEAD 2>/dev/null | grep -q '^design-frozen' \
      || { echo "REFUSED: HEAD is not tagged design-frozen"; exit 3; }
    [ -z "$(git -C "$HSA_REPO" status --porcelain)" ] || { echo "REFUSED: uncommitted changes in $HSA_REPO"; exit 3; }
  fi
} 2>&1 | tee -a "$LOG"
[ "${PIPESTATUS[0]}" = 0 ] || exit 3

bash "$TOOLS/hsaqmaodv-build.sh" 2>&1 | tee -a "$LOG"
[ "${PIPESTATUS[0]}" = 0 ] || { echo "BUILD FAILED" | tee -a "$LOG"; exit 2; }

python3 "$TOOLS/hsaqmaodv-run.py" --stage "$STAGE" --preflight --jobs "$(nproc)" 2>&1 | tee -a "$LOG"
[ "${PIPESTATUS[0]}" = 0 ] || { echo "PREFLIGHT FAILED: stage not run" | tee -a "$LOG"; exit 4; }
python3 "$TOOLS/hsaqmaodv-run.py" --stage "$STAGE" --jobs "$(nproc)" 2>&1 | tee -a "$LOG"
python3 "$TOOLS/hsaqmaodv-run.py" --stage "$STAGE" --summary 2>&1 | tee -a "$LOG"
