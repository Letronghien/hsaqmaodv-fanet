/*
 * Copyright (c) 2009 IITP RAS
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Based on
 *      NS-2 AODV model developed by the CMU/MONARCH group and optimized and
 *      tuned by Samir Das and Mahesh Marina, University of Cincinnati;
 *
 *      AODV-UU implementation by Erik Nordström of Uppsala University
 *      https://web.archive.org/web/20100527072022/http://core.it.uu.se/core/index.php/AODV-UU
 *
 * Authors: Elena Buchatskaia <borovkovaes@iitp.ru>
 *          Pavel Boyko <boyko@iitp.ru>
 *
 * AOMDV: this file started as a copy of the ns-3.48 aodv module; the multipath logic is a
 * port of the ns-2.35 AOMDV reference code (M. K. Marina, S. R. Das). See
 * H-SAQMAODV project: module hsaqmaodv (common multipath core of every compared protocol).
 */

#include "hsaqmaodv-routing-protocol.h"

#include "ns3/basic-energy-source.h"
#include "ns3/energy-source-container.h"

#include "ns3/adhoc-wifi-mac.h"
#include "ns3/boolean.h"
#include "ns3/double.h"
#include "ns3/inet-socket-address.h"
#include "ns3/llc-snap-header.h"
#include "ns3/log.h"
#include "ns3/pointer.h"
#include "ns3/random-variable-stream.h"
#include "ns3/string.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/udp-header.h"
#include "ns3/udp-l4-protocol.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/wifi-mpdu.h"
#include "ns3/wifi-net-device.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <cstring>
#include <limits>

#undef NS_LOG_APPEND_CONTEXT
#define NS_LOG_APPEND_CONTEXT                                                                      \
    if (m_ipv4)                                                                                    \
    {                                                                                              \
        std::clog << "[node " << m_ipv4->GetObject<Node>()->GetId() << "] ";                       \
    }

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("HsaqmaodvRoutingProtocol");

namespace hsaqmaodv
{
NS_OBJECT_ENSURE_REGISTERED(RoutingProtocol);

/// UDP Port for AOMDV control traffic
const uint32_t RoutingProtocol::AOMDV_PORT = 654;

/**
 * @ingroup hsaqmaodv
 * @brief Tag used by AOMDV implementation
 */
class DeferredRouteOutputTag : public Tag
{
  public:
    /**
     * @brief Constructor
     * @param o the output interface
     */
    DeferredRouteOutputTag(int32_t o = -1)
        : Tag(),
          m_oif(o)
    {
    }

    /**
     * @brief Get the type ID.
     * @return the object TypeId
     */
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::hsaqmaodv::DeferredRouteOutputTag")
                                .SetParent<Tag>()
                                .SetGroupName("Hsaqmaodv")
                                .AddConstructor<DeferredRouteOutputTag>();
        return tid;
    }

    TypeId GetInstanceTypeId() const override
    {
        return GetTypeId();
    }

    /**
     * @brief Get the output interface
     * @return the output interface
     */
    int32_t GetInterface() const
    {
        return m_oif;
    }

    /**
     * @brief Set the output interface
     * @param oif the output interface
     */
    void SetInterface(int32_t oif)
    {
        m_oif = oif;
    }

    uint32_t GetSerializedSize() const override
    {
        return sizeof(int32_t);
    }

    void Serialize(TagBuffer i) const override
    {
        i.WriteU32(m_oif);
    }

    void Deserialize(TagBuffer i) override
    {
        m_oif = i.ReadU32();
    }

    void Print(std::ostream& os) const override
    {
        os << "DeferredRouteOutputTag: output interface = " << m_oif;
    }

  private:
    /// Positive if output device is fixed in RouteOutput
    int32_t m_oif;
};

NS_OBJECT_ENSURE_REGISTERED(DeferredRouteOutputTag);

/**
 * \ingroup hsaqmaodv
 * (destination, next hop, decision time) of a data packet routed by the Q-policy, local to the node
 * that chose the next hop (the MAC outcome of the frame is credited to that choice).
 */
class QChoiceTag : public Tag
{
  public:
    QChoiceTag(Ipv4Address dst = Ipv4Address(), Ipv4Address nh = Ipv4Address(), Time t = Seconds(0),
               bool head = false, uint8_t hops = 0)
        : m_dst(dst),
          m_nh(nh),
          m_t(t),
          m_head(head),
          m_hops(hops)
    {
    }
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::hsaqmaodv::QChoiceTag")
                                .SetParent<Tag>()
                                .SetGroupName("Hsaqmaodv")
                                .AddConstructor<QChoiceTag>();
        return tid;
    }
    TypeId GetInstanceTypeId() const override { return GetTypeId(); }
    uint32_t GetSerializedSize() const override { return 18; }
    void Serialize(TagBuffer i) const override
    {
        i.WriteU32(m_dst.Get());
        i.WriteU32(m_nh.Get());
        i.WriteU64(uint64_t(m_t.GetTimeStep()));
        i.WriteU8(m_head ? 1 : 0);
        i.WriteU8(m_hops);
    }
    void Deserialize(TagBuffer i) override
    {
        m_dst = Ipv4Address(i.ReadU32());
        m_nh = Ipv4Address(i.ReadU32());
        m_t = TimeStep(int64_t(i.ReadU64()));
        m_head = i.ReadU8() != 0;
        m_hops = i.ReadU8();
    }
    void Print(std::ostream& os) const override { os << "QChoiceTag dst=" << m_dst << " nh=" << m_nh; }
    Ipv4Address m_dst; ///< destination
    Ipv4Address m_nh;  ///< next hop chosen
    Time m_t;          ///< decision time
    bool m_head;       ///< the chosen path was the head path
    uint8_t m_hops;    ///< hop count of the chosen path
};
NS_OBJECT_ENSURE_REGISTERED(QChoiceTag);

/// marks a data frame already retransmitted by salvage (R4), local, never on air
class SalvageTag : public Tag
{
  public:
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::hsaqmaodv::SalvageTag")
                                .SetParent<Tag>()
                                .SetGroupName("Hsaqmaodv")
                                .AddConstructor<SalvageTag>();
        return tid;
    }
    TypeId GetInstanceTypeId() const override { return GetTypeId(); }
    uint32_t GetSerializedSize() const override { return 0; }
    void Serialize(TagBuffer) const override {}
    void Deserialize(TagBuffer) override {}
    void Print(std::ostream& os) const override { os << "SalvageTag"; }
};
NS_OBJECT_ENSURE_REGISTERED(SalvageTag);

/// marks AOMDV control packets of this node (local, never on air)
class AomdvCtrlTag : public Tag
{
  public:
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::hsaqmaodv::AomdvCtrlTag")
                                .SetParent<Tag>()
                                .SetGroupName("Hsaqmaodv")
                                .AddConstructor<AomdvCtrlTag>();
        return tid;
    }
    TypeId GetInstanceTypeId() const override { return GetTypeId(); }
    uint32_t GetSerializedSize() const override { return 0; }
    void Serialize(TagBuffer) const override {}
    void Deserialize(TagBuffer) override {}
    void Print(std::ostream& os) const override { os << "AomdvCtrlTag"; }
};
NS_OBJECT_ENSURE_REGISTERED(AomdvCtrlTag);

//-----------------------------------------------------------------------------
RoutingProtocol::RoutingProtocol()
    : m_rreqRetries(2),
      m_ttlStart(1),
      m_ttlIncrement(2),
      m_ttlThreshold(7),
      m_timeoutBuffer(2),
      m_rreqRateLimit(10),
      m_rerrRateLimit(10),
      m_activeRouteTimeout(Seconds(3)),
      m_netDiameter(35),
      m_nodeTraversalTime(MilliSeconds(40)),
      m_netTraversalTime(Time((2 * m_netDiameter) * m_nodeTraversalTime)),
      m_pathDiscoveryTime(Time(2 * m_netTraversalTime)),
      m_myRouteTimeout(Time(2 * std::max(m_pathDiscoveryTime, m_activeRouteTimeout))),
      m_helloInterval(Seconds(1)),
      m_allowedHelloLoss(2),
      m_deletePeriod(Time(5 * std::max(m_activeRouteTimeout, m_helloInterval))),
      m_nextHopWait(m_nodeTraversalTime + MilliSeconds(10)),
      m_blackListTimeout(Time(m_rreqRetries * m_netTraversalTime)),
      m_maxQueueLen(64),
      m_maxQueueTime(Seconds(30)),
      m_destinationOnly(false),
      m_gratuitousReply(true),
      m_enableHello(false),
      m_routingTable(m_deletePeriod),
      m_queue(m_maxQueueLen, m_maxQueueTime),
      m_requestId(0),
      m_seqNo(2),
      m_rreqIdCache(m_pathDiscoveryTime),
      m_dpd(m_pathDiscoveryTime),
      m_nb(m_helloInterval),
      m_rreqCount(0),
      m_rerrCount(0),
      m_htimer(Timer::CANCEL_ON_DESTROY),
      m_rreqRateLimitTimer(Timer::CANCEL_ON_DESTROY),
      m_rerrRateLimitTimer(Timer::CANCEL_ON_DESTROY),
      m_lastBcastTime(),
      m_maxPaths(3),
      m_primAltPathLenDiff(1)
{
    m_nb.SetCallback(MakeCallback(&RoutingProtocol::HandleLinkFailure, this));
}

TypeId
RoutingProtocol::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::hsaqmaodv::RoutingProtocol")
            .SetParent<Ipv4RoutingProtocol>()
            .SetGroupName("Hsaqmaodv")
            .AddConstructor<RoutingProtocol>()
            .AddAttribute("HelloInterval",
                          "HELLO messages emission interval.",
                          TimeValue(Seconds(1)),
                          MakeTimeAccessor(&RoutingProtocol::m_helloInterval),
                          MakeTimeChecker())
            .AddAttribute("TtlStart",
                          "Initial TTL value for RREQ.",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlStart),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TtlIncrement",
                          "TTL increment for each attempt using the expanding ring search for RREQ "
                          "dissemination.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlIncrement),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TtlThreshold",
                          "Maximum TTL value for expanding ring search, TTL = NetDiameter is used "
                          "beyond this value.",
                          UintegerValue(7),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlThreshold),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TimeoutBuffer",
                          "Provide a buffer for the timeout.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_timeoutBuffer),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("RreqRetries",
                          "Maximum number of retransmissions of RREQ to discover a route",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_rreqRetries),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RreqRateLimit",
                          "Maximum number of RREQ per second.",
                          UintegerValue(10),
                          MakeUintegerAccessor(&RoutingProtocol::m_rreqRateLimit),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RerrRateLimit",
                          "Maximum number of RERR per second.",
                          UintegerValue(10),
                          MakeUintegerAccessor(&RoutingProtocol::m_rerrRateLimit),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("NodeTraversalTime",
                          "Conservative estimate of the average one hop traversal time for packets "
                          "and should include "
                          "queuing delays, interrupt processing times and transfer times.",
                          TimeValue(MilliSeconds(40)),
                          MakeTimeAccessor(&RoutingProtocol::m_nodeTraversalTime),
                          MakeTimeChecker())
            .AddAttribute(
                "NextHopWait",
                "Period of our waiting for the neighbour's RREP_ACK = 10 ms + NodeTraversalTime",
                TimeValue(MilliSeconds(50)),
                MakeTimeAccessor(&RoutingProtocol::m_nextHopWait),
                MakeTimeChecker())
            .AddAttribute("ActiveRouteTimeout",
                          "Period of time during which the route is considered to be valid",
                          TimeValue(Seconds(3)),
                          MakeTimeAccessor(&RoutingProtocol::m_activeRouteTimeout),
                          MakeTimeChecker())
            .AddAttribute("MyRouteTimeout",
                          "Value of lifetime field in RREP generating by this node = 2 * "
                          "max(ActiveRouteTimeout, PathDiscoveryTime)",
                          TimeValue(Seconds(11.2)),
                          MakeTimeAccessor(&RoutingProtocol::m_myRouteTimeout),
                          MakeTimeChecker())
            .AddAttribute("BlackListTimeout",
                          "Time for which the node is put into the blacklist = RreqRetries * "
                          "NetTraversalTime",
                          TimeValue(Seconds(5.6)),
                          MakeTimeAccessor(&RoutingProtocol::m_blackListTimeout),
                          MakeTimeChecker())
            .AddAttribute("DeletePeriod",
                          "DeletePeriod is intended to provide an upper bound on the time for "
                          "which an upstream node A "
                          "can have a neighbor B as an active next hop for destination D, while B "
                          "has invalidated the route to D."
                          " = 5 * max (HelloInterval, ActiveRouteTimeout)",
                          TimeValue(Seconds(15)),
                          MakeTimeAccessor(&RoutingProtocol::m_deletePeriod),
                          MakeTimeChecker())
            .AddAttribute("NetDiameter",
                          "Net diameter measures the maximum possible number of hops between two "
                          "nodes in the network",
                          UintegerValue(35),
                          MakeUintegerAccessor(&RoutingProtocol::m_netDiameter),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "NetTraversalTime",
                "Estimate of the average net traversal time = 2 * NodeTraversalTime * NetDiameter",
                TimeValue(Seconds(2.8)),
                MakeTimeAccessor(&RoutingProtocol::m_netTraversalTime),
                MakeTimeChecker())
            .AddAttribute(
                "PathDiscoveryTime",
                "Estimate of maximum time needed to find route in network = 2 * NetTraversalTime",
                TimeValue(Seconds(5.6)),
                MakeTimeAccessor(&RoutingProtocol::m_pathDiscoveryTime),
                MakeTimeChecker())
            .AddAttribute("MaxQueueLen",
                          "Maximum number of packets that we allow a routing protocol to buffer.",
                          UintegerValue(64),
                          MakeUintegerAccessor(&RoutingProtocol::SetMaxQueueLen,
                                               &RoutingProtocol::GetMaxQueueLen),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("MaxQueueTime",
                          "Maximum time packets can be queued (in seconds)",
                          TimeValue(Seconds(30)),
                          MakeTimeAccessor(&RoutingProtocol::SetMaxQueueTime,
                                           &RoutingProtocol::GetMaxQueueTime),
                          MakeTimeChecker())
            .AddAttribute("AllowedHelloLoss",
                          "Number of hello messages which may be loss for valid link.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_allowedHelloLoss),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("GratuitousReply",
                          "Unused by AOMDV (kept for attribute compatibility with AODV).",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::SetGratuitousReplyFlag,
                                              &RoutingProtocol::GetGratuitousReplyFlag),
                          MakeBooleanChecker())
            .AddAttribute("DestinationOnly",
                          "Only the destination answers a RREQ (intermediate nodes with a fresh route forward it).",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RoutingProtocol::SetDestinationOnlyFlag,
                                              &RoutingProtocol::GetDestinationOnlyFlag),
                          MakeBooleanChecker())
            .AddAttribute("EnableHello",
                          "Indicates whether a hello messages enable.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::SetHelloEnable,
                                              &RoutingProtocol::GetHelloEnable),
                          MakeBooleanChecker())
            .AddAttribute("EnableBroadcast",
                          "Indicates whether a broadcast data packets forwarding enable.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::SetBroadcastEnable,
                                              &RoutingProtocol::GetBroadcastEnable),
                          MakeBooleanChecker())
            .AddAttribute("MaxPaths",
                          "AOMDV: maximum number of paths per destination (ns-2 aomdv_max_paths_).",
                          UintegerValue(3),
                          MakeUintegerAccessor(&RoutingProtocol::m_maxPaths),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("PrimAltPathLenDiff",
                          "AOMDV: maximum hop-count difference between the shortest and an "
                          "alternate path (ns-2 aomdv_prim_alt_path_len_diff_).",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RoutingProtocol::m_primAltPathLenDiff),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("PathSelection",
                          "next hop of a data packet among the valid paths: Head (AOMDV, ns-2.35: the head of the path list), Probabilistic (PMAODV: drawn at every node and packet with probability proportional to 1/hop count) or QLearning (QMAODV: epsilon-greedy on Q learnt from the MAC outcome); control packets always take the head path",
                          StringValue("Head"),
                          MakeStringAccessor(&RoutingProtocol::m_pathSelection),
                          MakeStringChecker())
            .AddAttribute("Alpha0", "QMAODV: learning rate",
                          DoubleValue(0.5), MakeDoubleAccessor(&RoutingProtocol::m_alpha0),
                          MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("Gamma", "QMAODV: discount factor", DoubleValue(0.9),
                          MakeDoubleAccessor(&RoutingProtocol::m_gamma), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("Epsilon0", "QMAODV: initial exploration rate", DoubleValue(0.5),
                          MakeDoubleAccessor(&RoutingProtocol::m_epsilon0), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("EpsilonStep", "QMAODV: exploration decrease per adaptation period", DoubleValue(0.02),
                          MakeDoubleAccessor(&RoutingProtocol::m_epsilonStep), MakeDoubleChecker<double>(0.0))
            .AddAttribute("AdaptInterval", "QMAODV: period of the exploration decay",
                          TimeValue(Seconds(10)), MakeTimeAccessor(&RoutingProtocol::m_adaptInterval),
                          MakeTimeChecker())
            .AddAttribute("RewardW1", "reward weight of the MAC acknowledgement", DoubleValue(0.6),
                          MakeDoubleAccessor(&RoutingProtocol::m_w1Normal), MakeDoubleChecker<double>(0.0))
            .AddAttribute("RewardW2", "reward weight of 1/(1 + delay/DelayRef)", DoubleValue(0.4),
                          MakeDoubleAccessor(&RoutingProtocol::m_w2Normal), MakeDoubleChecker<double>(0.0))
            .AddAttribute("DelayRef", "delay unit of the reward (1 ms: 1/(delay in ms + 1) as in the papers)",
                          DoubleValue(0.001), MakeDoubleAccessor(&RoutingProtocol::m_delayRef),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("TviPeriod", "H-SAQMAODV: period of the TVI estimate and of the mode update",
                          TimeValue(Seconds(1)), MakeTimeAccessor(&RoutingProtocol::m_tviPeriod), MakeTimeChecker())
            .AddAttribute("TviMemory",
                          "H-SAQMAODV: persistence filter of the neighbour set: a neighbour counts as present until it "
                          "has been absent for longer than this (0 = the instantaneous neighbour table)",
                          TimeValue(Seconds(3)), MakeTimeAccessor(&RoutingProtocol::m_tviMemory), MakeTimeChecker())
            .AddAttribute("TviBeta", "H-SAQMAODV: EWMA weight of the previous TVI", DoubleValue(0.5),
                          MakeDoubleAccessor(&RoutingProtocol::m_tviBeta), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("TauLow", "H-SAQMAODV: TVI threshold between GREEDY and EXPLORE", DoubleValue(0.06),
                          MakeDoubleAccessor(&RoutingProtocol::m_tauLow), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("TauHigh", "H-SAQMAODV: TVI threshold between EXPLORE and BYPASS", DoubleValue(0.14),
                          MakeDoubleAccessor(&RoutingProtocol::m_tauHigh), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("TauDelta", "H-SAQMAODV: hysteresis half-width around each threshold", DoubleValue(0.02),
                          MakeDoubleAccessor(&RoutingProtocol::m_tauDelta), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("ModeDwell", "H-SAQMAODV: consecutive periods a new mode must be indicated before a switch",
                          UintegerValue(2), MakeUintegerAccessor(&RoutingProtocol::m_modeDwell),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("ExploreEpsilon", "H-SAQMAODV: exploration probability in EXPLORE", DoubleValue(0.15),
                          MakeDoubleAccessor(&RoutingProtocol::m_exploreEpsilon), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("QMemory",
                          "Learning (QLearning, SA, HQA): when AOMDV re-inserts a path through a next hop whose value "
                          "was updated within this time, the learnt value and its sample count are kept instead of "
                          "being reset (0 = reset on every re-insertion, as QMAODV)",
                          TimeValue(Seconds(0)), MakeTimeAccessor(&RoutingProtocol::m_qMemory), MakeTimeChecker())
            .AddAttribute("QScaledPrior",
                          "Learning (QLearning, SA): an unlearnt path is initialised with its inverse-hop-count prior "
                          "scaled to the largest learnt value among the valid paths (prior of the shortest path = that "
                          "value), instead of the normalised prior in [0, 1], so that new paths compete on the scale of "
                          "learnt ones",
                          BooleanValue(false), MakeBooleanAccessor(&RoutingProtocol::m_qScaledPrior),
                          MakeBooleanChecker())
            .AddAttribute("RefreshTvi",
                          "R2 trigger: refresh when the TVI exceeds this value, whatever the forwarding mode (0 = refresh "
                          "only in BYPASS)",
                          DoubleValue(0.0), MakeDoubleAccessor(&RoutingProtocol::m_refreshTvi),
                          MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("RefreshAckThreshold",
                          "R2 channel gate: refresh only while the node's smoothed MAC delivery ratio of unicast data "
                          "frames is at least this value, i.e. when breaks are due to mobility rather than to channel "
                          "losses (0 = off)",
                          DoubleValue(0.0), MakeDoubleAccessor(&RoutingProtocol::m_refreshAckThreshold),
                          MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("DiscriminationMargin",
                          "H-SAQMAODV: relative Q gap between the best and the second-best valid path above which the "
                          "learnt Q values are followed in every mode (0 = off: the mode alone decides)",
                          DoubleValue(0.0), MakeDoubleAccessor(&RoutingProtocol::m_discMargin),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("DiscriminationSamples",
                          "H-SAQMAODV: MAC outcomes needed on the best and on the second-best path before their Q values "
                          "count as discriminating",
                          UintegerValue(3), MakeUintegerAccessor(&RoutingProtocol::m_discSamples),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("FixedMode",
                          "H-SAQMAODV control rule: empty (mode driven by TVI) or GREEDY, EXPLORE or BYPASS (fixed)",
                          StringValue(""), MakeStringAccessor(&RoutingProtocol::m_fixedMode), MakeStringChecker())
            .AddAttribute("PathLifeControl",
                          "R1 (H-SAQMAODV): lifetime of alternate paths scaled by LifeScaleStable in GREEDY and by "
                          "LifeScaleVolatile in BYPASS",
                          BooleanValue(false), MakeBooleanAccessor(&RoutingProtocol::m_pathLifeControl),
                          MakeBooleanChecker())
            .AddAttribute("LifeScaleStable", "R1: lifetime factor of alternate paths in GREEDY", DoubleValue(1.5),
                          MakeDoubleAccessor(&RoutingProtocol::m_lifeScaleStable), MakeDoubleChecker<double>(0.0))
            .AddAttribute("LifeScaleVolatile", "R1: lifetime factor of alternate paths in BYPASS", DoubleValue(0.5),
                          MakeDoubleAccessor(&RoutingProtocol::m_lifeScaleVolatile), MakeDoubleChecker<double>(0.0))
            .AddAttribute("ProactiveRefresh",
                          "R2 (H-SAQMAODV): in BYPASS a source with a single valid path to a destination broadcasts a "
                          "new RREQ before the path breaks (at most once per RefreshHoldoff)",
                          BooleanValue(false), MakeBooleanAccessor(&RoutingProtocol::m_proactiveRefresh),
                          MakeBooleanChecker())
            .AddAttribute("RefreshHoldoff", "R2: minimum time between two refreshes of one destination",
                          TimeValue(Seconds(10)), MakeTimeAccessor(&RoutingProtocol::m_refreshHoldoff),
                          MakeTimeChecker())
            .AddAttribute("LocalRepair",
                          "R3 (any PathSelection): a relay that loses the last path of a destination used by transit "
                          "traffic buffers the packets and searches a new route (RFC 3561, Section 6.12) before "
                          "sending a RERR",
                          BooleanValue(false), MakeBooleanAccessor(&RoutingProtocol::m_localRepair),
                          MakeBooleanChecker())
            .AddAttribute("RepairQueueLen", "R3: packets buffered per destination during a local repair",
                          UintegerValue(64), MakeUintegerAccessor(&RoutingProtocol::m_repairQueueLen),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("Salvage",
                          "R4 (any PathSelection): a data frame dropped at the MAC retry limit is retransmitted once "
                          "over another valid path of its destination",
                          BooleanValue(false), MakeBooleanAccessor(&RoutingProtocol::m_salvage), MakeBooleanChecker())
            .AddAttribute("HqaInterval", "HQA-R: period of the Bayesian stability evaluation", TimeValue(Seconds(1)),
                          MakeTimeAccessor(&RoutingProtocol::m_hqaInterval), MakeTimeChecker())
            .AddAttribute("HqaWL", "HQA-R: reward weight of the link quality", DoubleValue(0.4),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaWL), MakeDoubleChecker<double>(0.0))
            .AddAttribute("HqaWE", "HQA-R: reward weight of the residual energy", DoubleValue(0.2),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaWE), MakeDoubleChecker<double>(0.0))
            .AddAttribute("HqaWD", "HQA-R: reward weight of the delay term", DoubleValue(0.4),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaWD), MakeDoubleChecker<double>(0.0))
            .AddAttribute("HqaDelayTau", "HQA-R: delay scale of exp(-d/tau)", TimeValue(MilliSeconds(10)),
                          MakeTimeAccessor(&RoutingProtocol::m_hqaDelayTau), MakeTimeChecker())
            .AddAttribute("HqaTheta1", "HQA-R: UF threshold of the Q mode", DoubleValue(0.3),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaTheta1), MakeDoubleChecker<double>())
            .AddAttribute("HqaTheta2", "HQA-R: UF threshold of the AODV (head path) mode", DoubleValue(0.8),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaTheta2), MakeDoubleChecker<double>())
            .AddAttribute("HqaK", "HQA-R: UF = sigma^2 - k mu", DoubleValue(1.0),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaK), MakeDoubleChecker<double>())
            .AddAttribute("HqaEpsilon", "HQA-R: exploration probability in the Q mode", DoubleValue(0.05),
                          MakeDoubleAccessor(&RoutingProtocol::m_hqaEps), MakeDoubleChecker<double>(0.0, 1.0))
            .AddAttribute("HqaWindow", "HQA-R: TD errors kept per destination", UintegerValue(20),
                          MakeUintegerAccessor(&RoutingProtocol::m_hqaWindow), MakeUintegerChecker<uint32_t>(2))
            .AddAttribute("HqaIterations", "HQA-R: Gibbs iterations", UintegerValue(60),
                          MakeUintegerAccessor(&RoutingProtocol::m_hqaIter), MakeUintegerChecker<uint32_t>(2))
            .AddAttribute("HqaBurnIn", "HQA-R: discarded Gibbs iterations", UintegerValue(20),
                          MakeUintegerAccessor(&RoutingProtocol::m_hqaBurn), MakeUintegerChecker<uint32_t>())
            .AddAttribute("UniformRv",
                          "Access to the underlying UniformRandomVariable",
                          StringValue("ns3::UniformRandomVariable"),
                          MakePointerAccessor(&RoutingProtocol::m_uniformRandomVariable),
                          MakePointerChecker<UniformRandomVariable>());
    return tid;
}

void
RoutingProtocol::SetMaxQueueLen(uint32_t len)
{
    m_maxQueueLen = len;
    m_queue.SetMaxQueueLen(len);
}

void
RoutingProtocol::SetMaxQueueTime(Time t)
{
    m_maxQueueTime = t;
    m_queue.SetQueueTimeout(t);
}

RoutingProtocol::~RoutingProtocol()
{
}

void
RoutingProtocol::DoDispose()
{
    m_ipv4 = nullptr;
    for (auto iter = m_socketAddresses.begin(); iter != m_socketAddresses.end(); iter++)
    {
        iter->first->Close();
    }
    m_socketAddresses.clear();
    for (auto iter = m_socketSubnetBroadcastAddresses.begin();
         iter != m_socketSubnetBroadcastAddresses.end();
         iter++)
    {
        iter->first->Close();
    }
    m_socketSubnetBroadcastAddresses.clear();
    Ipv4RoutingProtocol::DoDispose();
}

void
RoutingProtocol::PrintRoutingTable(Ptr<OutputStreamWrapper> stream, Time::Unit unit) const
{
    *stream->GetStream() << "Node: " << m_ipv4->GetObject<Node>()->GetId()
                         << "; Time: " << Now().As(unit)
                         << ", Local time: " << m_ipv4->GetObject<Node>()->GetLocalTime().As(unit)
                         << ", AOMDV Routing table" << std::endl;

    m_routingTable.Print(stream, unit);
    *stream->GetStream() << std::endl;
}

int64_t
RoutingProtocol::AssignStreams(int64_t stream)
{
    NS_LOG_FUNCTION(this << stream);
    m_uniformRandomVariable->SetStream(stream);
    if (!m_pathRv)
        m_pathRv = CreateObject<UniformRandomVariable>();
    m_pathRv->SetStream(stream + 1);
    if (!m_normRv)
        m_normRv = CreateObject<NormalRandomVariable>();
    m_normRv->SetStream(stream + 2);
    if (!m_gammaRv)
        m_gammaRv = CreateObject<GammaRandomVariable>();
    m_gammaRv->SetStream(stream + 3);
    return 4;
}

void
RoutingProtocol::Start()
{
    NS_LOG_FUNCTION(this);
    if (m_enableHello)
    {
        m_nb.ScheduleTimer();
    }
    m_rreqRateLimitTimer.SetFunction(&RoutingProtocol::RreqRateLimitTimerExpire, this);
    m_rreqRateLimitTimer.Schedule(Seconds(1));

    m_rerrRateLimitTimer.SetFunction(&RoutingProtocol::RerrRateLimitTimerExpire, this);
    m_rerrRateLimitTimer.Schedule(Seconds(1));
    NS_ABORT_MSG_IF(m_pathSelection != "Head" && m_pathSelection != "Probabilistic" &&
                        m_pathSelection != "QLearning" && m_pathSelection != "HQA" &&
                        m_pathSelection != "SA",
                    "PathSelection must be Head, Probabilistic, QLearning, HQA or SA");
    NS_ABORT_MSG_IF(m_fixedMode != "" && m_fixedMode != "GREEDY" && m_fixedMode != "EXPLORE" &&
                        m_fixedMode != "BYPASS",
                    "FixedMode must be empty, GREEDY, EXPLORE or BYPASS");
    NS_ABORT_MSG_IF((m_pathLifeControl || m_proactiveRefresh) && !SelfAdaptive(),
                    "PathLifeControl and ProactiveRefresh need PathSelection=SA");
    NS_ABORT_MSG_IF(m_tauLow > m_tauHigh, "TauLow must not exceed TauHigh");
    if (LearningPaths())
    {
        m_epsilon = m_epsilon0;
        m_alpha = m_alpha0;
        m_w1 = m_w1Normal;
        m_w2 = m_w2Normal;
        if (m_pathSelection == "QLearning")
        {
            m_adaptTimer.SetFunction(&RoutingProtocol::AdaptTick, this);
            m_adaptTimer.Schedule(m_adaptInterval);
        }
    }
    if (SelfAdaptive())
    {
        m_mode = m_pendingMode = EXPLORE;
        if (m_fixedMode == "GREEDY")
            m_mode = GREEDY;
        else if (m_fixedMode == "BYPASS")
            m_mode = BYPASS;
        m_tviTimer.SetFunction(&RoutingProtocol::TviTick, this);
        m_tviTimer.Schedule(m_tviPeriod);
    }
    if (m_pathSelection == "HQA")
    {
        if (!m_normRv)
            m_normRv = CreateObject<NormalRandomVariable>();
        if (!m_gammaRv)
            m_gammaRv = CreateObject<GammaRandomVariable>();
        m_hqaTimer.SetFunction(&RoutingProtocol::HqaTick, this);
        m_hqaTimer.Schedule(m_hqaInterval);
    }
}

Ptr<Ipv4Route>
RoutingProtocol::RouteOutput(Ptr<Packet> p,
                             const Ipv4Header& header,
                             Ptr<NetDevice> oif,
                             Socket::SocketErrno& sockerr)
{
    NS_LOG_FUNCTION(this << header << (oif ? oif->GetIfIndex() : 0));
    if (!p)
    {
        NS_LOG_DEBUG("Packet is == 0");
        return LoopbackRoute(header, oif); // later
    }
    if (m_socketAddresses.empty())
    {
        sockerr = Socket::ERROR_NOROUTETOHOST;
        NS_LOG_LOGIC("No aomdv interfaces");
        Ptr<Ipv4Route> route;
        return route;
    }
    sockerr = Socket::ERROR_NOTERROR;
    Ptr<Ipv4Route> route;
    Ipv4Address dst = header.GetDestination();
    RoutingTableEntry rt;
    if (m_routingTable.LookupValidRoute(dst, rt))
    {
        route = rt.GetRoute();
        NS_ASSERT(route);
        if (oif && route->GetOutputDevice() != oif)
        {
            NS_LOG_DEBUG("Output device doesn't match. Dropped.");
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return Ptr<Ipv4Route>();
        }
        const bool isData = !IsOwnControl(p);
        if (isData)
        {
            CountDecision(rt);
        }
        if (ProbabilisticPaths() && isData)
        {
            Ptr<Ipv4Route> r = UseDrawnPath(rt, false); // PMAODV: path drawn with p ~ 1/hop count
            return r;
        }
        if (LearningPaths() && isData)
        {
            if (SelfAdaptive() && m_proactiveRefresh)
            {
                MaybeRefresh(dst, rt);
            }
            Ipv4Address nh;
            const Ipv4Address headNh = rt.PathFind() ? rt.PathFind()->nextHop : Ipv4Address();
            Ptr<Ipv4Route> r = UseLearntPath(rt, false, nh); // QMAODV / HQA-R / H-SAQMAODV
            const AomdvPath* cp = rt.PathLookup(nh);
            QChoiceTag qt(dst, nh, Simulator::Now(), nh == headNh, uint8_t(cp ? cp->hopCount : 0));
            p->ReplacePacketTag(qt);
            return r;
        }
        // ns-2.35 AOMDV forward(): data always uses the head path; refresh its expiry.
        UseHeadPath(rt, false);
        return rt.GetRoute();
    }

    // Valid route not found, in this case we return loopback.
    // Actual route request will be deferred until packet will be fully formed,
    // routed to loopback, received from loopback and passed to RouteInput (see below)
    uint32_t iif = (oif ? m_ipv4->GetInterfaceForDevice(oif) : -1);
    DeferredRouteOutputTag tag(iif);
    NS_LOG_DEBUG("Valid Route not found");
    if (!p->PeekPacketTag(tag))
    {
        p->AddPacketTag(tag);
    }
    return LoopbackRoute(header, oif);
}

void
RoutingProtocol::DeferredRouteOutput(Ptr<const Packet> p,
                                     const Ipv4Header& header,
                                     UnicastForwardCallback ucb,
                                     ErrorCallback ecb)
{
    NS_LOG_FUNCTION(this << p << header);
    NS_ASSERT(p && p != Ptr<Packet>());

    QueueEntry newEntry(p, header, ucb, ecb);
    bool result = m_queue.Enqueue(newEntry);
    if (result)
    {
        NS_LOG_LOGIC("Add packet " << p->GetUid() << " to queue. Protocol "
                                   << (uint16_t)header.GetProtocol());
        RoutingTableEntry rt;
        bool result = m_routingTable.LookupRoute(header.GetDestination(), rt);
        if (!result || ((rt.GetFlag() != IN_SEARCH) && result))
        {
            NS_LOG_LOGIC("Send new RREQ for outbound packet to " << header.GetDestination());
            SendRequest(header.GetDestination());
        }
    }
}

bool
RoutingProtocol::RouteInput(Ptr<const Packet> p,
                            const Ipv4Header& header,
                            Ptr<const NetDevice> idev,
                            const UnicastForwardCallback& ucb,
                            const MulticastForwardCallback& mcb,
                            const LocalDeliverCallback& lcb,
                            const ErrorCallback& ecb)
{
    NS_LOG_FUNCTION(this << p->GetUid() << header.GetDestination() << idev->GetAddress());
    if (m_socketAddresses.empty())
    {
        NS_LOG_LOGIC("No aomdv interfaces");
        return false;
    }
    NS_ASSERT(m_ipv4);
    NS_ASSERT(p);
    // Check if input device supports IP
    NS_ASSERT(m_ipv4->GetInterfaceForDevice(idev) >= 0);
    int32_t iif = m_ipv4->GetInterfaceForDevice(idev);

    Ipv4Address dst = header.GetDestination();
    Ipv4Address origin = header.GetSource();

    // Deferred route request
    if (idev == m_lo)
    {
        DeferredRouteOutputTag tag;
        if (p->PeekPacketTag(tag))
        {
            DeferredRouteOutput(p, header, ucb, ecb);
            return true;
        }
    }

    // Duplicate of own packet
    if (IsMyOwnAddress(origin))
    {
        return true;
    }

    // AOMDV is not a multicast routing protocol
    if (dst.IsMulticast())
    {
        return false;
    }

    // Broadcast local delivery/forwarding
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ipv4InterfaceAddress iface = j->second;
        if (m_ipv4->GetInterfaceForAddress(iface.GetLocal()) == iif)
        {
            if (dst == iface.GetBroadcast() || dst.IsBroadcast())
            {
                if (m_dpd.IsDuplicate(p, header))
                {
                    NS_LOG_DEBUG("Duplicated packet " << p->GetUid() << " from " << origin
                                                      << ". Drop.");
                    return true;
                }
                Ptr<Packet> packet = p->Copy();
                if (!lcb.IsNull())
                {
                    NS_LOG_LOGIC("Broadcast local delivery to " << iface.GetLocal());
                    lcb(p, header, iif);
                    // Fall through to additional processing
                }
                else
                {
                    NS_LOG_ERROR("Unable to deliver packet locally due to null callback "
                                 << p->GetUid() << " from " << origin);
                    ecb(p, header, Socket::ERROR_NOROUTETOHOST);
                }
                if (!m_enableBroadcast)
                {
                    return true;
                }
                if (header.GetProtocol() == UdpL4Protocol::PROT_NUMBER)
                {
                    UdpHeader udpHeader;
                    p->PeekHeader(udpHeader);
                    if (udpHeader.GetDestinationPort() == AOMDV_PORT)
                    {
                        // AOMDV packets sent in broadcast are already managed
                        return true;
                    }
                }
                if (header.GetTtl() > 1)
                {
                    NS_LOG_LOGIC("Forward broadcast. TTL " << (uint16_t)header.GetTtl());
                    RoutingTableEntry toBroadcast;
                    if (m_routingTable.LookupRoute(dst, toBroadcast))
                    {
                        Ptr<Ipv4Route> route = toBroadcast.GetRoute();
                        ucb(route, packet, header);
                    }
                    else
                    {
                        NS_LOG_DEBUG("No route to forward broadcast. Drop packet " << p->GetUid());
                    }
                }
                else
                {
                    NS_LOG_DEBUG("TTL exceeded. Drop packet " << p->GetUid());
                }
                return true;
            }
        }
    }

    // Unicast local delivery
    if (m_ipv4->IsDestinationAddress(dst, iif))
    {
        // ns-2.35 AOMDV does not refresh routes on local delivery; link sensing
        // is kept identical to ns-3 AODV.
        RoutingTableEntry toOrigin;
        if (m_routingTable.LookupValidRoute(origin, toOrigin))
        {
            m_nb.Update(toOrigin.GetNextHop(), m_activeRouteTimeout);
        }
        if (!lcb.IsNull())
        {
            NS_LOG_LOGIC("Unicast local delivery to " << dst);
            lcb(p, header, iif);
        }
        else
        {
            NS_LOG_ERROR("Unable to deliver packet locally due to null callback "
                         << p->GetUid() << " from " << origin);
            ecb(p, header, Socket::ERROR_NOROUTETOHOST);
        }
        return true;
    }

    // Check if input device supports IP forwarding
    if (!m_ipv4->IsForwarding(iif))
    {
        NS_LOG_LOGIC("Forwarding disabled for this interface");
        ecb(p, header, Socket::ERROR_NOROUTETOHOST);
        return true;
    }

    // Forwarding
    return Forwarding(p, header, ucb, ecb);
}

bool
RoutingProtocol::Forwarding(Ptr<const Packet> p,
                            const Ipv4Header& header,
                            UnicastForwardCallback ucb,
                            ErrorCallback ecb)
{
    NS_LOG_FUNCTION(this);
    Ipv4Address dst = header.GetDestination();
    Ipv4Address origin = header.GetSource();
    RoutingTableEntry toDst;
    bool found = m_routingTable.LookupRoute(dst, toDst);
    if (found && toDst.GetFlag() == VALID)
    {
        // ns-2.35 AOMDV forward(): head path, expiry refreshed, rt_error set
        // because the packet was not originated here.
        CountDecision(toDst);
        Ptr<Ipv4Route> route;
        if (LearningPaths())
        {
            Ipv4Address nh;
            const Ipv4Address headNh = toDst.PathFind() ? toDst.PathFind()->nextHop : Ipv4Address();
            route = UseLearntPath(toDst, true, nh); // QMAODV / HQA-R / H-SAQMAODV
            const AomdvPath* cp = toDst.PathLookup(nh);
            m_nb.Update(route->GetGateway(), m_activeRouteTimeout);
            RoutingTableEntry toOrigin;
            if (m_routingTable.LookupValidRoute(origin, toOrigin))
            {
                m_nb.Update(toOrigin.GetNextHop(), m_activeRouteTimeout);
            }
            Ptr<Packet> q = p->Copy();
            QChoiceTag qt(dst, nh, Simulator::Now(), nh == headNh, uint8_t(cp ? cp->hopCount : 0));
            q->ReplacePacketTag(qt);
            ucb(route, q, header);
            return true;
        }
        if (ProbabilisticPaths())
        {
            route = UseDrawnPath(toDst, true); // PMAODV: path drawn with p ~ 1/hop count
        }
        else
        {
            UseHeadPath(toDst, true);
            route = toDst.GetRoute();
        }
        NS_LOG_LOGIC(route->GetSource() << " forwarding to " << dst << " from " << origin
                                        << " packet " << p->GetUid());
        // Link sensing kept identical to ns-3 AODV (neighbour liveness only).
        m_nb.Update(route->GetGateway(), m_activeRouteTimeout);
        RoutingTableEntry toOrigin;
        if (m_routingTable.LookupValidRoute(origin, toOrigin))
        {
            m_nb.Update(toOrigin.GetNextHop(), m_activeRouteTimeout);
        }
        ucb(route, p, header);
        return true;
    }
    if (m_localRepair && m_repairing.count(dst))
    {
        // R3: the route to dst is under local repair: buffer the packet
        auto& q = m_repairQ[dst];
        if (q.size() < m_repairQueueLen)
        {
            q.push_back({p, header, ucb, ecb});
            ++s_repairQueued;
            return true;
        }
        return false;
    }
    // ns-2.35 AOMDV rt_resolve(): no route for a transit packet -> broadcast a
    // RERR for this destination with the locally known sequence number, drop.
    NS_LOG_DEBUG("Drop packet " << p->GetUid() << " because no route to forward it.");
    RerrHeader rerrHeader;
    rerrHeader.AddUnDestination(dst, found ? toDst.GetSeqNo() : 0);
    BroadcastRerr(rerrHeader);
    return false;
}

void
RoutingProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    NS_ASSERT(ipv4);
    NS_ASSERT(!m_ipv4);

    m_ipv4 = ipv4;

    // Create lo route. It is asserted that the only one interface up for now is loopback
    NS_ASSERT(m_ipv4->GetNInterfaces() == 1 &&
              m_ipv4->GetAddress(0, 0).GetLocal() == Ipv4Address("127.0.0.1"));
    m_lo = m_ipv4->GetNetDevice(0);
    NS_ASSERT(m_lo);
    // Remember lo route
    RoutingTableEntry rt(
        /*dev=*/m_lo,
        /*dst=*/Ipv4Address::GetLoopback(),
        /*vSeqNo=*/true,
        /*seqNo=*/0,
        /*iface=*/Ipv4InterfaceAddress(Ipv4Address::GetLoopback(), Ipv4Mask("255.0.0.0")),
        /*hops=*/1,
        /*nextHop=*/Ipv4Address::GetLoopback(),
        /*lifetime=*/Simulator::GetMaximumSimulationTime());
    m_routingTable.AddRoute(rt);

    Simulator::ScheduleNow(&RoutingProtocol::Start, this);
}

void
RoutingProtocol::NotifyInterfaceUp(uint32_t i)
{
    NS_LOG_FUNCTION(this << m_ipv4->GetAddress(i, 0).GetLocal());
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (l3->GetNAddresses(i) > 1)
    {
        NS_LOG_WARN("AOMDV does not work with more then one address per each interface.");
    }
    Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
    if (iface.GetLocal() == Ipv4Address("127.0.0.1"))
    {
        return;
    }

    // Create a socket to listen only on this interface
    Ptr<Socket> socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
    NS_ASSERT(socket);
    socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
    socket->BindToNetDevice(l3->GetNetDevice(i));
    socket->Bind(InetSocketAddress(iface.GetLocal(), AOMDV_PORT));
    socket->SetAllowBroadcast(true);
    socket->SetIpRecvTtl(true);
    m_socketAddresses.insert(std::make_pair(socket, iface));

    // create also a subnet broadcast socket
    socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
    NS_ASSERT(socket);
    socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
    socket->BindToNetDevice(l3->GetNetDevice(i));
    socket->Bind(InetSocketAddress(iface.GetBroadcast(), AOMDV_PORT));
    socket->SetAllowBroadcast(true);
    socket->SetIpRecvTtl(true);
    m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

    // Add local broadcast record to the routing table
    Ptr<NetDevice> dev = m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
    RoutingTableEntry rt(/*dev=*/dev,
                         /*dst=*/iface.GetBroadcast(),
                         /*vSeqNo=*/true,
                         /*seqNo=*/0,
                         /*iface=*/iface,
                         /*hops=*/1,
                         /*nextHop=*/iface.GetBroadcast(),
                         /*lifetime=*/Simulator::GetMaximumSimulationTime());
    m_routingTable.AddRoute(rt);

    if (l3->GetInterface(i)->GetArpCache())
    {
        m_nb.AddArpCache(l3->GetInterface(i)->GetArpCache());
    }

    // Allow neighbor manager use this interface for layer 2 feedback if possible
    Ptr<WifiNetDevice> wifi = dev->GetObject<WifiNetDevice>();
    if (!wifi)
    {
        return;
    }
    Ptr<WifiMac> mac = wifi->GetMac();
    if (!mac)
    {
        return;
    }

    mac->TraceConnectWithoutContext("DroppedMpdu",
                                    MakeCallback(&RoutingProtocol::NotifyTxError, this));
    if (LearningPaths())
    {
        mac->TraceConnectWithoutContext("AckedMpdu", MakeCallback(&RoutingProtocol::QAcked, this));
    }
}

void
RoutingProtocol::NotifyTxError(WifiMacDropReason reason, Ptr<const WifiMpdu> mpdu)
{
    if (mpdu && mpdu->GetHeader().IsData())
    {
        ++m_winDrop;
    }
    if (LearningPaths())
    {
        QFeedback(mpdu, false);
    }
    m_nb.GetTxErrorCallback()(mpdu->GetHeader());
    if (m_salvage)
    {
        Salvage(mpdu);
    }
}

void
RoutingProtocol::NotifyInterfaceDown(uint32_t i)
{
    NS_LOG_FUNCTION(this << m_ipv4->GetAddress(i, 0).GetLocal());

    // Disable layer 2 link state monitoring (if possible)
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    Ptr<NetDevice> dev = l3->GetNetDevice(i);
    Ptr<WifiNetDevice> wifi = dev->GetObject<WifiNetDevice>();
    if (wifi)
    {
        Ptr<WifiMac> mac = wifi->GetMac()->GetObject<AdhocWifiMac>();
        if (mac)
        {
            mac->TraceDisconnectWithoutContext("DroppedMpdu",
                                               MakeCallback(&RoutingProtocol::NotifyTxError, this));
            m_nb.DelArpCache(l3->GetInterface(i)->GetArpCache());
        }
    }

    // Close socket
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(m_ipv4->GetAddress(i, 0));
    NS_ASSERT(socket);
    socket->Close();
    m_socketAddresses.erase(socket);

    // Close socket
    socket = FindSubnetBroadcastSocketWithInterfaceAddress(m_ipv4->GetAddress(i, 0));
    NS_ASSERT(socket);
    socket->Close();
    m_socketSubnetBroadcastAddresses.erase(socket);

    if (m_socketAddresses.empty())
    {
        NS_LOG_LOGIC("No aomdv interfaces");
        m_htimer.Cancel();
        m_nb.Clear();
        m_routingTable.Clear();
        return;
    }
    m_routingTable.DeleteAllRoutesFromInterface(m_ipv4->GetAddress(i, 0));
}

void
RoutingProtocol::NotifyAddAddress(uint32_t i, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this << " interface " << i << " address " << address);
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (!l3->IsUp(i))
    {
        return;
    }
    if (l3->GetNAddresses(i) == 1)
    {
        Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
        Ptr<Socket> socket = FindSocketWithInterfaceAddress(iface);
        if (!socket)
        {
            if (iface.GetLocal() == Ipv4Address("127.0.0.1"))
            {
                return;
            }
            // Create a socket to listen only on this interface
            Ptr<Socket> socket =
                Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetLocal(), AOMDV_PORT));
            socket->SetAllowBroadcast(true);
            m_socketAddresses.insert(std::make_pair(socket, iface));

            // create also a subnet directed broadcast socket
            socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetBroadcast(), AOMDV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

            // Add local broadcast record to the routing table
            Ptr<NetDevice> dev =
                m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
            RoutingTableEntry rt(/*dev=*/dev,
                                 /*dst=*/iface.GetBroadcast(),
                                 /*vSeqNo=*/true,
                                 /*seqNo=*/0,
                                 /*iface=*/iface,
                                 /*hops=*/1,
                                 /*nextHop=*/iface.GetBroadcast(),
                                 /*lifetime=*/Simulator::GetMaximumSimulationTime());
            m_routingTable.AddRoute(rt);
        }
    }
    else
    {
        NS_LOG_LOGIC("AOMDV does not work with more then one address per each interface. Ignore "
                     "added address");
    }
}

void
RoutingProtocol::NotifyRemoveAddress(uint32_t i, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this);
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(address);
    if (socket)
    {
        m_routingTable.DeleteAllRoutesFromInterface(address);
        socket->Close();
        m_socketAddresses.erase(socket);

        Ptr<Socket> unicastSocket = FindSubnetBroadcastSocketWithInterfaceAddress(address);
        if (unicastSocket)
        {
            unicastSocket->Close();
            m_socketAddresses.erase(unicastSocket);
        }

        Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
        if (l3->GetNAddresses(i))
        {
            Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
            // Create a socket to listen only on this interface
            Ptr<Socket> socket =
                Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
            // Bind to any IP address so that broadcasts can be received
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetLocal(), AOMDV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketAddresses.insert(std::make_pair(socket, iface));

            // create also a unicast socket
            socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAomdv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetBroadcast(), AOMDV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

            // Add local broadcast record to the routing table
            Ptr<NetDevice> dev =
                m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
            RoutingTableEntry rt(/*dev=*/dev,
                                 /*dst=*/iface.GetBroadcast(),
                                 /*vSeqNo=*/true,
                                 /*seqNo=*/0,
                                 /*iface=*/iface,
                                 /*hops=*/1,
                                 /*nextHop=*/iface.GetBroadcast(),
                                 /*lifetime=*/Simulator::GetMaximumSimulationTime());
            m_routingTable.AddRoute(rt);
        }
        if (m_socketAddresses.empty())
        {
            NS_LOG_LOGIC("No aomdv interfaces");
            m_htimer.Cancel();
            m_nb.Clear();
            m_routingTable.Clear();
            return;
        }
    }
    else
    {
        NS_LOG_LOGIC("Remove address not participating in AOMDV operation");
    }
}

bool
RoutingProtocol::IsMyOwnAddress(Ipv4Address src)
{
    NS_LOG_FUNCTION(this << src);
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ipv4InterfaceAddress iface = j->second;
        if (src == iface.GetLocal())
        {
            return true;
        }
    }
    return false;
}

Ptr<Ipv4Route>
RoutingProtocol::LoopbackRoute(const Ipv4Header& hdr, Ptr<NetDevice> oif) const
{
    NS_LOG_FUNCTION(this << hdr);
    NS_ASSERT(m_lo);
    Ptr<Ipv4Route> rt = Create<Ipv4Route>();
    rt->SetDestination(hdr.GetDestination());
    //
    // Source address selection here is tricky.  The loopback route is
    // returned when AOMDV does not have a route; this causes the packet
    // to be looped back and handled (cached) in RouteInput() method
    // while a route is found. However, connection-oriented protocols
    // like TCP need to create an endpoint four-tuple (src, src port,
    // dst, dst port) and create a pseudo-header for checksumming.  So,
    // AOMDV needs to guess correctly what the eventual source address
    // will be.
    //
    // For single interface, single address nodes, this is not a problem.
    // When there are possibly multiple outgoing interfaces, the policy
    // implemented here is to pick the first available AOMDV interface.
    // If RouteOutput() caller specified an outgoing interface, that
    // further constrains the selection of source address
    //
    auto j = m_socketAddresses.begin();
    if (oif)
    {
        // Iterate to find an address on the oif device
        for (j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
        {
            Ipv4Address addr = j->second.GetLocal();
            int32_t interface = m_ipv4->GetInterfaceForAddress(addr);
            if (oif == m_ipv4->GetNetDevice(static_cast<uint32_t>(interface)))
            {
                rt->SetSource(addr);
                break;
            }
        }
    }
    else
    {
        rt->SetSource(j->second.GetLocal());
    }
    NS_ASSERT_MSG(rt->GetSource() != Ipv4Address(), "Valid AOMDV source address not found");
    rt->SetGateway(Ipv4Address("127.0.0.1"));
    rt->SetOutputDevice(m_lo);
    return rt;
}

void
RoutingProtocol::SendRequest(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this << dst);
    RoutingTableEntry rt;
    if (m_routingTable.LookupValidRoute(dst, rt))
    {
        // ns-2.35 sendRequest(): never search for a destination with an UP route
        SendPacketFromQueue(dst, rt.GetRoute());
        return;
    }
    // A node SHOULD NOT originate more than RREQ_RATELIMIT RREQ messages per second.
    if (m_rreqCount == m_rreqRateLimit)
    {
        Simulator::Schedule(m_rreqRateLimitTimer.GetDelayLeft() + MicroSeconds(100),
                            &RoutingProtocol::SendRequest,
                            this,
                            dst);
        return;
    }
    else
    {
        m_rreqCount++;
    }
    // Create RREQ header
    RreqHeader rreqHeader;
    rreqHeader.SetDst(dst);

    // Expanding ring search kept identical to ns-3 AODV (Hop field stores the TTL
    // while the entry is IN_SEARCH).
    uint16_t ttl = m_ttlStart;
    if (m_routingTable.LookupRoute(dst, rt))
    {
        if (rt.GetFlag() != IN_SEARCH)
        {
            ttl = std::min<uint16_t>(rt.GetHop() + m_ttlIncrement, m_netDiameter);
        }
        else
        {
            ttl = rt.GetHop() + m_ttlIncrement;
            if (ttl > m_ttlThreshold)
            {
                ttl = m_netDiameter;
            }
        }
        if (ttl == m_netDiameter)
        {
            rt.IncrementRreqCnt();
        }
        // ns-2.35: RREQ carries the last known destination sequence number
        rreqHeader.SetDstSeqno(rt.GetSeqNo());
        rt.SetHop(ttl);
        rt.SetFlag(IN_SEARCH);
        rt.SetLifeTime(m_pathDiscoveryTime);
        m_routingTable.Update(rt);
    }
    else
    {
        rreqHeader.SetDstSeqno(0);
        Ptr<NetDevice> dev = nullptr;
        RoutingTableEntry newEntry(/*dev=*/dev,
                                   /*dst=*/dst,
                                   /*vSeqNo=*/false,
                                   /*seqNo=*/0,
                                   /*iface=*/Ipv4InterfaceAddress(),
                                   /*hops=*/ttl,
                                   /*nextHop=*/Ipv4Address(),
                                   /*lifetime=*/m_pathDiscoveryTime);
        // Check if TtlStart == NetDiameter
        if (ttl == m_netDiameter)
        {
            newEntry.IncrementRreqCnt();
        }
        newEntry.SetFlag(IN_SEARCH);
        m_routingTable.AddRoute(newEntry);
    }

    // ns-2.35: own sequence number advances by 2 per RREQ (stays even)
    m_seqNo += 2;
    rreqHeader.SetOriginSeqno(m_seqNo);
    rreqHeader.SetHopCount(0);
    m_requestId++;
    rreqHeader.SetId(m_requestId);

    // Send RREQ as subnet directed broadcast from each interface used by aomdv
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;

        rreqHeader.SetOrigin(iface.GetLocal());
        m_rreqIdCache.IsDuplicate(iface.GetLocal(), m_requestId);

        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(ttl);
        packet->AddPacketTag(tag);
        packet->AddHeader(rreqHeader);
        TypeHeader tHeader(AOMDVTYPE_RREQ);
        packet->AddHeader(tHeader);
        Ipv4Address destination = BroadcastAddress(iface);
        NS_LOG_DEBUG("Send RREQ with id " << rreqHeader.GetId() << " to socket");
        m_lastBcastTime = Simulator::Now();
        Simulator::Schedule(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10)),
                            &RoutingProtocol::SendTo,
                            this,
                            socket,
                            packet,
                            destination);
    }
    ScheduleRreqRetry(dst);
}

void
RoutingProtocol::SendTo(Ptr<Socket> socket, Ptr<Packet> packet, Ipv4Address destination)
{
    AomdvCtrlTag ct;
    packet->ReplacePacketTag(ct);
    socket->SendTo(packet, 0, InetSocketAddress(destination, AOMDV_PORT));
}

void
RoutingProtocol::ScheduleRreqRetry(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this << dst);
    if (m_addressReqTimer.find(dst) == m_addressReqTimer.end())
    {
        Timer timer(Timer::CANCEL_ON_DESTROY);
        m_addressReqTimer[dst] = timer;
    }
    m_addressReqTimer[dst].SetFunction(&RoutingProtocol::RouteRequestTimerExpire, this);
    m_addressReqTimer[dst].Cancel();
    m_addressReqTimer[dst].SetArguments(dst);
    RoutingTableEntry rt;
    m_routingTable.LookupRoute(dst, rt);
    Time retry;
    if (rt.GetHop() < m_netDiameter)
    {
        retry = 2 * m_nodeTraversalTime * (rt.GetHop() + m_timeoutBuffer);
    }
    else
    {
        NS_ABORT_MSG_UNLESS(rt.GetRreqCnt() > 0, "Unexpected value for GetRreqCount ()");
        uint16_t backoffFactor = rt.GetRreqCnt() - 1;
        NS_LOG_LOGIC("Applying binary exponential backoff factor " << backoffFactor);
        retry = m_netTraversalTime * (1 << backoffFactor);
    }
    m_addressReqTimer[dst].Schedule(retry);
    NS_LOG_LOGIC("Scheduled RREQ retry in " << retry.As(Time::S));
}

void
RoutingProtocol::RecvAomdv(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);
    Address sourceAddress;
    Ptr<Packet> packet = socket->RecvFrom(sourceAddress);
    InetSocketAddress inetSourceAddr = InetSocketAddress::ConvertFrom(sourceAddress);
    Ipv4Address sender = inetSourceAddr.GetIpv4();
    Ipv4Address receiver;

    if (m_socketAddresses.find(socket) != m_socketAddresses.end())
    {
        receiver = m_socketAddresses[socket].GetLocal();
    }
    else if (m_socketSubnetBroadcastAddresses.find(socket) !=
             m_socketSubnetBroadcastAddresses.end())
    {
        receiver = m_socketSubnetBroadcastAddresses[socket].GetLocal();
    }
    else
    {
        NS_ASSERT_MSG(false, "Received a packet from an unknown socket");
    }
    NS_LOG_DEBUG("AOMDV node " << this << " received a AOMDV packet from " << sender << " to "
                              << receiver);

    TypeHeader tHeader(AOMDVTYPE_RREQ);
    packet->RemoveHeader(tHeader);
    if (!tHeader.IsValid())
    {
        NS_LOG_DEBUG("AOMDV message " << packet->GetUid() << " with unknown type received: "
                                     << tHeader.Get() << ". Drop");
        return; // drop
    }
    switch (tHeader.Get())
    {
    case AOMDVTYPE_RREQ: {
        RecvRequest(packet, receiver, sender);
        break;
    }
    case AOMDVTYPE_RREP: {
        RecvReply(packet, receiver, sender);
        break;
    }
    case AOMDVTYPE_RERR: {
        RecvError(packet, sender);
        break;
    }
    case AOMDVTYPE_RREP_ACK: {
        RecvReplyAck(sender);
        break;
    }
    }
}

void
RoutingProtocol::RecvRequest(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address src)
{
    NS_LOG_FUNCTION(this);
    RreqHeader rreqHeader;
    p->RemoveHeader(rreqHeader);

    uint32_t id = rreqHeader.GetId();
    Ipv4Address origin = rreqHeader.GetOrigin();

    // ns-2.35 AOMDV recvRequest(): drop my own RREQ
    if (IsMyOwnAddress(origin))
    {
        return;
    }
    // Duplicates are NOT dropped: they may carry alternate disjoint reverse
    // paths. They are only prevented from being re-broadcast.
    bool killPropagation = m_rreqIdCache.IsDuplicate(origin, id);
    uint32_t* bcount = m_rreqIdCache.GetCount(origin, id);
    NS_ASSERT(bcount);

    // Link sensing kept identical to ns-3 AODV
    m_nb.Update(src, Time(m_allowedHelloLoss * m_helloInterval));

    // If I am a neighbour of the RREQ source, I am the first hop.
    if (rreqHeader.GetHopCount() == 0)
    {
        rreqHeader.SetFirstHop(receiver);
    }
    Ipv4Address firstHop = rreqHeader.GetFirstHop();
    uint16_t pathHop = uint16_t(rreqHeader.GetHopCount()) + 1;
    int32_t iface = m_ipv4->GetInterfaceForAddress(receiver);
    Ptr<NetDevice> dev = m_ipv4->GetNetDevice(iface);
    Ipv4InterfaceAddress ifaddr = m_ipv4->GetAddress(iface, 0);
    Time revLife = std::max(Time(2 * m_netTraversalTime - 2 * pathHop * m_nodeTraversalTime),
                            m_nodeTraversalTime);

    // Reverse route entry (route back to the RREQ source)
    RoutingTableEntry rt0;
    if (!m_routingTable.LookupRoute(origin, rt0))
    {
        RoutingTableEntry newEntry(dev,
                                   origin,
                                   /*vSeqNo=*/false,
                                   /*seqNo=*/0,
                                   ifaddr,
                                   /*hops=*/AOMDV_INFINITY,
                                   /*nextHop=*/Ipv4Address(),
                                   /*lifetime=*/Seconds(0));
        newEntry.SetFlag(INVALID);
        m_routingTable.AddRoute(newEntry);
        m_routingTable.LookupRoute(origin, rt0);
    }

    bool haveReversePath = false;
    uint32_t srcSeq = rreqHeader.GetOriginSeqno();
    if (rt0.GetSeqNo() < srcSeq)
    {
        // Newer sequence number: reset the reverse route
        rt0.SetSeqNo(srcSeq);
        rt0.SetValidSeqNo(true);
        rt0.SetAdvertisedHops(AOMDV_INFINITY);
        rt0.PathDeleteAll();
        rt0.SetFlag(VALID);
        rt0.SetOutputDevice(dev);
        rt0.SetInterface(ifaddr);
        rt0.PathInsert(src, pathHop, Simulator::Now() + revLife, firstHop);
        rt0.SetLastHopCount(rt0.PathMaxHop());
        haveReversePath = true;
    }
    else if (rt0.GetSeqNo() == srcSeq && rt0.GetFlag() == VALID &&
             rt0.GetAdvertisedHops() > rreqHeader.GetHopCount())
    {
        // ns-2.35 asserts the entry is UP here. A route that went down keeps its sequence
        // number but its advertised hop count was reset to infinity, so accepting same-seqno
        // paths again would break the AOMDV loop-freedom invariant: a newer seqno is required.
        AomdvPath* erp = nullptr;
        if (AomdvPath* rp = rt0.DisjointPathLookup(src, firstHop))
        {
            // Path already known: extend its lifetime
            rp->expire = std::max(rp->expire, Simulator::Now() + revLife);
            haveReversePath = true;
        }
        else if (rt0.NewDisjointPath(src, firstHop))
        {
            int32_t diff = int32_t(pathHop) - int32_t(rt0.PathMinHop());
            if (rt0.PathCount() < m_maxPaths && diff <= int32_t(m_primAltPathLenDiff))
            {
                if (!rt0.PathEmpty())
                {
                    GetCounters().altPathsInserted++;
                }
                rt0.PathInsert(src, pathHop,
                               rt0.PathEmpty() ? Simulator::Now() + revLife : AltExpire(Simulator::Now() + revLife),
                               firstHop);
                rt0.SetLastHopCount(rt0.PathMaxHop());
                haveReversePath = true;
            }
            if (diff > int32_t(m_primAltPathLenDiff))
            {
                m_routingTable.Update(rt0);
                return;
            }
        }
        else if (IsMyOwnAddress(rreqHeader.GetDst()) &&
                 ((erp = rt0.PathLookupLastHop(firstHop)) == nullptr || pathHop > erp->hopCount))
        {
            m_routingTable.Update(rt0);
            return;
        }
    }
    else
    {
        // Older sequence number, or same one with a larger hop count
        return;
    }
    rt0.SyncFromPaths();
    m_routingTable.Update(rt0);
    if (rt0.GetFlag() == VALID)
    {
        ServeQueue(origin, rt0);
    }

    NS_LOG_LOGIC(receiver << " receive RREQ with hop count "
                          << static_cast<uint32_t>(rreqHeader.GetHopCount()) << " ID "
                          << rreqHeader.GetId() << " to destination " << rreqHeader.GetDst());

    Ipv4Address dst = rreqHeader.GetDst();
    RoutingTableEntry rt;
    bool haveRt = m_routingTable.LookupRoute(dst, rt);

    // (i) I am the destination: answer every accepted copy
    if (IsMyOwnAddress(dst))
    {
        if (m_seqNo < rreqHeader.GetDstSeqno())
        {
            m_seqNo = rreqHeader.GetDstSeqno() + 1;
        }
        if (m_seqNo % 2)
        {
            m_seqNo++;
        }
        SendReply(origin,
                  /*hopCount=*/0,
                  /*dst=*/dst,
                  m_seqNo,
                  m_myRouteTimeout,
                  /*nextHop=*/src,
                  /*bcastId=*/id,
                  /*firstHop=*/src,
                  ifaddr);
        return;
    }
    // (ii) I have a fresh enough route: reply once per RREQ (node-disjoint mode); with DestinationOnly
    // (RFC 3561 'D' flag applied by every node) intermediate nodes forward instead
    if (!m_destinationOnly && haveRt && rt.GetFlag() == VALID && rt.GetSeqNo() >= rreqHeader.GetDstSeqno())
    {
        if (haveReversePath && *bcount == 0)
        {
            *bcount = 1;
            if (rt.GetAdvertisedHops() == AOMDV_INFINITY)
            {
                rt.SetAdvertisedHops(rt.PathMaxHop());
            }
            AomdvPath* fwd = rt.PathFind();
            rt.SetError(true);
            Time life = fwd->expire - Simulator::Now();
            Ipv4Address fwdLastHop = fwd->lastHop;
            m_routingTable.Update(rt);
            SendReply(origin,
                      rt.GetAdvertisedHops(),
                      dst,
                      rt.GetSeqNo(),
                      life,
                      src,
                      id,
                      fwdLastHop,
                      ifaddr);
        }
        return;
    }
    // (iii) forward the RREQ, unless it is a duplicate
    if (killPropagation)
    {
        return;
    }
    SocketIpTtlTag tag;
    p->RemovePacketTag(tag);
    if (tag.GetTtl() < 2)
    {
        NS_LOG_DEBUG("TTL exceeded. Drop RREQ origin " << src << " destination " << dst);
        return;
    }
    if (haveRt)
    {
        rreqHeader.SetDstSeqno(std::max(rt.GetSeqNo(), rreqHeader.GetDstSeqno()));
    }
    m_routingTable.LookupRoute(origin, rt0);
    if (rt0.GetAdvertisedHops() == AOMDV_INFINITY)
    {
        rt0.SetAdvertisedHops(rt0.PathMaxHop());
        m_routingTable.Update(rt0);
    }
    rreqHeader.SetHopCount(uint8_t(rt0.GetAdvertisedHops()));
    NS_ASSERT(rt0.PathFind());
    rreqHeader.SetFirstHop(rt0.PathFind()->lastHop);

    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress ifc = j->second;
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag ttl;
        ttl.SetTtl(tag.GetTtl() - 1);
        packet->AddPacketTag(ttl);
        packet->AddHeader(rreqHeader);
        TypeHeader tHeader(AOMDVTYPE_RREQ);
        packet->AddHeader(tHeader);
        m_lastBcastTime = Simulator::Now();
        Simulator::Schedule(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10)),
                            &RoutingProtocol::SendTo,
                            this,
                            socket,
                            packet,
                            BroadcastAddress(ifc));
    }
}

void
RoutingProtocol::SendReply(Ipv4Address origin,
                           uint16_t hopCount,
                           Ipv4Address dst,
                           uint32_t dstSeqNo,
                           Time lifetime,
                           Ipv4Address nextHop,
                           uint32_t bcastId,
                           Ipv4Address firstHop,
                           Ipv4InterfaceAddress iface)
{
    NS_LOG_FUNCTION(this << origin << dst << nextHop);
    RrepHeader rrepHeader(/*prefixSize=*/0,
                          /*hopCount=*/uint8_t(hopCount),
                          /*dst=*/dst,
                          /*dstSeqNo=*/dstSeqNo,
                          /*origin=*/origin,
                          /*lifetime=*/lifetime);
    rrepHeader.SetBcastId(bcastId);
    rrepHeader.SetFirstHop(firstHop);
    Ptr<Packet> packet = Create<Packet>();
    packet->AddHeader(rrepHeader);
    packet->AddHeader(TypeHeader(AOMDVTYPE_RREP));
    SendUnicastControl(packet, nextHop, iface);
}

void
RoutingProtocol::SendReplyAck(Ipv4Address neighbor)
{
    NS_LOG_FUNCTION(this << " to " << neighbor);
    RrepAckHeader h;
    TypeHeader typeHeader(AOMDVTYPE_RREP_ACK);
    Ptr<Packet> packet = Create<Packet>();
    SocketIpTtlTag tag;
    tag.SetTtl(1);
    packet->AddPacketTag(tag);
    packet->AddHeader(h);
    packet->AddHeader(typeHeader);
    RoutingTableEntry toNeighbor;
    m_routingTable.LookupRoute(neighbor, toNeighbor);
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(toNeighbor.GetInterface());
    NS_ASSERT(socket);
    SendTo(socket, packet, neighbor);
}

void
RoutingProtocol::RecvReply(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << " src " << sender);
    RrepHeader rrepHeader;
    p->RemoveHeader(rrepHeader);

    // HELLO (dst == origin): ns-2.35 recvHello() hands it to recvReply() with
    // rp_src = sender, rp_first_hop = me, IP destination = me.
    bool hello = (rrepHeader.GetDst() == rrepHeader.GetOrigin());
    if (hello)
    {
        if (m_enableHello)
        {
            m_nb.Update(rrepHeader.GetDst(), Time(m_allowedHelloLoss * m_helloInterval));
        }
        rrepHeader.SetFirstHop(receiver);
    }
    Ipv4Address dst = rrepHeader.GetDst();
    if (IsMyOwnAddress(dst))
    {
        return;
    }
    uint16_t pathHop = uint16_t(rrepHeader.GetHopCount()) + 1;
    int32_t iface = m_ipv4->GetInterfaceForAddress(receiver);
    Ptr<NetDevice> dev = m_ipv4->GetNetDevice(iface);
    Ipv4InterfaceAddress ifaddr = m_ipv4->GetAddress(iface, 0);
    Time expire = Simulator::Now() + rrepHeader.GetLifeTime();
    Ipv4Address firstHop = rrepHeader.GetFirstHop();

    RoutingTableEntry rt;
    if (!m_routingTable.LookupRoute(dst, rt))
    {
        RoutingTableEntry newEntry(dev,
                                   dst,
                                   /*vSeqNo=*/false,
                                   /*seqNo=*/0,
                                   ifaddr,
                                   /*hops=*/AOMDV_INFINITY,
                                   /*nextHop=*/Ipv4Address(),
                                   /*lifetime=*/Seconds(0));
        newEntry.SetFlag(INVALID);
        m_routingTable.AddRoute(newEntry);
        m_routingTable.LookupRoute(dst, rt);
    }
    bool wasInSearch = (rt.GetFlag() == IN_SEARCH);
    uint32_t seq = rrepHeader.GetDstSeqno();
    if (rt.GetSeqNo() < seq)
    {
        rt.SetSeqNo(seq);
        rt.SetValidSeqNo(true);
        rt.SetAdvertisedHops(AOMDV_INFINITY);
        rt.PathDeleteAll();
        rt.SetFlag(VALID);
        rt.SetOutputDevice(dev);
        rt.SetInterface(ifaddr);
        rt.PathInsert(sender, pathHop, expire, firstHop);
        rt.SetLastHopCount(rt.PathMaxHop());
    }
    else if (rt.GetSeqNo() == seq && rt.GetFlag() == VALID &&
             rt.GetAdvertisedHops() > rrepHeader.GetHopCount())
    {
        // same-seqno update only for an UP entry (see RecvRequest)
        if (AomdvPath* fp = rt.DisjointPathLookup(sender, firstHop))
        {
            fp->expire = std::max(fp->expire, expire);
        }
        else if (rt.NewDisjointPath(sender, firstHop) && rt.PathCount() < m_maxPaths &&
                 int32_t(pathHop) - int32_t(rt.PathMinHop()) <= int32_t(m_primAltPathLenDiff))
        {
            if (!rt.PathEmpty())
            {
                GetCounters().altPathsInserted++;
            }
            rt.PathInsert(sender, pathHop, rt.PathEmpty() ? expire : AltExpire(expire), firstHop);
            rt.SetLastHopCount(rt.PathMaxHop());
        }
        else
        {
            return;
        }
    }
    else
    {
        return;
    }
    rt.SyncFromPaths();
    m_routingTable.Update(rt);
    if (rt.GetFlag() == VALID)
    {
        if (wasInSearch)
        {
            m_addressReqTimer[dst].Cancel();
            m_addressReqTimer.erase(dst);
        }
        ServeQueue(dst, rt);
    }

    // I am the RREP destination (or this is a HELLO): done
    if (hello || IsMyOwnAddress(rrepHeader.GetOrigin()))
    {
        return;
    }

    // Forward the RREP along the head reverse path, once per (origin, bcastId)
    Ipv4Address origin = rrepHeader.GetOrigin();
    RoutingTableEntry rt0;
    uint32_t* bcount = m_rreqIdCache.GetCount(origin, rrepHeader.GetBcastId());
    if (!m_routingTable.LookupRoute(origin, rt0) || rt0.GetFlag() != VALID || bcount == nullptr ||
        *bcount != 0)
    {
        return;
    }
    *bcount = 1;
    AomdvPath* rev = rt0.PathFind();
    NS_ASSERT(rev);
    Ipv4Address revNextHop = rev->nextHop;
    rev->expire = Simulator::Now() + m_activeRouteTimeout;
    rt0.SyncFromPaths();
    m_routingTable.Update(rt0);

    m_routingTable.LookupRoute(dst, rt);
    if (rt.GetAdvertisedHops() == AOMDV_INFINITY)
    {
        rt.SetAdvertisedHops(rt.PathMaxHop());
    }
    rt.SetError(true);
    m_routingTable.Update(rt);

    rrepHeader.SetHopCount(uint8_t(rt.GetAdvertisedHops()));
    rrepHeader.SetFirstHop(rt.PathFind()->lastHop);
    Ptr<Packet> packet = Create<Packet>();
    packet->AddHeader(rrepHeader);
    packet->AddHeader(TypeHeader(AOMDVTYPE_RREP));
    SendUnicastControl(packet, revNextHop, rt0.GetInterface());
}

void
RoutingProtocol::RecvReplyAck(Ipv4Address neighbor)
{
    NS_LOG_FUNCTION(this);
    RoutingTableEntry rt;
    if (m_routingTable.LookupRoute(neighbor, rt))
    {
        rt.m_ackTimer.Cancel();
        rt.SetFlag(VALID);
        m_routingTable.Update(rt);
    }
}

void
RoutingProtocol::RecvError(Ptr<Packet> p, Ipv4Address src)
{
    NS_LOG_FUNCTION(this << " from " << src);
    RerrHeader rerrHeader;
    p->RemoveHeader(rerrHeader);
    RerrHeader out;
    std::pair<Ipv4Address, uint32_t> un;
    while (rerrHeader.RemoveUnDestination(un))
    {
        RoutingTableEntry rt;
        if (!m_routingTable.LookupRoute(un.first, rt) || rt.GetFlag() != VALID ||
            rt.PathLookup(src) == nullptr || rt.GetSeqNo() > un.second)
        {
            continue;
        }
        rt.PathDelete(src);
        if (rt.PathEmpty())
        {
            GetCounters().routeDownAllPaths++;
        }
        else
        {
            GetCounters().pathLossesWithBackup++;
        }
        rt.SetHighestSeqHeard(std::max(rt.GetHighestSeqHeard(), un.second));
        if (rt.PathEmpty())
        {
            rt.SetSeqNo(rt.GetHighestSeqHeard());
            rt.Invalidate(m_deletePeriod);
            if (rt.GetError())
            {
                if (!out.AddUnDestination(rt.GetDestination(), rt.GetSeqNo()))
                {
                    BroadcastRerr(out);
                    out.Clear();
                    out.AddUnDestination(rt.GetDestination(), rt.GetSeqNo());
                }
                rt.SetError(false);
            }
        }
        else
        {
            rt.SyncFromPaths();
        }
        m_routingTable.Update(rt);
    }
    if (out.GetDestCount() != 0)
    {
        BroadcastRerr(out);
    }
}

void
RoutingProtocol::RouteRequestTimerExpire(Ipv4Address dst)
{
    NS_LOG_LOGIC(this);
    RoutingTableEntry toDst;
    if (m_routingTable.LookupValidRoute(dst, toDst))
    {
        SendPacketFromQueue(dst, toDst.GetRoute());
        ServeRepair(dst);
        NS_LOG_LOGIC("route to " << dst << " found");
        return;
    }
    if (m_repairing.count(dst))
    {
        // R3: a local repair makes a single attempt
        m_addressReqTimer.erase(dst);
        FailRepair(dst);
        return;
    }
    /*
     *  If a route discovery has been attempted RreqRetries times at the maximum TTL without
     *  receiving any RREP, all data packets destined for the corresponding destination SHOULD be
     *  dropped from the buffer and a Destination Unreachable message SHOULD be delivered to the
     * application.
     */
    if (toDst.GetRreqCnt() == m_rreqRetries)
    {
        NS_LOG_LOGIC("route discovery to " << dst << " has been attempted RreqRetries ("
                                           << m_rreqRetries << ") times with ttl "
                                           << m_netDiameter);
        m_addressReqTimer.erase(dst);
        ForgetSearch(dst);
        NS_LOG_DEBUG("Route not found. Drop all packets with dst " << dst);
        m_queue.DropPacketWithDst(dst);
        return;
    }

    if (toDst.GetFlag() == IN_SEARCH)
    {
        NS_LOG_LOGIC("Resend RREQ to " << dst << " previous ttl " << toDst.GetHop());
        SendRequest(dst);
    }
    else
    {
        NS_LOG_DEBUG("Route down. Stop search. Drop packet with destination " << dst);
        m_addressReqTimer.erase(dst);
        ForgetSearch(dst);
        m_queue.DropPacketWithDst(dst);
    }
}

void
RoutingProtocol::HelloTimerExpire()
{
    NS_LOG_FUNCTION(this);
    Time offset;
    if (m_lastBcastTime.IsStrictlyPositive())
    {
        offset = Simulator::Now() - m_lastBcastTime;
        NS_LOG_DEBUG("Hello deferred due to last bcast at:" << m_lastBcastTime);
    }
    else
    {
        SendHello();
    }
    m_htimer.Cancel();
    Time diff = m_helloInterval - offset;
    m_htimer.Schedule(std::max(Seconds(0), diff));
    m_lastBcastTime = Seconds(0);
}

void
RoutingProtocol::RreqRateLimitTimerExpire()
{
    NS_LOG_FUNCTION(this);
    m_rreqCount = 0;
    m_rreqRateLimitTimer.Schedule(Seconds(1));
}

void
RoutingProtocol::RerrRateLimitTimerExpire()
{
    NS_LOG_FUNCTION(this);
    m_rerrCount = 0;
    m_rerrRateLimitTimer.Schedule(Seconds(1));
}

void
RoutingProtocol::AckTimerExpire(Ipv4Address neighbor, Time blacklistTimeout)
{
    NS_LOG_FUNCTION(this);
    m_routingTable.MarkLinkAsUnidirectional(neighbor, blacklistTimeout);
}

void
RoutingProtocol::SendHello()
{
    NS_LOG_FUNCTION(this);
    /* Broadcast a RREP with TTL = 1 with the RREP message fields set as follows:
     *   Destination IP Address         The node's IP address.
     *   Destination Sequence Number    The node's latest sequence number.
     *   Hop Count                      0
     *   Lifetime                       AllowedHelloLoss * HelloInterval
     */
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        RrepHeader helloHeader(/*prefixSize=*/0,
                               /*hopCount=*/0,
                               /*dst=*/iface.GetLocal(),
                               /*dstSeqNo=*/m_seqNo,
                               /*origin=*/iface.GetLocal(),
                               /*lifetime=*/Time(m_allowedHelloLoss * m_helloInterval));
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(1);
        packet->AddPacketTag(tag);
        packet->AddHeader(helloHeader);
        TypeHeader tHeader(AOMDVTYPE_RREP);
        packet->AddHeader(tHeader);
        // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
        Ipv4Address destination;
        if (iface.GetMask() == Ipv4Mask::GetOnes())
        {
            destination = Ipv4Address("255.255.255.255");
        }
        else
        {
            destination = iface.GetBroadcast();
        }
        Time jitter = MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10));
        Simulator::Schedule(jitter, &RoutingProtocol::SendTo, this, socket, packet, destination);
    }
}

void
RoutingProtocol::SendPacketFromQueue(Ipv4Address dst, Ptr<Ipv4Route> route)
{
    NS_LOG_FUNCTION(this);
    QueueEntry queueEntry;
    while (m_queue.Dequeue(dst, queueEntry))
    {
        DeferredRouteOutputTag tag;
        Ptr<Packet> p = ConstCast<Packet>(queueEntry.GetPacket());
        if (p->RemovePacketTag(tag) && tag.GetInterface() != -1 &&
            tag.GetInterface() != m_ipv4->GetInterfaceForDevice(route->GetOutputDevice()))
        {
            NS_LOG_DEBUG("Output device doesn't match. Dropped.");
            return;
        }
        UnicastForwardCallback ucb = queueEntry.GetUnicastForwardCallback();
        Ipv4Header header = queueEntry.GetIpv4Header();
        header.SetSource(route->GetSource());
        header.SetTtl(header.GetTtl() +
                      1); // compensate extra TTL decrement by fake loopback routing
        ucb(route, p, header);
    }
}

Ptr<Socket>
RoutingProtocol::FindSocketWithInterfaceAddress(Ipv4InterfaceAddress addr) const
{
    NS_LOG_FUNCTION(this << addr);
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        if (iface == addr)
        {
            return socket;
        }
    }
    Ptr<Socket> socket;
    return socket;
}

Ptr<Socket>
RoutingProtocol::FindSubnetBroadcastSocketWithInterfaceAddress(Ipv4InterfaceAddress addr) const
{
    NS_LOG_FUNCTION(this << addr);
    for (auto j = m_socketSubnetBroadcastAddresses.begin();
         j != m_socketSubnetBroadcastAddresses.end();
         ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        if (iface == addr)
        {
            return socket;
        }
    }
    Ptr<Socket> socket;
    return socket;
}

void
RoutingProtocol::UseHeadPath(RoutingTableEntry& rt, bool transit)
{
    AomdvPath* head = rt.PathFind();
    NS_ASSERT(head);
    head->expire = Simulator::Now() + m_activeRouteTimeout;
    head->used = true;
    if (transit)
    {
        rt.SetError(true);
    }
    rt.SyncFromPaths();
    m_routingTable.Update(rt);
}

Ptr<Ipv4Route>
RoutingProtocol::UseDrawnPath(RoutingTableEntry& rt, bool transit)
{
    const Time now = Simulator::Now();
    std::vector<size_t> idx;
    double sum = 0.0;
    const auto& paths = rt.GetPaths();
    for (size_t i = 0; i < paths.size(); ++i)
    {
        if (paths[i].expire > now)
        {
            idx.push_back(i);
            sum += DrawWeight(paths[i].hopCount);
        }
    }
    if (idx.size() < 2)
    {
        UseHeadPath(rt, transit); // one usable path: AOMDV behaviour
        return rt.GetRoute();
    }
    if (!m_pathRv)
        m_pathRv = CreateObject<UniformRandomVariable>();
    size_t pick = idx.back();
    double u = m_pathRv->GetValue(0.0, sum);
    for (size_t i : idx)
    {
        u -= DrawWeight(paths[i].hopCount);
        if (u <= 0.0)
        {
            pick = i;
            break;
        }
    }
    ++s_selTotal;
    if (pick != 0)
        ++s_selNonHead;
    AomdvPath* p = rt.PathAt(pick);
    p->expire = now + m_activeRouteTimeout;
    p->used = true;
    const Ipv4Address gw = p->nextHop;
    if (transit)
    {
        rt.SetError(true);
    }
    rt.SyncFromPaths();
    m_routingTable.Update(rt);
    Ptr<Ipv4Route> base = rt.GetRoute();
    Ptr<Ipv4Route> r = Create<Ipv4Route>();
    r->SetDestination(base->GetDestination());
    r->SetSource(base->GetSource());
    r->SetOutputDevice(base->GetOutputDevice());
    r->SetGateway(gw);
    return r;
}

void
RoutingProtocol::ForgetSearch(Ipv4Address dst)
{
    // ns-3 AODV deletes the entry after a failed discovery. AOMDV must not: the entry keeps the
    // destination sequence number, and forgetting it lets an old same-seqno advertisement be
    // accepted again as "newer", which breaks loop freedom (ns-2.35 never deletes entries).
    RoutingTableEntry e;
    if (m_routingTable.LookupRoute(dst, e))
    {
        e.Invalidate(m_deletePeriod);
        e.SetFlag(INVALID);
        e.SetHop(0); // the next discovery restarts the expanding ring search
        e.SetRreqCnt(0);
        m_routingTable.Update(e);
    }
}

void
RoutingProtocol::HandleLinkFailure(Ipv4Address nb)
{
    ++s_linkBreaks;
    NS_LOG_FUNCTION(this << nb);
    // ns-2.35 nb_delete(): the neighbour set changed -> own seqno += 2
    m_seqNo += 2;
    // ns-2.35 handle_link_failure(): remove every path through nb
    RerrHeader out;
    for (const Ipv4Address& d : m_routingTable.GetDestinations())
    {
        RoutingTableEntry rt;
        if (!m_routingTable.LookupRoute(d, rt) || rt.GetFlag() != VALID ||
            rt.PathLookup(nb) == nullptr)
        {
            continue;
        }
        rt.PathDelete(nb);
        if (rt.PathEmpty())
        {
            GetCounters().routeDownAllPaths++;
        }
        else
        {
            GetCounters().pathLossesWithBackup++;
        }
        if (rt.PathEmpty())
        {
            rt.SetSeqNo(std::max(rt.GetSeqNo() + 1, rt.GetHighestSeqHeard()));
            if (rt.GetError() && m_localRepair && !m_repairing.count(rt.GetDestination()))
            {
                // R3: local repair instead of a RERR (the RERR is sent if the repair fails)
                const Ipv4Address d0 = rt.GetDestination();
                m_repairing.insert(d0);
                ++s_repairStart;
                rt.SetError(false);
                rt.Invalidate(m_deletePeriod);
                m_routingTable.Update(rt);
                Simulator::ScheduleNow(&RoutingProtocol::SendRequest, this, d0);
                continue;
            }
            if (rt.GetError())
            {
                if (!out.AddUnDestination(rt.GetDestination(), rt.GetSeqNo()))
                {
                    BroadcastRerr(out);
                    out.Clear();
                    out.AddUnDestination(rt.GetDestination(), rt.GetSeqNo());
                }
                rt.SetError(false);
            }
            rt.Invalidate(m_deletePeriod);
        }
        else
        {
            rt.SyncFromPaths();
        }
        m_routingTable.Update(rt);
    }
    if (out.GetDestCount() != 0)
    {
        BroadcastRerr(out);
    }
}

void
RoutingProtocol::BroadcastRerr(const RerrHeader& rerrHeader)
{
    NS_LOG_FUNCTION(this);
    // RERR rate limit kept identical to ns-3 AODV
    if (m_rerrCount == m_rerrRateLimit)
    {
        NS_ASSERT(m_rerrRateLimitTimer.IsRunning());
        NS_LOG_LOGIC("RerrRateLimit reached; suppressing RERR");
        return;
    }
    m_rerrCount++;
    ++s_rerrSent;
    for (auto i = m_socketAddresses.begin(); i != m_socketAddresses.end(); ++i)
    {
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(1);
        packet->AddPacketTag(tag);
        packet->AddHeader(rerrHeader);
        packet->AddHeader(TypeHeader(AOMDVTYPE_RERR));
        Simulator::Schedule(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10)),
                            &RoutingProtocol::SendTo,
                            this,
                            i->first,
                            packet,
                            BroadcastAddress(i->second));
    }
}

void
RoutingProtocol::SendUnicastControl(Ptr<Packet> packet,
                                    Ipv4Address nextHop,
                                    Ipv4InterfaceAddress iface)
{
    NS_LOG_FUNCTION(this << nextHop);
    // ns-2 sends unicast control packets straight to the MAC next hop. The
    // equivalent here is an explicit one-hop route, so no route-table entry to
    // the neighbour is needed (ns-2 AOMDV keeps no such entries).
    int32_t ifIndex = m_ipv4->GetInterfaceForAddress(iface.GetLocal());
    NS_ASSERT(ifIndex >= 0);
    UdpHeader udp;
    udp.SetSourcePort(AOMDV_PORT);
    udp.SetDestinationPort(AOMDV_PORT);
    if (Node::ChecksumEnabled())
    {
        udp.EnableChecksums();
        udp.InitializeChecksum(iface.GetLocal(), nextHop, UdpL4Protocol::PROT_NUMBER);
    }
    packet->AddHeader(udp);
    SocketIpTtlTag tag;
    tag.SetTtl(1);
    packet->AddPacketTag(tag);
    Ptr<Ipv4Route> route = Create<Ipv4Route>();
    route->SetDestination(nextHop);
    route->SetGateway(nextHop);
    route->SetSource(iface.GetLocal());
    route->SetOutputDevice(m_ipv4->GetNetDevice(ifIndex));
    m_ipv4->Send(packet, iface.GetLocal(), nextHop, UdpL4Protocol::PROT_NUMBER, route);
}

void
RoutingProtocol::ServeQueue(Ipv4Address dst, const RoutingTableEntry& rt)
{
    if (rt.GetFlag() == VALID && m_queue.Find(dst))
    {
        SendPacketFromQueue(dst, rt.GetRoute());
    }
    if (rt.GetFlag() == VALID)
    {
        ServeRepair(dst);
    }
}

Ipv4Address
RoutingProtocol::BroadcastAddress(const Ipv4InterfaceAddress& iface) const
{
    // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
    if (iface.GetMask() == Ipv4Mask::GetOnes())
    {
        return Ipv4Address("255.255.255.255");
    }
    return iface.GetBroadcast();
}

uint64_t RoutingProtocol::s_selTotal = 0, RoutingProtocol::s_selNonHead = 0;
uint64_t RoutingProtocol::s_dataDec = 0, RoutingProtocol::s_headChoice = 0;
uint64_t RoutingProtocol::s_linkBreaks = 0, RoutingProtocol::s_rerrSent = 0;

void
RoutingProtocol::CountDecision(const RoutingTableEntry& rt) const
{
    ++s_dataDec;
    if (ProbabilisticPaths() || LearningPaths())
        return; // counted as s_selTotal by the selection itself
    const Time now = Simulator::Now();
    uint32_t valid = 0;
    for (const auto& path : rt.GetPaths())
        valid += path.expire > now;
    if (valid >= 2)
    {
        ++s_headChoice;
    }
}
uint64_t RoutingProtocol::s_qUpd = 0, RoutingProtocol::s_qExplore = 0;
uint64_t RoutingProtocol::s_modeTicks[3] = {0, 0, 0};
double RoutingProtocol::s_tviSum = 0.0;
uint64_t RoutingProtocol::s_modeSwitches = 0, RoutingProtocol::s_refresh = 0, RoutingProtocol::s_repairStart = 0,
         RoutingProtocol::s_repairOk = 0, RoutingProtocol::s_repairFail = 0, RoutingProtocol::s_repairQueued = 0,
         RoutingProtocol::s_repairFlushed = 0, RoutingProtocol::s_salvage = 0, RoutingProtocol::s_lifeScaled = 0,
         RoutingProtocol::s_discOverride = 0, RoutingProtocol::s_refreshGated = 0,
         RoutingProtocol::s_qKept = 0, RoutingProtocol::s_qScaledInit = 0;
double RoutingProtocol::s_ackRatioSum = 0.0;
uint64_t RoutingProtocol::s_hqaDecisions[3] = {0, 0, 0};
uint64_t RoutingProtocol::s_hqaEvaluations = 0;

bool
RoutingProtocol::IsOwnControl(Ptr<const Packet> p)
{
    AomdvCtrlTag t;
    return p && p->PeekPacketTag(t);
}

double
RoutingProtocol::GetEnergyFraction() const
{
    Ptr<Node> node = m_ipv4 ? m_ipv4->GetObject<Node>() : nullptr;
    if (!node)
        return 1.0;
    Ptr<energy::EnergySourceContainer> esc = node->GetObject<energy::EnergySourceContainer>();
    if (!esc || esc->GetN() == 0)
        return 1.0;
    Ptr<energy::BasicEnergySource> src = DynamicCast<energy::BasicEnergySource>(esc->Get(0));
    if (!src || src->GetInitialEnergy() <= 0.0)
        return 1.0;
    return std::min(1.0, std::max(0.0, src->GetRemainingEnergy() / src->GetInitialEnergy()));
}

Ptr<Ipv4Route>
RoutingProtocol::UseLearntPath(RoutingTableEntry& rt, bool transit, Ipv4Address& nh)
{
    const Time now = Simulator::Now();
    const Ipv4Address dst = rt.GetDestination();
    const auto& paths = rt.GetPaths();
    std::vector<size_t> idx;
    double sumInv = 0.0;
    for (size_t i = 0; i < paths.size(); ++i)
    {
        if (paths[i].expire > now)
        {
            idx.push_back(i);
            sumInv += 1.0 / std::max<uint16_t>(1, paths[i].hopCount);
        }
    }
    if (idx.empty())
        idx.push_back(0); // head path (expiry refreshed below, as AOMDV)
    // Q of a path not yet learnt (or re-inserted): normalised inverse hop count over the valid paths
    double maxInv = 0.0, maxLearnt = -1.0;
    for (size_t i : idx)
    {
        auto& e = m_q[{dst.Get(), paths[i].nextHop.Get()}];
        if (e.born != paths[i].born)
        {
            if (m_qMemory > Seconds(0) && e.tx > 0 && now - e.lastUpd <= m_qMemory)
            {
                e.born = paths[i].born; // same next hop re-inserted: the link evidence is kept
                ++s_qKept;
            }
            else
            {
                e = QEntry();
                e.born = paths[i].born;
            }
        }
        maxInv = std::max(maxInv, 1.0 / std::max<uint16_t>(1, paths[i].hopCount));
        if (e.tx > 0)
            maxLearnt = std::max(maxLearnt, e.q);
    }
    for (size_t i : idx)
    {
        auto& e = m_q[{dst.Get(), paths[i].nextHop.Get()}];
        if (e.tx == 0)
        {
            const double inv = 1.0 / std::max<uint16_t>(1, paths[i].hopCount);
            if (m_qScaledPrior && maxLearnt > 0.0 && m_pathSelection != "HQA")
            {
                e.q = maxLearnt * inv / maxInv;
                ++s_qScaledInit;
            }
            else
            {
                e.q = sumInv > 0.0 ? inv / sumInv : 1.0;
            }
        }
    }
    size_t pick = idx.front();
    double eps = m_epsilon; // QMAODV
    bool headOnly = false;  // SA BYPASS, HQA AODV mode
    bool alternate = false; // HQA mixed mode
    if (SelfAdaptive())
    {
        eps = m_mode == GREEDY ? 0.0 : m_exploreEpsilon;
        headOnly = m_mode == BYPASS;
        // learning first: when the learnt Q values discriminate between the valid paths, follow them in every
        // mode; the TVI-driven exploration or head-path fallback applies only while learning is uninformative
        if (m_discMargin > 0.0 && m_mode != GREEDY && idx.size() >= 2 && QDiscriminates(dst, paths, idx))
        {
            eps = 0.0;
            headOnly = false;
            ++s_discOverride;
        }
    }
    else if (m_pathSelection == "HQA")
    {
        auto hm = m_hqaMode.find(dst);
        const Mode m = hm == m_hqaMode.end() ? BYPASS : hm->second; // too few samples: AODV route
        ++s_hqaDecisions[m];
        eps = m_hqaEps;
        headOnly = m == BYPASS;
        alternate = m == EXPLORE;
    }
    if (idx.size() >= 2 && headOnly)
    {
        ++s_selTotal; // decision with >= 2 valid paths, head path kept
    }
    else if (idx.size() >= 2 && alternate && (m_hqaMix[dst]++ % 2 == 1))
    {
        ++s_selTotal; // HQA-R mixed mode: every second packet takes the AODV (head) route
    }
    else if (idx.size() >= 2)
    {
        if (!m_pathRv)
            m_pathRv = CreateObject<UniformRandomVariable>();
        if (m_pathRv->GetValue(0.0, 1.0) < eps)
        {
            pick = idx[std::min<size_t>(idx.size() - 1, size_t(m_pathRv->GetValue(0.0, double(idx.size()))))];
            ++s_qExplore;
        }
        else
        {
            double best = -1e300;
            for (size_t i : idx)
            {
                const double q = m_q[{dst.Get(), paths[i].nextHop.Get()}].q;
                if (q > best + 1e-12 || (std::fabs(q - best) <= 1e-12 && paths[i].hopCount < paths[pick].hopCount))
                {
                    best = q;
                    pick = i;
                }
            }
        }
        ++s_selTotal;
        if (pick != 0)
            ++s_selNonHead;
    }
    AomdvPath* p = rt.PathAt(pick);
    p->expire = now + m_activeRouteTimeout;
    p->used = true;
    nh = p->nextHop;
    if (transit)
        rt.SetError(true);
    rt.SyncFromPaths();
    m_routingTable.Update(rt);
    Ptr<Ipv4Route> base = rt.GetRoute();
    Ptr<Ipv4Route> r = Create<Ipv4Route>();
    r->SetDestination(base->GetDestination());
    r->SetSource(base->GetSource());
    r->SetOutputDevice(base->GetOutputDevice());
    r->SetGateway(nh);
    return r;
}

void
RoutingProtocol::QAcked(Ptr<const WifiMpdu> mpdu)
{
    if (mpdu && mpdu->GetHeader().IsData())
    {
        ++m_winAck;
    }
    QFeedback(mpdu, true);
}

void
RoutingProtocol::QFeedback(Ptr<const WifiMpdu> mpdu, bool acked)
{
    if (!mpdu || !mpdu->GetHeader().IsData())
        return;
    QChoiceTag t;
    if (!mpdu->GetPacket()->PeekPacketTag(t))
        return;
    const double delay = std::max(0.0, (Simulator::Now() - t.m_t).GetSeconds());
    if (m_pathSelection == "HQA")
    {
        HqaFeedback(t.m_dst, t.m_nh, acked, delay, t.m_head, t.m_hops);
        return;
    }
    auto it = m_q.find({t.m_dst.Get(), t.m_nh.Get()});
    if (it == m_q.end())
        return;
    const double r = m_w1 * (acked ? 1.0 : 0.0) +
                     m_w2 * (m_delayRef > 0.0 ? 1.0 / (1.0 + delay / m_delayRef) : 1.0 / (1.0 + delay));
    // max_a' Q(dst, a') over the valid paths of this node (QMAODV: the node's own table)
    double maxQ = 0.0;
    RoutingTableEntry rt;
    if (m_routingTable.LookupRoute(t.m_dst, rt))
    {
        for (const auto& p : rt.GetPaths())
        {
            auto q = m_q.find({t.m_dst.Get(), p.nextHop.Get()});
            if (q != m_q.end() && q->second.born == p.born)
                maxQ = std::max(maxQ, q->second.q);
        }
    }
    QEntry& e = it->second;
    ++s_qUpd;
    e.q = (1.0 - m_alpha) * e.q + m_alpha * (r + m_gamma * maxQ);
    ++e.tx;
    e.lastUpd = Simulator::Now();
}

void
RoutingProtocol::AdaptTick()
{
    // QMAODV: exploration decreases by EpsilonStep every AdaptInterval, floor 0
    m_epsilon = std::max(0.0, m_epsilon - m_epsilonStep);
    m_adaptTimer.Schedule(m_adaptInterval);
}

// ============================================================================ H-SAQMAODV

void
RoutingProtocol::TviTick()
{
    // TVI: EWMA of the Jaccard distance between consecutive neighbour sets (Hello neighbour table). Persistence
    // filter: a neighbour counts as present until it has been absent from the table for more than TviMemory, so
    // that short absences caused by lost Hello messages (fading) are not counted as topology changes.
    const Time now = Simulator::Now();
    for (const Ipv4Address& a : m_nb.GetNeighbors())
    {
        m_lastSeen[a] = now;
    }
    std::set<Ipv4Address> nb;
    for (auto it = m_lastSeen.begin(); it != m_lastSeen.end();)
    {
        if (now - it->second <= m_tviMemory)
        {
            nb.insert(it->first);
            ++it;
        }
        else
        {
            it = m_lastSeen.erase(it);
        }
    }
    if (m_prevNbValid)
    {
        size_t inter = 0;
        for (const Ipv4Address& a : nb)
        {
            inter += m_prevNb.count(a);
        }
        const size_t uni = nb.size() + m_prevNb.size() - inter;
        const double j = uni ? double(uni - inter) / double(uni) : 0.0;
        m_tvi = m_tviBeta * m_tvi + (1.0 - m_tviBeta) * j;
    }
    m_prevNb = nb;
    m_prevNbValid = true;
    // smoothed MAC delivery ratio of this node's unicast data frames (channel gate of R2)
    // (the window accumulates over periods until it holds at least five frames)
    if (m_winAck + m_winDrop >= 5)
    {
        const double r = double(m_winAck) / double(m_winAck + m_winDrop);
        m_ackRatio = m_tviBeta * m_ackRatio + (1.0 - m_tviBeta) * r;
        m_winAck = m_winDrop = 0;
    }
    s_ackRatioSum += m_ackRatio;
    if (m_fixedMode.empty())
    {
        // three modes with hysteresis (Schmitt thresholds tau +/- delta) and a dwell time
        Mode want = m_mode;
        const double up1 = m_tauLow + m_tauDelta, up2 = m_tauHigh + m_tauDelta;
        const double dn1 = m_tauLow - m_tauDelta, dn2 = m_tauHigh - m_tauDelta;
        switch (m_mode)
        {
        case GREEDY:
            want = m_tvi > up2 ? BYPASS : (m_tvi > up1 ? EXPLORE : GREEDY);
            break;
        case EXPLORE:
            want = m_tvi > up2 ? BYPASS : (m_tvi < dn1 ? GREEDY : EXPLORE);
            break;
        case BYPASS:
            want = m_tvi < dn1 ? GREEDY : (m_tvi < dn2 ? EXPLORE : BYPASS);
            break;
        }
        if (want == m_mode)
        {
            m_pendingTicks = 0;
        }
        else
        {
            m_pendingTicks = (want == m_pendingMode) ? m_pendingTicks + 1 : 1;
            m_pendingMode = want;
            if (m_pendingTicks >= m_modeDwell)
            {
                m_mode = want;
                m_pendingTicks = 0;
                ++s_modeSwitches;
            }
        }
    }
    ++s_modeTicks[m_mode];
    s_tviSum += m_tvi;
    m_tviTimer.Schedule(m_tviPeriod);
}

bool
RoutingProtocol::QDiscriminates(Ipv4Address dst, const std::vector<AomdvPath>& paths, const std::vector<size_t>& idx)
{
    double q1 = -1e300, q2 = -1e300;
    uint32_t n1 = 0, n2 = 0;
    for (size_t i : idx)
    {
        const QEntry& e = m_q[{dst.Get(), paths[i].nextHop.Get()}];
        if (e.q > q1)
        {
            q2 = q1;
            n2 = n1;
            q1 = e.q;
            n1 = e.tx;
        }
        else if (e.q > q2)
        {
            q2 = e.q;
            n2 = e.tx;
        }
    }
    if (n1 < m_discSamples || n2 < m_discSamples || q1 <= 0.0)
    {
        return false;
    }
    return (q1 - q2) >= m_discMargin * q1;
}

Time
RoutingProtocol::AltExpire(Time expire)
{
    if (!SelfAdaptive() || !m_pathLifeControl || m_mode == EXPLORE)
    {
        return expire;
    }
    const Time now = Simulator::Now();
    const double f = m_mode == GREEDY ? m_lifeScaleStable : m_lifeScaleVolatile;
    ++s_lifeScaled;
    return now + Seconds(std::max(0.0, (expire - now).GetSeconds()) * f);
}

void
RoutingProtocol::MaybeRefresh(Ipv4Address dst, const RoutingTableEntry& rt)
{
    if (m_refreshTvi > 0.0 ? m_tvi <= m_refreshTvi : m_mode != BYPASS)
    {
        return;
    }
    const Time now = Simulator::Now();
    uint32_t valid = 0;
    for (const auto& p : rt.GetPaths())
    {
        valid += p.expire > now;
    }
    if (valid > 1)
    {
        return;
    }
    auto it = m_lastRefresh.find(dst);
    if (it != m_lastRefresh.end() && now - it->second < m_refreshHoldoff)
    {
        return;
    }
    if (m_refreshAckThreshold > 0.0 && m_ackRatio < m_refreshAckThreshold)
    {
        ++s_refreshGated; // breaks are likely due to channel losses: rediscovery would only add load
        return;
    }
    m_lastRefresh[dst] = now;
    SendRefreshRequest(dst);
}

void
RoutingProtocol::SendRefreshRequest(Ipv4Address dst)
{
    RoutingTableEntry rt;
    if (!m_routingTable.LookupValidRoute(dst, rt) || m_rreqCount == m_rreqRateLimit)
    {
        return;
    }
    m_rreqCount++;
    ++s_refresh;
    // the destination answers with a newer sequence number: the source replaces the route set by fresh paths
    const uint16_t ttl = std::min<uint16_t>(rt.GetHop() + m_ttlIncrement, m_netDiameter);
    RreqHeader rreqHeader;
    rreqHeader.SetDst(dst);
    rreqHeader.SetDstSeqno(rt.GetSeqNo());
    m_seqNo += 2;
    rreqHeader.SetOriginSeqno(m_seqNo);
    rreqHeader.SetHopCount(0);
    m_requestId++;
    rreqHeader.SetId(m_requestId);
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ipv4InterfaceAddress iface = j->second;
        rreqHeader.SetOrigin(iface.GetLocal());
        m_rreqIdCache.IsDuplicate(iface.GetLocal(), m_requestId);
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(ttl);
        packet->AddPacketTag(tag);
        packet->AddHeader(rreqHeader);
        packet->AddHeader(TypeHeader(AOMDVTYPE_RREQ));
        m_lastBcastTime = Simulator::Now();
        Simulator::Schedule(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10)),
                            &RoutingProtocol::SendTo,
                            this,
                            j->first,
                            packet,
                            BroadcastAddress(iface));
    }
}

void
RoutingProtocol::ServeRepair(Ipv4Address dst)
{
    if (!m_repairing.count(dst))
    {
        return;
    }
    m_repairing.erase(dst);
    ++s_repairOk;
    auto it = m_repairQ.find(dst);
    if (it == m_repairQ.end())
    {
        return;
    }
    std::deque<RepairItem> q;
    q.swap(it->second);
    m_repairQ.erase(it);
    for (auto& e : q)
    {
        ++s_repairFlushed;
        Forwarding(e.p, e.header, e.ucb, e.ecb);
    }
}

void
RoutingProtocol::FailRepair(Ipv4Address dst)
{
    m_repairing.erase(dst);
    m_repairQ.erase(dst);
    ++s_repairFail;
    RoutingTableEntry rt;
    uint32_t seq = 0;
    if (m_routingTable.LookupRoute(dst, rt))
    {
        seq = rt.GetSeqNo();
    }
    ForgetSearch(dst);
    m_queue.DropPacketWithDst(dst);
    RerrHeader rerr;
    rerr.AddUnDestination(dst, seq);
    BroadcastRerr(rerr);
}

void
RoutingProtocol::Salvage(Ptr<const WifiMpdu> mpdu)
{
    if (!mpdu || !mpdu->GetHeader().IsData())
    {
        return;
    }
    Ptr<Packet> p = mpdu->GetPacket()->Copy();
    SalvageTag st;
    if (p->PeekPacketTag(st))
    {
        return; // salvaged once already
    }
    LlcSnapHeader llc;
    if (p->RemoveHeader(llc) == 0 || llc.GetType() != Ipv4L3Protocol::PROT_NUMBER)
    {
        return;
    }
    Ipv4Header ip;
    if (p->RemoveHeader(ip) == 0 || ip.GetProtocol() != UdpL4Protocol::PROT_NUMBER)
    {
        return;
    }
    UdpHeader udp;
    if (p->PeekHeader(udp) == 0 || udp.GetDestinationPort() == AOMDV_PORT)
    {
        return; // control packets are not salvaged
    }
    const Ipv4Address dst = ip.GetDestination();
    RoutingTableEntry rt;
    if (dst.IsBroadcast() || IsMyOwnAddress(dst) || !m_routingTable.LookupValidRoute(dst, rt))
    {
        return;
    }
    // the link-failure handling has already removed the paths through the failed next hop
    Ptr<Ipv4Route> route = rt.GetRoute();
    if (!route || route->GetGateway() == Ipv4Address())
    {
        return;
    }
    QChoiceTag qt;
    p->RemovePacketTag(qt); // the new transmission is not credited to the earlier choice
    p->AddPacketTag(st);
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (!l3)
    {
        return;
    }
    ++s_salvage;
    l3->SendWithHeader(p, ip, route);
}

// ============================================================================ HQA-R

double
RoutingProtocol::MaxQ(Ipv4Address dst)
{
    double m = 0.0;
    RoutingTableEntry rt;
    if (m_routingTable.LookupRoute(dst, rt))
    {
        const Time now = Simulator::Now();
        for (const auto& p : rt.GetPaths())
        {
            auto q = m_q.find({dst.Get(), p.nextHop.Get()});
            if (p.expire > now && q != m_q.end() && q->second.born == p.born)
            {
                m = std::max(m, q->second.q);
            }
        }
    }
    return m;
}

double
RoutingProtocol::HqaUpdate(Ipv4Address dst, Ipv4Address nh, double r, double v)
{
    auto it = m_q.find({dst.Get(), nh.Get()});
    if (it == m_q.end())
    {
        return 0.0;
    }
    QEntry& e = it->second;
    const double td = (1.0 - m_gamma) * r + m_gamma * v - e.q; // normalised target, Q in [0, 1]
    e.q = std::min(1.0, std::max(0.0, e.q + m_alpha * td));
    ++e.tx;
    e.lastUpd = Simulator::Now();
    ++s_qUpd;
    auto& w = m_td[dst];
    w.push_back(td);
    while (w.size() > m_hqaWindow)
    {
        w.pop_front();
    }
    return td;
}

void
RoutingProtocol::HqaFeedback(Ipv4Address dst, Ipv4Address nh, bool acked, double delay, bool viaHead, uint8_t hops)
{
    auto l = m_lq.find(nh);
    const double lq = 0.9 * (l != m_lq.end() ? l->second : 1.0) + 0.1 * (acked ? 1.0 : 0.0);
    m_lq[nh] = lq;
    const double ws = std::max(1e-9, m_hqaWL + m_hqaWE + m_hqaWD);
    const double r = acked ? (m_hqaWL * lq + m_hqaWE * GetEnergyFraction() +
                              m_hqaWD * std::exp(-delay / std::max(1e-9, m_hqaDelayTau.GetSeconds()))) / ws
                           : 0.0;
    const double v = acked ? MaxQ(dst) : 0.0;
    HqaUpdate(dst, nh, r, v);
    if (viaHead)
    {
        // AODV-assisted dual update: an extra training sample from the AODV (head) route
        if (acked)
        {
            HqaUpdate(dst, nh, m_hqaRmax / std::max<uint8_t>(1, hops), MaxQ(dst));
        }
        else
        {
            RoutingTableEntry rt;
            uint32_t valid = 0;
            if (m_routingTable.LookupRoute(dst, rt))
            {
                for (const auto& p : rt.GetPaths())
                {
                    valid += p.expire > Simulator::Now() && p.nextHop != nh;
                }
            }
            HqaUpdate(dst, nh, valid ? 0.5 : 0.0, valid ? 0.5 : 0.0); // minor void: neutral; severe: negative
        }
    }
}

void
RoutingProtocol::HqaTick()
{
    // Bayesian stability of the Q updates: Normal / Inverse-Gamma model of the TD errors, Gibbs sampling;
    // UF = sigma^2 - k mu selects the Q route, the alternation, or the AODV (head) route per destination
    const double mu0 = 0.0, tau0 = 1.0, a0 = 2.0, b0 = 0.01;
    for (auto& kv : m_td)
    {
        const auto& x = kv.second;
        if (x.size() < m_hqaMinSamples)
        {
            continue;
        }
        const double n = double(x.size());
        double sum = 0.0;
        for (double v : x)
        {
            sum += v;
        }
        double mu = mu0, s2 = b0 / (a0 - 1.0), muAcc = 0.0, s2Acc = 0.0;
        uint32_t kept = 0;
        for (uint32_t t = 0; t < m_hqaIter; ++t)
        {
            const double prec = 1.0 / s2;
            const double pp = n * prec + tau0;
            const double pm = (tau0 * mu0 + prec * sum) / pp;
            mu = m_normRv->GetValue(pm, 1.0 / pp, 1e9);
            double ss = 0.0;
            for (double v : x)
            {
                ss += (v - mu) * (v - mu);
            }
            const double g = m_gammaRv->GetValue(a0 + n / 2.0, 1.0 / (b0 + ss / 2.0));
            s2 = 1.0 / std::max(g, 1e-12);
            if (t >= m_hqaBurn)
            {
                muAcc += mu;
                s2Acc += s2;
                ++kept;
            }
        }
        if (kept == 0)
        {
            continue;
        }
        const double uf = s2Acc / kept - m_hqaK * (muAcc / kept);
        m_hqaMode[kv.first] = uf <= m_hqaTheta1 ? GREEDY : (uf >= m_hqaTheta2 ? BYPASS : EXPLORE);
        ++s_hqaEvaluations;
    }
    m_hqaTimer.Schedule(m_hqaInterval);
}

std::vector<RoutingProtocol::RouteSnapshot>
RoutingProtocol::GetValidRoutes()
{
    std::vector<RouteSnapshot> v;
    for (const Ipv4Address& d : m_routingTable.GetDestinations())
    {
        RoutingTableEntry rt;
        if (m_routingTable.LookupValidRoute(d, rt))
        {
            v.push_back({d, rt.GetSeqNo(), rt.GetAdvertisedHops(), rt.GetPaths()});
        }
    }
    return v;
}

RoutingProtocol::Counters&
RoutingProtocol::GetCounters()
{
    static Counters c;
    return c;
}

void
RoutingProtocol::DoInitialize()
{
    NS_LOG_FUNCTION(this);

    NS_ABORT_MSG_IF(m_ttlStart > m_netDiameter,
                    "AOMDV: configuration error, TtlStart ("
                        << m_ttlStart << ") must be less than or equal to NetDiameter ("
                        << m_netDiameter << ").");

    if (m_enableHello)
    {
        m_htimer.SetFunction(&RoutingProtocol::HelloTimerExpire, this);
        uint32_t startTime = m_uniformRandomVariable->GetInteger(0, 100);
        NS_LOG_DEBUG("Starting at time " << startTime << "ms");
        m_htimer.Schedule(MilliSeconds(startTime));
    }
    Ipv4RoutingProtocol::DoInitialize();
}

} // namespace hsaqmaodv
} // namespace ns3
