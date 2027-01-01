#!/usr/bin/env python3
"""hsaqmaodv-run.py -- runs of one stage of the H-SAQMAODV evaluation (docs/DESIGN.md, docs/WORKFLOW.md).

  python3 hsaqmaodv-run.py --stage check --list        # runs of the stage (and how many are done)
  python3 hsaqmaodv-run.py --stage check --jobs 8      # run what is missing (restartable)
  python3 hsaqmaodv-run.py --stage check --summary     # raw/*.txt -> runs.csv, summary.txt

One run = one file results/<stage>/raw/<key>.txt (command, repo commit, wall time, full stdout).
"""
import argparse
import csv
import hashlib
import os
import re
import resource
import statistics
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed

HOME = os.path.expanduser("~")
REPO = os.environ.get("HSA_REPO", os.path.join(HOME, "tvqmaodv-repo"))
HSA_HOME = os.environ.get("HSA_HOME", os.path.join(HOME, "tvqmaodv-fanet"))
NS3 = os.environ.get("HSA_NS3", os.path.join(HSA_HOME, "ns-3-tvqmaodv"))
RESULTS = os.environ.get("HSA_RESULTS", os.path.join(HSA_HOME, "results"))
BIN = os.environ.get("HSA_BIN", os.path.join(NS3, "build/scratch/ns3.48-hsaqmaodv-sim-optimized"))
MEM_LIMIT_GB = float(os.environ.get("HSA_MEM_GB", "3"))  # address-space limit of one run (docs/VM.md)


def limit_memory():
    lim = int(MEM_LIMIT_GB * 2 ** 30)
    resource.setrlimit(resource.RLIMIT_AS, (lim, lim))

CSV_FIELDS = ["protocol", "nUav", "vmax", "rate", "run", "tx", "rx", "pdr", "delay_ms", "thr_kbps", "ctrl", "nrl",
              "depleted", "firstDepletion"]


def kbps(k, size=512):
    """aggregate offered load in kbit/s -> --totalLoad in packets/s"""
    return round(k * 1000.0 / (8 * size), 3)


CHANNELS = {
    "K0": {"channel": "range"},                                        # ideal 250-m disc, no path loss
    "K1": {"channel": "fading", "nakagamiM": 10, "txPowerDbm": -1.9},  # log-distance + mild Nakagami
    "K2": {"channel": "fading", "txPowerDbm": -2.0},                   # log-distance + Nakagami m 3/2/1.5
}
S1 = {"mobility": "rwp3d", "area": 1000, "zMin": 80, "zMax": 120, "vmin": 5, "vmax": 30, "pause": 0,
      "nUav": 30, "totalLoad": kbps(250), "simTime": 200, "warmup": 30, "bsPos": "center", "connRanges": 250}

SEEDS = {"check": range(901, 903), "arp": range(801, 806), "screen": range(501, 511), "screen2": range(501, 511),
         "screen3": range(501, 511), "screen4": range(501, 511), "screen5": range(501, 511),
         "dev": range(601, 611),
         "test-t1": range(701, 731), "test-t4": range(701, 731), "test-t2": range(701, 711),
         "test-t3": range(701, 711), "supp": range(701, 731),
         "supp2a": range(701, 731), "supp2b": range(711, 731), "supp2c": range(711, 731)}
ARP_VALUES = (0, 0.5, 1, 2, 5, 10)  # ArpCache::DeadTimeout (s); 0 = ns-3 default (100 s)
COMMON = {"hello": 1, "arpDead": 5}  # fixed for every stage after "arp" (docs/DESIGN.md, Section 5)
SCREEN_VARIANTS = [  # (name, preset, extra routing attributes)
    ("AOMDV", "AOMDV", ""),
    ("QMAODV", "QMAODV", ""),
    ("HQA-R", "HQA-R", ""),
    ("SA", "H-SAQMAODV", ""),
    ("TVQ-noR1", "H-SAQMAODV", "PathLifeControl=false"),
    ("TVQ-noR2", "H-SAQMAODV", "ProactiveRefresh=false"),
    ("TVQ-noR3", "H-SAQMAODV", "LocalRepair=false"),
    ("TVQ-noR4", "H-SAQMAODV", "Salvage=false"),
    ("TVQ-GREEDY", "H-SAQMAODV", "FixedMode=GREEDY"),
    ("TVQ-BYPASS", "H-SAQMAODV", "FixedMode=BYPASS"),
    ("AOMDV+R3R4", "AOMDV", "LocalRepair=true;Salvage=true"),
]
# second screening (same seeds, paired with the first): persistence-filtered TVI, R2 with a longer hold-off,
# R1 and R4 removed; references taken from the first screening (results/screen/runs.csv)
SCREEN2_VARIANTS = [
    ("TVQ2", "H-SAQMAODV", ""),                                      # TviMemory 3 s, R2 hold-off 10 s, R3
    ("TVQ2-L2", "H-SAQMAODV", "TviMemory=2s"),
    ("TVQ2-L5", "H-SAQMAODV", "TviMemory=5s"),
    ("TVQ2-H5", "H-SAQMAODV", "RefreshHoldoff=5s"),
    ("TVQ2-noR2", "H-SAQMAODV", "ProactiveRefresh=false"),
    ("TVQ2-GREEDY", "H-SAQMAODV", "FixedMode=GREEDY"),
    ("TVQ2-BYPASS", "H-SAQMAODV", "FixedMode=BYPASS"),
    ("AOMDV+R3", "AOMDV", "LocalRepair=true"),
]
SCREEN2_REFERENCES = ("AOMDV", "QMAODV", "HQA-R", "AOMDV+R3R4")
# third screening (same seeds): learning first - the learnt Q values are followed whenever they discriminate between
# the valid paths; the TVI-driven exploration / head-path fallback applies only while learning is uninformative
SCREEN3_VARIANTS = [
    ("TVQ3", "H-SAQMAODV", ""),                                      # margin 0.10, 3 samples, R3, TviMemory 3 s
    ("TVQ3-M05", "H-SAQMAODV", "DiscriminationMargin=0.05"),
    ("TVQ3-M20", "H-SAQMAODV", "DiscriminationMargin=0.2"),
    ("TVQ3-S6", "H-SAQMAODV", "DiscriminationSamples=6"),
]
SCREEN3_REFERENCES = {"screen": ("AOMDV", "QMAODV", "HQA-R"), "screen2": ("TVQ2", "TVQ2-GREEDY", "AOMDV+R3")}
STOP_RULE_POINTS = 0.5  # the best new configuration must beat TVQ2-GREEDY (greedy Q + local repair) by this much
# fourth screening (same seeds): greedy Q forwarding; TVI controls the route set only - proactive refresh when the
# persistence-filtered TVI is high and the node's MAC delivery ratio shows clean links (channel gate); local repair
SCREEN4_VARIANTS = [
    ("TVQ4", "H-SAQMAODV", ""),                                      # TVI > 0.08, ack ratio >= 0.95, hold-off 2 s
    ("TVQ4-T06", "H-SAQMAODV", "RefreshTvi=0.06"),
    ("TVQ4-T10", "H-SAQMAODV", "RefreshTvi=0.10"),
    ("TVQ4-G90", "H-SAQMAODV", "RefreshAckThreshold=0.90"),
    ("TVQ4-noGate", "H-SAQMAODV", "RefreshAckThreshold=0"),
    ("TVQ4-H5", "H-SAQMAODV", "RefreshHoldoff=5s"),
]
# fifth screening (same seeds): better learning - learnt values kept across path re-insertion (QMemory) and unlearnt
# paths initialised on the scale of the learnt values (QScaledPrior); base = H-SAQMAODV preset (= TVQ2-GREEDY)
SCREEN5_VARIANTS = [
    ("TVQ5-base", "H-SAQMAODV", ""),                                 # reproduction of TVQ2-GREEDY with the new code
    ("TVQ5-M5", "H-SAQMAODV", "QMemory=5s"),
    ("TVQ5-M10", "H-SAQMAODV", "QMemory=10s"),
    ("TVQ5-S", "H-SAQMAODV", "QScaledPrior=true"),
    ("TVQ5-M5S", "H-SAQMAODV", "QMemory=5s;QScaledPrior=true"),
    ("QMAODV-M5S", "QMAODV", "QMemory=5s;QScaledPrior=true"),       # the same learning changes on QMAODV
]
SCREEN5_REFERENCES = {"screen": ("AOMDV", "QMAODV", "HQA-R"), "screen2": ("TVQ2-GREEDY", "AOMDV+R3")}
# DEV (seeds 601-610): selection among three candidates declared before the run (docs/DESIGN.md, Section 6.11)
DEV_CANDIDATES = [
    # attributes written out in full (the preset was set to the selected candidate after DEV)
    ("SA-A", "H-SAQMAODV", "ProactiveRefresh=false"),        # no self-adaptive maintenance: exploitation + R3
    ("SA-B", "H-SAQMAODV", "ProactiveRefresh=true;RefreshHoldoff=2s;RefreshTvi=0.10;RefreshAckThreshold=0.95"),
    ("SA-C", "H-SAQMAODV", "ProactiveRefresh=true;RefreshHoldoff=2s;RefreshTvi=0.10;RefreshAckThreshold=0.97"),
]
DEV_PDR_TIE = 0.3  # candidates within this many points of the best mean PDR are ranked by mean delay
# TEST (docs/DESIGN.md, Section 7): configuration frozen (tag design-frozen); H-SAQMAODV = preset (DEV selection)
AR = "ProactiveRefresh=true;RefreshHoldoff=2s;RefreshTvi=0.10;RefreshAckThreshold=0.95"  # adaptive refresh (SA-B)
TEST_PROTOCOLS = [  # (label, preset, extra routing attributes)
    ("AODV", "AODV", ""), ("AOMDV", "AOMDV", ""), ("PMAODV", "PMAODV", ""), ("QMAODV", "QMAODV", ""),
    ("HQA-R", "HQA-R", ""), ("H-SAQMAODV", "H-SAQMAODV", ""), ("H-SAQMAODV+AR", "H-SAQMAODV", AR),
]
TEST_CONTROLS = [  # T4, paired with the T1 runs of the same seeds
    ("QMAODV+R3", "QMAODV", "LocalRepair=true"),
    ("AOMDV+R3", "AOMDV", "LocalRepair=true"),
    ("H-SAQMAODV-noR3", "H-SAQMAODV", "LocalRepair=false"),
    ("H-SAQMAODV+AR-noGate", "H-SAQMAODV", AR.replace("RefreshAckThreshold=0.95", "RefreshAckThreshold=0")),
]
SCREEN4_REFERENCES = {"screen": ("AOMDV", "QMAODV", "HQA-R", "SA"), "screen2": ("TVQ2-GREEDY", "AOMDV+R3")}
BASE = ["AODV", "AOMDV", "PMAODV", "QMAODV"]


def runs_of(stage):
    """list of (protocol, label, params, routingAttrs) for every seed of the stage"""
    R = []
    if stage == "check":
        # smoke + timing of every protocol; scenario-wide switches: Hello (on/off) and ARP (ns-3 default vs
        # DeadTimeout 1 s), on K0 and K2
        for k in ("K0", "K2"):
            for p in BASE:
                for hello in (1, 0):
                    for arp in (0, 1):
                        R.append((p, f"{k}-v30-h{hello}-arp{arp}",
                                  {**S1, **CHANNELS[k], "hello": hello, "arpDead": arp}, ""))
    elif stage == "arp":
        # common ARP setting, selected on the baselines only (before H-SAQMAODV exists): DeadTimeout sweep,
        # Hello on, S1, K0/K1/K2 x vmax 10/40
        for k in ("K0", "K1", "K2"):
            for v in (10, 40):
                for p in BASE:
                    for arp in ARP_VALUES:
                        R.append((p, f"{k}-v{v}-arp{arp}",
                                  {**S1, **CHANNELS[k], "vmax": v, "hello": 1, "arpDead": arp}, ""))
    elif stage in ("test-t1", "test-t4"):
        # T1 speed x channel (main result); T4 controls on the same conditions and seeds
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in (TEST_PROTOCOLS if stage == "test-t1" else TEST_CONTROLS):
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
    elif stage == "test-t2":
        # T2 density (comparison scenario); N = 30 is taken from T1 (vmax 40)
        for k in ("K0", "K1", "K2"):
            for n in (50, 70):
                for name, proto, ra in TEST_PROTOCOLS:
                    R.append((proto, f"{k}-N{n}/{name}", {**S1, **CHANNELS[k], "vmax": 40, "nUav": n, **COMMON}, ra))
    elif stage == "test-t3":
        # T3 offered load; 250 kbit/s is taken from T1 (vmax 40)
        for k in ("K0", "K2"):
            for load in (100, 500):
                for name, proto, ra in TEST_PROTOCOLS:
                    R.append((proto, f"{k}-L{load}/{name}",
                              {**S1, **CHANNELS[k], "vmax": 40, "totalLoad": kbps(load), **COMMON}, ra))
    elif stage == "supp":
        # supplementary experiments after the test (docs/DESIGN.md, Section 7.2); frozen code, no tuning
        R = []
        for k in ("K0", "K1", "K2"):  # S1: single-path core (AODV-like) without and with local repair, 30 seeds
            for v in (10, 40, 70):
                for name, ra in (("SP", "MaxPaths=1"), ("SP+R3", "MaxPaths=1;LocalRepair=true")):
                    for sd in range(701, 731):
                        R.append(("AOMDV", f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra, sd))
        for k in ("K1", "K2"):  # S2: ARP DeadTimeout sensitivity (5 s is in T1), 10 seeds
            for a in (1, 10, 30):
                for name, proto, ra in TEST_PROTOCOLS:
                    for sd in range(701, 711):
                        R.append((proto, f"{k}-v40-arp{a}/{name}", {**S1, **CHANNELS[k], "vmax": 40, **COMMON,
                                                                     "arpDead": a}, ra, sd))
        for k in ("K0", "K1", "K2"):  # S3: maximum number of paths (3 is in T1), 10 seeds
            for v in (10, 40, 70):
                for m in (2, 5):
                    for name, proto in (("AOMDV", "AOMDV"), ("QMAODV", "QMAODV"), ("H-SAQMAODV", "H-SAQMAODV")):
                        for sd in range(701, 711):
                            R.append((proto, f"{k}-v{v}-mp{m}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON},
                                      f"MaxPaths={m}", sd))
        for k in ("K0", "K1", "K2"):  # S4: 3-D Gauss-Markov mobility, mean speed U[5, 40] m/s, 10 seeds
            for name, proto, ra in TEST_PROTOCOLS:
                for sd in range(701, 711):
                    R.append((proto, f"{k}-gm40/{name}", {**S1, **CHANNELS[k], "vmax": 40, "mobility": "gm", **COMMON},
                              ra, sd))
        return R
    elif stage == "supp2a":
        # second supplementary set, after an internal review (docs/DESIGN.md, Section 7.3); frozen code, no tuning
        R = []
        for k in ("K0", "K1", "K2"):  # E: EWMA link-quality score with local repair (= H-SAQMAODV with Gamma 0)
            for v in (10, 40, 70):
                for sd in range(701, 731):
                    R.append(("H-SAQMAODV", f"{k}-v{v}/EWMA-LR", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, "Gamma=0", sd))
        for k in ("K1", "K2"):  # A: ARP DeadTimeout 100 s (ns-3 default), K1/K2, vmax 40, 10 seeds
            for name, proto, ra in TEST_PROTOCOLS:
                for sd in range(701, 711):
                    R.append((proto, f"{k}-v40-arp100/{name}", {**S1, **CHANNELS[k], "vmax": 40, **COMMON, "arpDead": 100},
                              ra, sd))
        for k in ("K1", "K2"):  # D: controls in the dense networks, 30 seeds
            for n in (50, 70):
                for name, proto, ra in (("AOMDV+R3", "AOMDV", "LocalRepair=true"),
                                        ("H-SAQMAODV-noR3", "H-SAQMAODV", "LocalRepair=false")):
                    for sd in range(701, 731):
                        R.append((proto, f"{k}-N{n}/{name}", {**S1, **CHANNELS[k], "vmax": 40, "nUav": n, **COMMON}, ra, sd))
        return R
    elif stage == "supp2b":  # density with 20 further seeds (711-730), same design as test-t2
        for k in ("K0", "K1", "K2"):
            for n in (50, 70):
                for name, proto, ra in TEST_PROTOCOLS:
                    R.append((proto, f"{k}-N{n}/{name}", {**S1, **CHANNELS[k], "vmax": 40, "nUav": n, **COMMON}, ra))
    elif stage == "supp2c":  # offered load with 20 further seeds (711-730), same design as test-t3
        for k in ("K0", "K2"):
            for load in (100, 500):
                for name, proto, ra in TEST_PROTOCOLS:
                    R.append((proto, f"{k}-L{load}/{name}",
                              {**S1, **CHANNELS[k], "vmax": 40, "totalLoad": kbps(load), **COMMON}, ra))
    elif stage == "dev":
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in DEV_CANDIDATES:
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
        R = [(p, lab, prm, ra, s) for (p, lab, prm, ra) in R for s in SEEDS["dev"]]
        # timing and memory probe for the density scenarios of TEST (not used for the selection)
        for n in (50, 70):
            for s in (601, 602):
                R.append(("AOMDV", f"probe-N{n}/AOMDV", {**S1, **CHANNELS["K1"], "vmax": 40, "nUav": n, **COMMON},
                          "", s))
        return R
    elif stage in ("screen4", "screen5"):
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in (SCREEN4_VARIANTS if stage == "screen4" else SCREEN5_VARIANTS):
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
    elif stage == "screen3":
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in SCREEN3_VARIANTS:
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
    elif stage == "screen2":
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in SCREEN2_VARIANTS:
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
    elif stage == "screen":
        # screening (docs/DESIGN.md, Section 6): every TVQ mechanism switched off one at a time, the mode rule
        # replaced by a fixed mode, AOMDV with the generic repair mechanisms, and the references
        for k in ("K0", "K1", "K2"):
            for v in (10, 40, 70):
                for name, proto, ra in SCREEN_VARIANTS:
                    R.append((proto, f"{k}-v{v}/{name}", {**S1, **CHANNELS[k], "vmax": v, **COMMON}, ra))
    else:
        sys.exit(f"stage {stage}: not defined yet (it is added to docs/DESIGN.md before it is run)")
    return [(p, lab, prm, ra, s) for (p, lab, prm, ra) in R for s in SEEDS[stage]]


def key_of(p, lab, ra, s):
    """file name of one run (no path separator: labels such as 'K0-v10/TVQ' are flattened)"""
    h = hashlib.sha1(ra.encode()).hexdigest()[:6] if ra else "na"
    return re.sub(r"[^A-Za-z0-9._+-]", "+", f"{p}__{lab}__{h}__s{s}")


def cmd_of(p, prm, ra, s):
    c = [BIN, f"--protocol={p}", f"--run={s}"] + [f"--{k}={v}" for k, v in prm.items()]
    if ra:
        c.append(f"--routingAttrs={ra}")
    return c


def commit():
    try:
        return subprocess.check_output(["git", "-C", REPO, "rev-parse", "--short", "HEAD"], text=True).strip()
    except Exception:
        return "?"


def run_one(job, raw, rev):
    p, lab, prm, ra, s = job
    out = os.path.join(raw, key_of(p, lab, ra, s) + ".txt")
    if os.path.exists(out):
        return out, None
    c = cmd_of(p, prm, ra, s)
    t0 = time.time()
    r = subprocess.run(c, cwd=NS3, capture_output=True, text=True, preexec_fn=limit_memory)
    wall = time.time() - t0
    body = (f"# CMD {' '.join(c)}\n# COMMIT {rev}\n# LABEL {lab}\n# ATTRS {ra}\n# WALL {wall:.1f}\n"
            f"# EXIT {r.returncode}\n" + r.stdout + ("\n# STDERR\n" + r.stderr[-4000:] if r.returncode else ""))
    tmp = out + ".part"
    with open(tmp, "w") as f:
        f.write(body)
    os.replace(tmp, out)
    return out, r.returncode


def parse(path):
    d = {}
    for line in open(path, errors="replace"):
        line = line.rstrip("\n")
        if line.startswith("# CMD "):
            for tok in line[6:].split()[1:]:
                if tok.startswith("--") and "=" in tok:
                    k, v = tok[2:].split("=", 1)
                    d["arg_" + k] = v
        elif line.startswith(("# LABEL ", "# ATTRS ", "# WALL ", "# EXIT ", "# COMMIT ")):
            k, _, v = line[2:].partition(" ")
            d[k.lower()] = v
        elif line.startswith("# "):
            tag, *rest = line[2:].split(" ")
            tag = "sa" if tag == "TVQ" else tag.lower()  # outputs written before the renaming (TVQ-MAODV)
            for tok in rest:
                if "=" in tok:
                    k, v = tok.split("=", 1)
                    d[f"{tag}_{k}"] = v
        elif line.count(",") == len(CSV_FIELDS) - 1 and not line.startswith("protocol"):
            d.update(zip(CSV_FIELDS, line.split(",")))
    return d


def summary(stage):
    base = os.path.join(RESULTS, stage)
    raw = os.path.join(base, "raw")
    rows = [parse(os.path.join(raw, f)) for f in sorted(os.listdir(raw)) if f.endswith(".txt")]
    keys = []
    for r in rows:
        for k in r:
            if k not in keys:
                keys.append(k)
    with open(os.path.join(base, "runs.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys)
        w.writeheader()
        w.writerows(rows)
    groups = {}
    for r in rows:
        groups.setdefault((r.get("label", "?"), r.get("protocol", r.get("arg_protocol", "?"))), []).append(r)

    def m(rs, k):
        v = [float(r[k]) for r in rs if r.get(k) not in (None, "", "nan")]
        return statistics.mean(v) if v else float("nan")

    lines = [f"stage {stage}: {len(rows)} runs, commit(s) {sorted({r.get('commit', '?') for r in rows})}",
             f"failed runs: {sum(1 for r in rows if r.get('exit') not in ('0', None) or 'pdr' not in r)}", "",
             f"{'condition':<20}{'protocol':<11}{'n':>3}{'PDR%':>8}{'delay ms':>10}{'NRL':>8}{'ctrl kB':>9}"
             f"{'choice%':>9}{'off-head%':>10}{'wall s':>8}"]
    for (lab, p), rs in sorted(groups.items()):
        dec = m(rs, "rso_dec")
        choice = 100 * m(rs, "rso_choice") / dec if dec and dec == dec else float("nan")
        off = 100 * m(rs, "rso_offHead") / dec if dec and dec == dec else float("nan")
        lines.append(f"{lab:<20}{p:<11}{len(rs):>3}{m(rs, 'pdr'):>8.2f}{m(rs, 'delay_ms'):>10.1f}{m(rs, 'nrl'):>8.2f}"
                     f"{m(rs, 'std_controlBytes') / 1000:>9.0f}{choice:>9.1f}{off:>10.1f}{m(rs, 'wall'):>8.1f}")
    if stage == "arp":
        lines += ["", arp_selection(rows, base)]
    if stage == "dev":
        lines += ["", dev_selection(rows, base)]
    if stage.startswith("test"):
        lines += [test_report(stage, rows)]
    if stage == "screen":
        lines += ["", screen_report(rows)]
    if stage in ("screen3", "screen4", "screen5"):
        refs = {"screen3": SCREEN3_REFERENCES, "screen4": SCREEN4_REFERENCES, "screen5": SCREEN5_REFERENCES}[stage]
        variants = {"screen3": SCREEN3_VARIANTS, "screen4": SCREEN4_VARIANTS, "screen5": SCREEN5_VARIANTS}[stage]
        extra = []
        for st_, names in refs.items():
            ref = os.path.join(RESULTS, st_, "runs.csv")
            if os.path.exists(ref):
                extra += [r for r in csv.DictReader(open(ref))
                          if "/" in r.get("label", "") and r["label"].split("/", 1)[1] in names]
        allnames = [n for v in refs.values() for n in v] + [n for n, _, _ in variants]
        lines += ["", f"references from earlier screenings (same seeds): {len(extra)} runs", "",
                  screen_report(rows + extra, allnames, "TVQ2-GREEDY", "TVQ5-M5S" if stage == "screen5" else variants[0][0]), "",
                  stop_rule(rows + extra, variants)]
    if stage == "screen2":
        ref = os.path.join(RESULTS, "screen", "runs.csv")
        extra = []
        if os.path.exists(ref):
            extra = [r for r in csv.DictReader(open(ref))
                     if "/" in r.get("label", "") and r["label"].split("/", 1)[1] in SCREEN2_REFERENCES]
        lines += ["", f"references from the first screening (same seeds): {len(extra)} runs", "",
                  screen_report(rows + extra, [n for n in SCREEN2_REFERENCES] + [n for n, _, _ in SCREEN2_VARIANTS],
                                "TVQ2")]
    txt = "\n".join(lines) + "\n"
    open(os.path.join(base, "summary.txt"), "w").write(txt)
    print(txt)


def arp_selection(rows, base):
    """Selection rule of the ARP setting (docs/DESIGN.md, Section 5): highest mean PDR over every protocol and
    condition; values within 0.5 points of the best are ranked by mean end-to-end delay (lowest first)."""
    import json
    by = {}
    for r in rows:
        if "pdr" in r:
            by.setdefault(float(r["arg_arpDead"]), []).append(r)
    out = ["ARP DeadTimeout (0 = ns-3 default 100 s): mean over protocols x channels x speeds x seeds",
           f"{'DeadTimeout':>12}{'n':>5}{'PDR%':>8}{'delay ms':>10}{'NRL':>8}" +
           "".join(f"{p + ' PDR':>13}" for p in BASE)]
    stats = {}
    for a, rs in sorted(by.items()):
        pdr = statistics.mean(float(r["pdr"]) for r in rs)
        dly = statistics.mean(float(r["delay_ms"]) for r in rs)
        nrl = statistics.mean(float(r["nrl"]) for r in rs)
        per = [statistics.mean(float(r["pdr"]) for r in rs if r["protocol"] == p) for p in BASE]
        stats[a] = (pdr, dly)
        out.append(f"{a:>12g}{len(rs):>5}{pdr:>8.2f}{dly:>10.1f}{nrl:>8.2f}" + "".join(f"{x:>13.2f}" for x in per))
    best = max(v[0] for v in stats.values())
    cand = sorted((v[1], a) for a, v in stats.items() if v[0] >= best - 0.5)
    chosen = cand[0][1]
    out.append(f"selected DeadTimeout: {chosen:g} s ({'ns-3 default' if chosen == 0 else 'arpDead'}); "
               f"candidates within 0.5 points of the best PDR: {[c[1] for c in cand]}")
    json.dump({"arpDead": chosen, "rule": arp_selection.__doc__.split(":", 1)[1].strip(),
               "stats": {str(a): {"pdr": v[0], "delay_ms": v[1]} for a, v in stats.items()}},
              open(os.path.join(base, "selection_arp.json"), "w"), indent=1)
    return "\n".join(out)


def test_report(stage, rows):
    """TEST tables: mean (95 % CI) per condition and protocol; paired Wilcoxon signed-rank test of H-SAQMAODV
    against every other configuration, Holm correction within the table."""
    from scipy.stats import wilcoxon
    import math
    rows = [r for r in rows if r.get("pdr") not in (None, "")]
    if stage == "test-t4":  # controls are paired with the T1 runs
        ref = os.path.join(RESULTS, "test-t1", "runs.csv")
        if os.path.exists(ref):
            rows += [r for r in csv.DictReader(open(ref)) if r.get("pdr") not in (None, "")
                     and r["label"].split("/", 1)[1] in ("H-SAQMAODV", "H-SAQMAODV+AR", "QMAODV", "AOMDV")]
    cond = lambda r: r["label"].split("/", 1)[0]
    var = lambda r: r["label"].split("/", 1)[1]
    names = []
    for r in rows:
        if var(r) not in names:
            names.append(var(r))
    conds = sorted({cond(r) for r in rows})
    out = []
    for metric, fmt in (("pdr", "{:.2f}"), ("delay_ms", "{:.1f}"), ("nrl", "{:.2f}")):
        out += ["", f"{metric} per condition: mean [95 % CI half-width]", f"{'condition':<10}" +
                "".join(f"{n:>22}" for n in names)]
        for c in conds:
            cells = []
            for n in names:
                v = [float(r[metric]) for r in rows if cond(r) == c and var(r) == n]
                if len(v) >= 2:
                    h = 1.96 * statistics.stdev(v) / math.sqrt(len(v))
                    cells.append(f"{fmt.format(statistics.mean(v))} [{h:.2f}]".rjust(22))
                else:
                    cells.append(f"{'-':>22}")
            out.append(f"{c:<10}" + "".join(cells))
    # paired tests on the PDR over all conditions and seeds
    key = lambda r: (cond(r), r["arg_run"])
    base = {key(r): float(r["pdr"]) for r in rows if var(r) == "H-SAQMAODV"}
    tests = []
    for n in names:
        if n == "H-SAQMAODV":
            continue
        pairs = [(cond(r), base[key(r)] - float(r["pdr"])) for r in rows if var(r) == n and key(r) in base]
        d = [x for _, x in pairs]
        if len(d) >= 5 and any(x != 0 for x in d):
            ch = [statistics.mean([x for c, x in pairs if c.startswith(k)] or [float("nan")]) for k in ("K0", "K1", "K2")]
            tests.append((n, statistics.mean(d), len(d), wilcoxon(d).pvalue, ch))
    tests.sort(key=lambda t: t[3])
    out += ["", "H-SAQMAODV minus configuration, PDR points (paired over conditions x seeds); Wilcoxon, Holm",
            f"{'configuration':<24}{'n':>5}{'mean diff':>11}{'p':>11}{'p Holm':>11}{'K0':>8}{'K1':>8}{'K2':>8}"]
    m = len(tests)
    adj, run = [], 0.0
    for i, t in enumerate(tests):
        run = max(run, min(1.0, (m - i) * t[3]))
        adj.append(run)
    for t, a in zip(tests, adj):
        out.append(f"{t[0]:<24}{t[2]:>5}{t[1]:>+11.2f}{t[3]:>11.2e}{a:>11.2e}" + "".join(f"{x:>+8.2f}" for x in t[4]))
    # diagnostics of the core protocols (route-selection opportunity, breaks, repair, refresh)
    out += ["", "diagnostics per configuration (core protocols; mean per run)",
            f"{'configuration':<24}{'choice%':>9}{'explore':>9}{'breaks':>9}{'RERR':>8}{'repair':>8}{'rep.ok%':>9}"
            f"{'refresh':>9}{'gated':>8}"]
    g = lambda rs, k: statistics.mean(float(r.get(k) or "nan") for r in rs)
    for n in names:
        rs = [r for r in rows if var(r) == n and r.get("rso_dec")]
        if not rs or n == "AODV":
            continue
        dec = g(rs, "rso_dec")
        ok = 100 * g(rs, "sa_repairOk") / g(rs, "sa_repairStart") if g(rs, "sa_repairStart") > 0 else float("nan")
        out.append(f"{n:<24}{100 * g(rs, 'rso_choice') / dec:>9.1f}{g(rs, 'rso_explore'):>9.0f}"
                   f"{g(rs, 'rso_linkBreaks'):>9.0f}{g(rs, 'rso_rerrSent'):>8.0f}{g(rs, 'sa_repairStart'):>8.0f}"
                   f"{ok:>9.1f}{g(rs, 'sa_refresh'):>9.0f}{g(rs, 'sa_refreshGated'):>8.0f}")
    return "\n".join(out)


def dev_selection(rows, base):
    """Selection rule of the DEV stage (docs/DESIGN.md, Section 6.11): highest mean PDR over the 90 runs of each
    candidate (S1, K0/K1/K2 x vmax 10/40/70, seeds 601-610); candidates within 0.3 points of the best are ranked by
    mean end-to-end delay (lowest first)."""
    import json
    rows = [r for r in rows if r.get("pdr") not in (None, "") and not r["label"].startswith("probe")]
    var = lambda r: r["label"].split("/", 1)[1]
    cond = lambda r: r["label"].split("/", 1)[0]
    out = ["DEV selection: mean over K0/K1/K2 x vmax 10/40/70 x seeds 601-610",
           f"{'candidate':<8}{'n':>4}{'PDR%':>8}{'delay ms':>10}{'NRL':>7}{'K0':>8}{'K1':>8}{'K2':>8}  attributes"]
    stats = {}
    for name, _, ra in DEV_CANDIDATES:
        rs = [r for r in rows if var(r) == name]
        if not rs:
            continue
        m = lambda k, rr=rs: statistics.mean(float(r[k]) for r in rr)
        ch = [statistics.mean(float(r["pdr"]) for r in rs if cond(r).startswith(k)) for k in ("K0", "K1", "K2")]
        stats[name] = (m("pdr"), m("delay_ms"), ra)
        out.append(f"{name:<8}{len(rs):>4}{m('pdr'):>8.2f}{m('delay_ms'):>10.1f}{m('nrl'):>7.2f}"
                   + "".join(f"{x:>8.2f}" for x in ch) + f"  {ra or '(preset)'}")
    best = max(v[0] for v in stats.values())
    cand = sorted((v[1], n) for n, v in stats.items() if v[0] >= best - DEV_PDR_TIE)
    chosen = cand[0][1]
    out.append(f"selected: {chosen} (candidates within {DEV_PDR_TIE} points of the best PDR, by delay: "
               f"{[c[1] for c in cand]})")
    json.dump({"selected": chosen, "protocol": "H-SAQMAODV", "routingAttrs": stats[chosen][2],
               "rule": dev_selection.__doc__.split(":", 1)[1].strip(),
               "stats": {n: {"pdr": v[0], "delay_ms": v[1], "routingAttrs": v[2]} for n, v in stats.items()}},
              open(os.path.join(base, "selection.json"), "w"), indent=1)
    return "\n".join(out)


def stop_rule(rows, variants=None):
    """Stop rule of the third screening (docs/DESIGN.md, Section 6.5)."""
    import math
    rows = [r for r in rows if r.get("pdr") not in (None, "")]
    var = lambda r: r["label"].split("/", 1)[1]
    key = lambda r: (r["label"].split("/", 1)[0], r["arg_run"])
    base = {key(r): float(r["pdr"]) for r in rows if var(r) == "TVQ2-GREEDY"}
    out, best = ["Stop rule: best new configuration - TVQ2-GREEDY (paired, 95 % CI) must be >= "
                 f"{STOP_RULE_POINTS} points"], None
    for n, _, _ in variants or SCREEN3_VARIANTS:
        d = [float(r["pdr"]) - base[key(r)] for r in rows if var(r) == n and key(r) in base]
        if len(d) < 2:
            continue
        m = statistics.mean(d)
        se = statistics.stdev(d) / math.sqrt(len(d))
        per = []
        for ch in ("K0", "K1", "K2"):
            dc = [float(r["pdr"]) - base[key(r)] for r in rows if var(r) == n and key(r) in base and
                  r["label"].startswith(ch)]
            per.append(f"{ch} {statistics.mean(dc):+.2f}" if dc else f"{ch} -")
        out.append(f"  {n:<10} {m:+.2f} [{m - 1.96 * se:+.2f}, {m + 1.96 * se:+.2f}]  " + "  ".join(per))
        if best is None or m > best[1]:
            best = (n, m)
    if best:
        out.append(f"best: {best[0]} ({best[1]:+.2f}) -> "
                   + ("PASS: carry it to DEV" if best[1] >= STOP_RULE_POINTS else
                      "STOP: TVI adds no meaningful gain over greedy Q-learning with local repair"))
    return "\n".join(out)


def screen_report(rows, names=None, refname="SA", internals=None):
    """Screening: each variant against the reference H-SAQMAODV configuration, paired by condition and seed."""
    rows = [r for r in rows if r.get("pdr") not in (None, "")]
    var = lambda r: r["label"].split("/", 1)[1]
    cond = lambda r: r["label"].split("/", 1)[0]
    ref = {(cond(r), r["arg_run"]): r for r in rows if var(r) == refname}
    names = names or [n for n, _, _ in SCREEN_VARIANTS]
    out = [f"Screening: mean over K0/K1/K2 x vmax 10/40/70 x 10 seeds; delta = variant - {refname} (paired)",
           f"{'variant':<12}{'n':>5}{'PDR%':>8}{'dPDR':>8}{'wins':>6}{'losses':>7}{'delay ms':>10}{'ctrl kB':>9}"]
    for n in names:
        rs = [r for r in rows if var(r) == n]
        if not rs:
            continue
        d = [float(r["pdr"]) - float(ref[(cond(r), r["arg_run"])]["pdr"]) for r in rs
             if (cond(r), r["arg_run"]) in ref]
        out.append(f"{n:<12}{len(rs):>5}{statistics.mean(float(r['pdr']) for r in rs):>8.2f}"
                   f"{(statistics.mean(d) if d else float('nan')):>8.2f}{sum(x > 0 for x in d):>6}"
                   f"{sum(x < 0 for x in d):>7}{statistics.mean(float(r['delay_ms']) for r in rs):>10.1f}"
                   f"{statistics.mean(float(r.get('std_controlBytes', 'nan')) for r in rs) / 1000:>9.0f}")
    out += ["", "PDR (%) per condition",
            f"{'condition':<10}" + "".join(f"{n:>12}" for n in names)]
    for c in sorted({cond(r) for r in rows}):
        cells = []
        for n in names:
            rs = [float(r["pdr"]) for r in rows if cond(r) == c and var(r) == n]
            cells.append(f"{statistics.mean(rs):>12.2f}" if rs else f"{'-':>12}")
        out.append(f"{c:<10}" + "".join(cells))
    out += ["", f"internals of {internals or refname} per condition (TVI, time share of the modes, events per run)",
            f"{'condition':<10}{'TVI':>7}{'GREEDY':>8}{'EXPLORE':>9}{'BYPASS':>8}{'switch':>8}{'refresh':>8}"
            f"{'gated':>8}{'ackRat':>8}{'repair':>8}{'rep.ok':>8}{'qKept':>8}{'qScal':>8}"]
    for c in sorted({cond(r) for r in rows}):
        rs = [r for r in rows if cond(r) == c and var(r) == (internals or refname)]
        if not rs:
            continue
        g = lambda k: statistics.mean(float(r.get("sa_" + k, "nan")) for r in rs)
        out.append(f"{c:<10}{g('tviMean'):>7.3f}{g('greedy'):>8.2f}{g('explore'):>9.2f}{g('bypass'):>8.2f}"
                   f"{g('switches'):>8.0f}{g('refresh'):>8.0f}{g('refreshGated'):>8.0f}{g('ackRatioMean'):>8.3f}"
                   f"{g('repairStart'):>8.0f}{g('repairOk'):>8.0f}{g('qKept'):>8.0f}{g('qScaledInit'):>8.0f}")
    return "\n".join(out)


def preflight(stage, jobs):
    """One short run (40 s, seed 999) of every distinct protocol configuration of the stage, before the stage
    itself: a configuration that crashes or prints no result stops the stage early (and saves VM time)."""
    seen, tasks = set(), []
    for p, lab, prm, ra, _ in runs_of(stage):
        if (p, ra, prm.get("mobility")) in seen:
            continue
        seen.add((p, ra, prm.get("mobility")))
        tasks.append(cmd_of(p, {**prm, "simTime": 40, "warmup": 10}, ra, 999))
    bad = []

    def one(c):
        r = subprocess.run(c, cwd=NS3, capture_output=True, text=True, preexec_fn=limit_memory)
        ok = r.returncode == 0 and any(l.count(",") == len(CSV_FIELDS) - 1 for l in r.stdout.splitlines())
        return c, ok, r.stderr[-1500:]

    with ThreadPoolExecutor(max_workers=jobs) as ex:
        for c, ok, err in ex.map(one, tasks):
            print(("ok    " if ok else "FAILED") + " " + " ".join(x for x in c if x.startswith(("--protocol", "--routingAttrs"))),
                  flush=True)
            if not ok:
                bad.append(err)
    for e in bad:
        print("---- stderr ----\n" + e)
    print(f"preflight: {len(tasks) - len(bad)}/{len(tasks)} configurations ok")
    return 0 if not bad else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", required=True, choices=list(SEEDS))
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--summary", action="store_true")
    ap.add_argument("--preflight", action="store_true")
    a = ap.parse_args()
    base = os.path.join(RESULTS, a.stage)
    raw = os.path.join(base, "raw")
    os.makedirs(raw, exist_ok=True)
    if a.summary:
        return summary(a.stage)
    if a.preflight:
        sys.exit(preflight(a.stage, a.jobs))
    jobs = runs_of(a.stage)
    done = sum(os.path.exists(os.path.join(raw, key_of(p, l, ra, s) + ".txt")) for p, l, _, ra, s in jobs)
    print(f"stage {a.stage}: {len(jobs)} runs, {done} done")
    if a.list:
        return
    if not os.path.exists(BIN):
        sys.exit(f"binary missing: {BIN} (run hsaqmaodv-build.sh)")
    rev = commit()
    t0, n, fails = time.time(), 0, 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futs = [ex.submit(run_one, j, raw, rev) for j in jobs]
        for f in as_completed(futs):
            try:
                _, rc = f.result()
            except Exception as e:  # a runner error is systematic: stop instead of running the rest for nothing
                print(f"RUNNER ERROR: {e!r}; cancelling the remaining runs", flush=True)
                ex.shutdown(wait=True, cancel_futures=True)
                sys.exit(5)
            n += 1
            fails += bool(rc)
            if n % max(1, len(jobs) // 20) == 0 or n == len(jobs):
                el = time.time() - t0
                print(f"[{time.strftime('%H:%M:%S')}] {n}/{len(jobs)} done, {fails} failed, "
                      f"elapsed {el / 60:.1f} min", flush=True)


if __name__ == "__main__":
    main()
