/*
 * hsaqmaodv-presets.h -- the compared protocols on the common multipath core (module hsaqmaodv).
 * Every multipath protocol uses the same route discovery and maintenance (AOMDV, node-disjoint,
 * MaxPaths 3, PrimAltPathLenDiff 1) and differs only in the attributes below.
 *
 *   AOMDV       PathSelection=Head           data packets take the head path
 *   PMAODV      PathSelection=Probabilistic  p ~ 1/hop count at every node and packet (PMAODV-k: MaxPaths = k)
 *   QMAODV      PathSelection=QLearning      epsilon-greedy on Q(dst, next hop), MAC ACK + one-hop delay reward
 *   HQA-R       PathSelection=HQA            re-implementation of HQA (Sun et al., 2025) on the core
 *   H-SAQMAODV  PathSelection=SA             exploitation of the learnt Q values and local repair (R3); the
 *                                            self-adaptive route-set refresh (R2) is a switch (DEV, Section 6.12)
 *
 * AODV (ns-3.48 module aodv) is selected in hsaqmaodv-sim.cc. Variants and controls (ablations, fixed modes,
 * AOMDV with local repair or salvage) are the presets plus --routingAttrs.
 */
#ifndef HSAQMAODV_PRESETS_H
#define HSAQMAODV_PRESETS_H

#include <string>
#include <utility>
#include <vector>

using HsaAttrs = std::vector<std::pair<std::string, std::string>>;

/// @return true and the attributes if proto names a protocol on the common core
static bool
HsaPreset(const std::string& proto, HsaAttrs& out)
{
    out.clear();
    if (proto == "AOMDV")
        return true;
    if (proto == "PMAODV")
    {
        out = {{"PathSelection", "Probabilistic"}};
        return true;
    }
    if (proto.rfind("PMAODV-", 0) == 0 && proto.size() > 7)
    {
        out = {{"PathSelection", "Probabilistic"}, {"MaxPaths", proto.substr(7)}};
        return true;
    }
    if (proto == "QMAODV")
    {
        out = {{"PathSelection", "QLearning"}};
        return true;
    }
    if (proto == "HQA-R")
    {
        out = {{"PathSelection", "HQA"}};
        return true;
    }
    if (proto == "H-SAQMAODV")
    {
        // configuration selected in the DEV stage (docs/DESIGN.md, Section 6.12; results/selection.json): candidate
        // SA-A, exploitation of the learnt values + local repair. The self-adaptive route-set refresh (candidates
        // SA-B/SA-C) is available as a variant: ProactiveRefresh=true;RefreshHoldoff=2s;RefreshTvi=0.10;
        // RefreshAckThreshold=0.95
        out = {{"PathSelection", "SA"}, {"FixedMode", "GREEDY"}, {"TviMemory", "3s"}, {"LocalRepair", "true"}};
        return true;
    }
    return false;
}

#endif
