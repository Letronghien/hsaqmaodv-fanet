# hsaqmaodv-env.sh -- paths of the H-SAQMAODV project on the VM (sourced by the other tools).
HSA_REPO=${HSA_REPO:-$HOME/tvqmaodv-repo}          # git clone (only git pull, never edited by hand)
HSA_HOME=${HSA_HOME:-$HOME/tvqmaodv-fanet}         # work area: ns-3 tree + results (never in git)
HSA_NS3=${HSA_NS3:-$HSA_HOME/ns-3-tvqmaodv}        # isolated ns-3.48 tree
HSA_RESULTS=${HSA_RESULTS:-$HSA_HOME/results}
NS3_TAG=${NS3_TAG:-ns-3.48}
HSA_BASE_MODULES=${HSA_BASE_MODULES:-"aodv;applications;energy;flow-monitor;internet;mobility;network;propagation;wifi"}
HSA_BIN=${HSA_BIN:-$HSA_NS3/build/scratch/ns3.48-hsaqmaodv-sim-optimized}
