# H-SAQMAODV: hybrid Q-learning and self-adaptive route maintenance multipath routing for UAV-enabled ad hoc IoT networks

Code, scenario definitions, raw outputs and analysis scripts of the study

> T.-H. Le, K. Tran Thi-Minh, and H.-D. Ngo, "H-SAQMAODV: a hybrid Q-learning and self-adaptive route maintenance
> multipath routing protocol for UAV-enabled ad hoc IoT networks," submitted to *Bulletin of Electrical Engineering
> and Informatics*.

Simulator: ns-3.48. Licence: GPL-2.0 (the multipath core derives from the ns-3 AODV module).

## Content

| Path | Content |
|---|---|
| `src/hsaqmaodv/` | common multipath core (AOMDV route discovery and maintenance) and the path-selection and maintenance mechanisms of every compared multipath protocol (attributes, all off by default) |
| `scratch/hsaqmaodv-sim.cc` | FANET scenario; one binary for every protocol (`--protocol=AODV\|AOMDV\|PMAODV\|QMAODV\|HQA-R\|H-SAQMAODV`) |
| `scratch/hsaqmaodv-presets.h` | protocol definitions (attributes) |
| `scratch/hsaqmaodv-core.h`, `-channel.h`, `-load.h` | scenario body, channels K0/K1/K2, diagnostics |
| `ns3-patches/` | patch applied to ns-3.48 (energy model) |
| `tools/hsaqmaodv-build.sh`, `hsaqmaodv-stage.sh`, `hsaqmaodv-run.py` | build, run one stage, summarise |
| `tools/paper/stats.py`, `figs.py` | statistics, tables and figures of the manuscript |
| `results/<stage>/` | `runs.csv` (one line per run), `summary.txt`, `stage.log` of every stage |
| `results/raw/` | archives of the raw simulator outputs of every stage |
| `results/selection.json` | configuration selected in the DEV stage |
| `results/manifest.csv` | one line per run of every stage (stage, label, protocol, seed, attributes, commit, exit code, PDR) |
| `docs/DESIGN.md` | protocol and evaluation design, screening and selection decisions, results |

## Evaluation stages and seeds

Screening, selection and test use disjoint seeds; the configuration was frozen before the first test run.

| Stage | Seeds | Purpose |
|---|---|---|
| `check`, `arp` | 901-902, 801-805 | simulator settings (Hello, ARP), chosen on the baselines only |
| `screen` ... `screen5` | 501-510 | screening of the mechanisms (DESIGN.md, Sections 6.1-6.10) |
| `dev` | 601-610 | selection among three declared candidates (Section 6.11-6.12) |
| `test-t1` ... `test-t4` | 701-730 / 701-710 | results of the manuscript (Section 7) |
| `supp` | 701-730 / 701-710 | supplementary controls and robustness checks after the test, frozen code (Section 7.2) |
| `supp2a`, `supp2b`, `supp2c` | 701-730 / 711-730 | second supplementary set: EWMA-LR, ARP 100 s, dense-network controls, density and load to 30 seeds (Section 7.3) |

During screening the protocol was called TVQ-MAODV; the labels of those rounds are kept as recorded. The code in this
repository is identical to the frozen configuration used for the test stages (development commit `d72d4be`).

## Reproducing the tables and figures (no simulation needed)

```bash
pip install numpy scipy matplotlib
python3 tools/paper/stats.py results/      # Tables 4-6
python3 tools/paper/stats2.py results/     # seed-level tests, TOST, delay percentiles, density diagnostics
python3 tools/paper/supp.py results/       # supplementary experiments
python3 tools/paper/supp2a.py results/     # EWMA-LR, ARP 100 s, dense-network controls
python3 tools/paper/dens30.py results/     # density, 30 seeds
python3 tools/paper/load30.py results/     # load, 30 seeds
python3 tools/paper/fig3diff.py results/ . # Figure 3 (paired differences)
python3 tools/paper/figs.py results/ .
```

## Rerunning the simulations

Linux with git, CMake, Ninja, a C++17 compiler and Python 3 with NumPy and SciPy.

```bash
git clone <this repository> ~/hsaqmaodv-repo
export HSA_REPO=~/hsaqmaodv-repo HSA_HOME=~/hsaqmaodv-work HSA_NS3=~/hsaqmaodv-work/ns-3
NO_POWEROFF=1 bash ~/hsaqmaodv-repo/tools/hsaqmaodv-stage.sh test-t1
```

The build script clones ns-3.48, applies `ns3-patches/` and builds the scenario. The stage script runs every
simulation of the stage in parallel (one per CPU), then writes `runs.csv` and `summary.txt` under
`$HSA_HOME/results/<stage>/`. Without `NO_POWEROFF=1` it powers the machine off at the end, as on the cloud host used
for the study (docs/VM.md). Run `test-t1` before `test-t4`, which is paired with it. On 8 CPUs the four test stages
take about 11 hours.

The exact command line of every run is recorded in the first line (`# CMD`) of its raw output in `results/raw/`.

Author: Trong-Hien Le
