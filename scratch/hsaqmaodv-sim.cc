/*
 * hsaqmaodv-sim.cc -- FANET scenario of the H-SAQMAODV project (one binary for every compared protocol).
 *
 *   ./build/scratch/ns3.48-hsaqmaodv-sim-optimized --protocol=AOMDV --hello=1 --mobility=rwp3d --nUav=30 \
 *       --vmax=30 --totalLoad=61.035 --channel=range --simTime=200 --warmup=30 --run=1
 *
 * --hello=1|0 is a scenario-wide switch: it sets EnableHello of whichever routing protocol is selected (AODV or the
 * multipath core), so that every protocol of a comparison runs with the same neighbour-sensing mechanism.
 * Default 1 (the ns-3 default of both modules). An explicit EnableHello in --routingAttrs is not allowed.
 *
 * Output: "# ..." metric lines, one CSV line (see hsaqmaodv-core.h), "# HELLO on=..." and "# RSO" (route-selection
 * opportunity of the multipath protocols: data decisions, decisions with >= 2 valid paths, off-head choices).
 */
#include "ns3/aodv-module.h"
#include "ns3/hsaqmaodv-module.h"

#include "hsaqmaodv-core.h"
#include "hsaqmaodv-presets.h"

#include <cstring>
#include <string>
#include <vector>

static bool g_hello = true; ///< scenario-wide Hello switch (--hello)

static std::unique_ptr<Ipv4RoutingHelper>
MakeRouting(const std::string& proto, const AttrList& attrs)
{
    for (const auto& kv : attrs)
        if (kv.first == "EnableHello")
            NS_FATAL_ERROR("use --hello=1|0 instead of EnableHello in --routingAttrs");
    AttrList all;
    all.emplace_back("EnableHello", g_hello ? "true" : "false");
    if (proto == "AODV")
    {
        all.insert(all.end(), attrs.begin(), attrs.end());
        return Make<AodvHelper>(all);
    }
    HsaAttrs pre;
    if (!HsaPreset(proto, pre))
        NS_FATAL_ERROR("Unknown protocol: " << proto);
    all.insert(all.end(), pre.begin(), pre.end());
    all.insert(all.end(), attrs.begin(), attrs.end()); // attributes given with --routingAttrs win
    return Make<HsaqmaodvHelper>(all);
}

int
main(int argc, char* argv[])
{
    // --hello is consumed here; every other argument goes to the common scenario body
    std::vector<char*> args;
    for (int i = 0; i < argc; ++i)
    {
        if (i > 0 && std::strncmp(argv[i], "--hello=", 8) == 0)
        {
            const std::string v = argv[i] + 8;
            if (v != "0" && v != "1")
                NS_FATAL_ERROR("--hello must be 0 or 1");
            g_hello = (v == "1");
            continue;
        }
        args.push_back(argv[i]);
    }
    int rc = FanetMain(int(args.size()), args.data(), "AOMDV", &MakeRouting);
    using RP = hsaqmaodv::RoutingProtocol;
    std::cout << "# HELLO on=" << (g_hello ? 1 : 0) << std::endl;
    std::cout << "# RSO dec=" << RP::s_dataDec << " choice=" << RP::s_selTotal + RP::s_headChoice
              << " offHead=" << RP::s_selNonHead << " qUpd=" << RP::s_qUpd << " explore=" << RP::s_qExplore
              << " linkBreaks=" << RP::s_linkBreaks << " rerrSent=" << RP::s_rerrSent << std::endl;
    const uint64_t ticks = RP::s_modeTicks[0] + RP::s_modeTicks[1] + RP::s_modeTicks[2];
    std::cout << "# SA tviMean=" << (ticks ? RP::s_tviSum / ticks : 0.0)
              << " greedy=" << (ticks ? double(RP::s_modeTicks[0]) / ticks : 0.0)
              << " explore=" << (ticks ? double(RP::s_modeTicks[1]) / ticks : 0.0)
              << " bypass=" << (ticks ? double(RP::s_modeTicks[2]) / ticks : 0.0) << " switches=" << RP::s_modeSwitches
              << " lifeScaled=" << RP::s_lifeScaled << " refresh=" << RP::s_refresh
              << " repairStart=" << RP::s_repairStart << " repairOk=" << RP::s_repairOk
              << " repairFail=" << RP::s_repairFail << " repairQueued=" << RP::s_repairQueued
              << " repairFlushed=" << RP::s_repairFlushed << " salvage=" << RP::s_salvage
              << " discOverride=" << RP::s_discOverride << " refreshGated=" << RP::s_refreshGated
              << " qKept=" << RP::s_qKept << " qScaledInit=" << RP::s_qScaledInit
              << " ackRatioMean=" << (ticks ? RP::s_ackRatioSum / ticks : 0.0) << std::endl;
    const uint64_t hd = RP::s_hqaDecisions[0] + RP::s_hqaDecisions[1] + RP::s_hqaDecisions[2];
    std::cout << "# HQA evaluations=" << RP::s_hqaEvaluations
              << " qMode=" << (hd ? double(RP::s_hqaDecisions[0]) / hd : 0.0)
              << " mixed=" << (hd ? double(RP::s_hqaDecisions[1]) / hd : 0.0)
              << " aodvMode=" << (hd ? double(RP::s_hqaDecisions[2]) / hd : 0.0) << std::endl;
    return rc;
}
