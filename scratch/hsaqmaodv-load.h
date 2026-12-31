/*
 * hsaqmaodv-load.h -- passive load-distribution diagnostics, printed as one "# LOAD" line.
 * Nothing here draws random numbers, changes a packet or reorders existing events (the only scheduled event, the
 * queue sample of the QL-AODV scenario, reads queue lengths): the runs stay identical.
 *
 *   fwdGini, fwdMaxShare, fwdTop10Share   distribution of data forwards over the nodes (non-source transmissions)
 *   fwdNodes                              nodes that forwarded at least one data packet
 *   maxQueueMean                          mean over the samples of the largest MAC queue among the UAVs
 *   macDropQueue, macDropRetry            data MPDUs dropped at the queue (enqueue failure, lifetime) / retry limit
 */
#ifndef HSAQMAODV_LOAD_H
#define HSAQMAODV_LOAD_H

#include "ns3/wifi-module.h"

#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace pmqload
{
static std::map<uint32_t, uint64_t> g_fwd, g_fwdWarm; // node id -> data forwards
static double g_sumMaxQ = 0.0;
static uint64_t g_nMaxQ = 0;
static std::function<void()> g_warmHook; // e.g. snapshot of protocol counters at the warm-up
// packet trajectories (check C14): IPv4 transmissions of every data packet by node; a packet transmitted again by a
// node it has left before is a loop revisit, a packet transmitted twice in a row by the same node a local repeat
static std::unordered_map<uint64_t, std::vector<uint32_t>> g_traj;
static uint64_t g_trajPkts = 0, g_trajRevisit = 0, g_trajRepeat = 0, g_trajLoopPkts = 0, g_ttlDrops = 0;
static uint64_t g_trajPktsW = 0, g_trajRevisitW = 0, g_trajRepeatW = 0, g_trajLoopPktsW = 0, g_ttlDropsW = 0;

inline void
CountDataTx(uint64_t uid, uint32_t nodeId)
{
    auto& v = g_traj[uid];
    if (v.empty())
        ++g_trajPkts;
    else if (v.back() == nodeId)
        ++g_trajRepeat;
    else if (std::find(v.begin(), v.end(), nodeId) != v.end())
    {
        if (std::find(v.begin(), v.end() - 1, nodeId) != v.end() - 1)
        {
            ++g_trajRevisit;
            bool first = true;
            for (size_t i = 0; i + 1 < v.size() && first; ++i)
                for (size_t j = i + 1; j < v.size() && first; ++j)
                    if (v[i] == v[j] && v[j - 1] != v[j])
                        first = false;
            if (first)
                ++g_trajLoopPkts;
        }
    }
    v.push_back(nodeId);
}

inline void
CountTtlDrop()
{
    ++g_ttlDrops;
}
static uint64_t g_dropQueue = 0, g_dropRetry = 0, g_dropQueueWarm = 0, g_dropRetryWarm = 0;

inline void
CountForward(uint32_t nodeId)
{
    ++g_fwd[nodeId];
}

inline void
CountDrop(ns3::WifiMacDropReason r)
{
    if (r == ns3::WIFI_MAC_DROP_REACHED_RETRY_LIMIT)
        ++g_dropRetry;
    else
        ++g_dropQueue;
}

/// one queue sample: q = MAC queue lengths of the UAVs alive at this instant
inline void
SampleQueues(const std::vector<uint32_t>& q)
{
    if (q.empty())
        return;
    g_sumMaxQ += *std::max_element(q.begin(), q.end());
    ++g_nMaxQ;
}

inline void
Warmup()
{
    g_fwdWarm = g_fwd; // queue samples start at the warm-up in hsaqmaodv-core.h
    g_trajPktsW = g_trajPkts;
    g_trajRevisitW = g_trajRevisit;
    g_trajRepeatW = g_trajRepeat;
    g_trajLoopPktsW = g_trajLoopPkts;
    g_ttlDropsW = g_ttlDrops;
    if (g_warmHook)
        g_warmHook();
    g_dropQueueWarm = g_dropQueue;
    g_dropRetryWarm = g_dropRetry;
}

/// @param nNodes number of nodes over which forwards are distributed (zeros included)
inline void
Print(uint32_t nNodes)
{
    std::vector<double> v(nNodes, 0.0);
    for (const auto& kv : g_fwd)
    {
        auto w = g_fwdWarm.find(kv.first);
        double c = double(kv.second - (w == g_fwdWarm.end() ? 0 : w->second));
        if (kv.first < nNodes)
            v[kv.first] = c;
    }
    std::sort(v.begin(), v.end());
    double tot = std::accumulate(v.begin(), v.end(), 0.0), gini = 0.0, top = 0.0;
    uint32_t used = 0;
    for (size_t i = 0; i < v.size(); ++i)
    {
        gini += (2.0 * (i + 1) - v.size() - 1) * v[i];
        used += v[i] > 0;
    }
    size_t k = std::max<size_t>(1, (v.size() + 9) / 10);
    for (size_t i = v.size() - std::min(k, v.size()); i < v.size(); ++i)
        top += v[i];
    std::cout << "# LOAD fwdTotal=" << tot << " fwdNodes=" << used
              << " fwdGini=" << (tot > 0 && v.size() > 1 ? gini / (v.size() * tot) : 0.0)
              << " fwdMaxShare=" << (tot > 0 ? v.back() / tot : 0.0)
              << " fwdTop10Share=" << (tot > 0 ? top / tot : 0.0)
              << " maxQueueMean=" << (g_nMaxQ ? g_sumMaxQ / g_nMaxQ : 0.0)
              << " macDropQueue=" << g_dropQueue - g_dropQueueWarm << " macDropRetry=" << g_dropRetry - g_dropRetryWarm
              << std::endl;
    std::cout << "# TRAJ pkts=" << g_trajPkts - g_trajPktsW << " loopRevisits=" << g_trajRevisit - g_trajRevisitW
              << " loopPkts=" << g_trajLoopPkts - g_trajLoopPktsW << " localRepeats=" << g_trajRepeat - g_trajRepeatW
              << " ttlDrops=" << g_ttlDrops - g_ttlDropsW << std::endl;
}
} // namespace pmqload

#endif
