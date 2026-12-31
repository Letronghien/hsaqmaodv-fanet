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
 */
#ifndef HSAQMAODVROUTINGPROTOCOL_H
#define HSAQMAODVROUTINGPROTOCOL_H

#include "hsaqmaodv-dpd.h"
#include "hsaqmaodv-neighbor.h"
#include "hsaqmaodv-packet.h"
#include "hsaqmaodv-rqueue.h"
#include "hsaqmaodv-rtable.h"

#include "ns3/ipv4-interface.h"
#include "ns3/ipv4-l3-protocol.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/node.h"
#include "ns3/output-stream-wrapper.h"
#include "ns3/random-variable-stream.h"

#include "ns3/timer.h"

#include <algorithm>
#include <deque>
#include <map>
#include <set>
#include <tuple>

namespace ns3
{

class WifiMpdu;
enum WifiMacDropReason : uint8_t; // opaque enum declaration

namespace hsaqmaodv
{
/**
 * @ingroup hsaqmaodv
 *
 * @brief AOMDV routing protocol
 */
class RoutingProtocol : public Ipv4RoutingProtocol
{
  public:
    /**
     * @brief Get the type ID.
     * @return the object TypeId
     */
    static TypeId GetTypeId();
    static const uint32_t AOMDV_PORT;

    /// constructor
    RoutingProtocol();
    ~RoutingProtocol() override;
    void DoDispose() override;

    // Inherited from Ipv4RoutingProtocol
    Ptr<Ipv4Route> RouteOutput(Ptr<Packet> p,
                               const Ipv4Header& header,
                               Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr) override;
    bool RouteInput(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    Ptr<const NetDevice> idev,
                    const UnicastForwardCallback& ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback& lcb,
                    const ErrorCallback& ecb) override;
    void NotifyInterfaceUp(uint32_t interface) override;
    void NotifyInterfaceDown(uint32_t interface) override;
    void NotifyAddAddress(uint32_t interface, Ipv4InterfaceAddress address) override;
    void NotifyRemoveAddress(uint32_t interface, Ipv4InterfaceAddress address) override;
    void SetIpv4(Ptr<Ipv4> ipv4) override;
    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream,
                           Time::Unit unit = Time::S) const override;

    // Handle protocol parameters
    /**
     * Get maximum queue time
     * @returns the maximum queue time
     */
    Time GetMaxQueueTime() const
    {
        return m_maxQueueTime;
    }

    /**
     * Set the maximum queue time
     * @param t the maximum queue time
     */
    void SetMaxQueueTime(Time t);

    /**
     * Get the maximum queue length
     * @returns the maximum queue length
     */
    uint32_t GetMaxQueueLen() const
    {
        return m_maxQueueLen;
    }

    /**
     * Set the maximum queue length
     * @param len the maximum queue length
     */
    void SetMaxQueueLen(uint32_t len);

    /**
     * Get destination only flag
     * @returns the destination only flag
     */
    bool GetDestinationOnlyFlag() const
    {
        return m_destinationOnly;
    }

    /**
     * Set destination only flag
     * @param f the destination only flag
     */
    void SetDestinationOnlyFlag(bool f)
    {
        m_destinationOnly = f;
    }

    /**
     * Get gratuitous reply flag
     * @returns the gratuitous reply flag
     */
    bool GetGratuitousReplyFlag() const
    {
        return m_gratuitousReply;
    }

    /**
     * Set gratuitous reply flag
     * @param f the gratuitous reply flag
     */
    void SetGratuitousReplyFlag(bool f)
    {
        m_gratuitousReply = f;
    }

    /**
     * Set hello enable
     * @param f the hello enable flag
     */
    void SetHelloEnable(bool f)
    {
        m_enableHello = f;
    }

    /**
     * Get hello enable flag
     * @returns the enable hello flag
     */
    bool GetHelloEnable() const
    {
        return m_enableHello;
    }

    /**
     * Set broadcast enable flag
     * @param f enable broadcast flag
     */
    void SetBroadcastEnable(bool f)
    {
        m_enableBroadcast = f;
    }

    /**
     * Get broadcast enable flag
     * @returns the broadcast enable flag
     */
    bool GetBroadcastEnable() const
    {
        return m_enableBroadcast;
    }

    /**
     * Assign a fixed random variable stream number to the random variables
     * used by this model.  Return the number of streams (possibly zero) that
     * have been assigned.
     *
     * @param stream first stream index to use
     * @return the number of stream indices assigned by this model
     */
    int64_t AssignStreams(int64_t stream);

    /// Snapshot of one VALID multipath route (for audits/tests)
    struct RouteSnapshot
    {
        Ipv4Address dst;              ///< destination
        uint32_t seqNo;               ///< destination sequence number
        uint16_t advHops;             ///< advertised hop count
        std::vector<AomdvPath> paths; ///< path list (head first)
    };

    /**
     * @return all VALID routes with their path lists (audit/test helper)
     */
    std::vector<RouteSnapshot> GetValidRoutes();

    /// Global counters (all nodes) for audits
    struct Counters
    {
        uint64_t pathLossesWithBackup{0}; ///< a path was removed and the route stayed VALID
        uint64_t routeDownAllPaths{0};    ///< the last path was removed (route went down)
        uint64_t altPathsInserted{0};     ///< paths inserted while another path existed
    };

    /// @return the global counters
    static Counters& GetCounters();

    // ---- route-selection statistics (all nodes)
    static uint64_t s_dataDec;    ///< data-packet routing decisions (own and forwarded)
    static uint64_t s_headChoice; ///< PathSelection=Head: data decisions with >= 2 valid paths
    static uint64_t s_selTotal;   ///< Probabilistic / QLearning: data decisions over >= 2 valid paths
    static uint64_t s_selNonHead; ///< ... of which took a path other than the head path
    static uint64_t s_qUpd;       ///< Q updates from MAC outcomes
    static uint64_t s_qExplore;   ///< data packets routed by an exploration draw
    static uint64_t s_linkBreaks; ///< link failures handled (next hop declared unreachable)
    static uint64_t s_rerrSent;   ///< RERR messages broadcast
    // ---- H-SAQMAODV statistics (all nodes)
    static uint64_t s_modeTicks[3];   ///< node-periods in GREEDY, EXPLORE, BYPASS
    static double s_tviSum;           ///< sum of TVI over node-periods
    static uint64_t s_modeSwitches;   ///< mode changes
    static uint64_t s_refresh;        ///< R2: proactive route refreshes
    static uint64_t s_repairStart;    ///< R3: local repairs started
    static uint64_t s_repairOk;       ///< R3: local repairs that found a route
    static uint64_t s_repairFail;     ///< R3: local repairs that failed (RERR sent)
    static uint64_t s_repairQueued;   ///< R3: data packets buffered during a repair
    static uint64_t s_repairFlushed;  ///< R3: buffered data packets forwarded after a repair
    static uint64_t s_salvage;        ///< R4: frames retransmitted over another valid path
    static uint64_t s_lifeScaled;     ///< R1: alternate paths inserted with a scaled lifetime
    static uint64_t s_discOverride;   ///< decisions in EXPLORE/BYPASS turned greedy because the Q values discriminate
    static uint64_t s_qKept;          ///< learnt values kept across a path re-insertion (QMemory)
    static uint64_t s_qScaledInit;    ///< unlearnt paths initialised on the scale of the learnt values
    static uint64_t s_refreshGated;   ///< R2 refreshes suppressed because the node's MAC delivery ratio was low
    static double s_ackRatioSum;      ///< sum of the smoothed MAC delivery ratio over node-periods
    // ---- HQA-R statistics (all nodes)
    static uint64_t s_hqaDecisions[3]; ///< data decisions in Q, mixed and AODV (head path) mode
    static uint64_t s_hqaEvaluations;  ///< Bayesian stability evaluations

  protected:
    void DoInitialize() override;

  private:
    /**
     * Notify that an MPDU was dropped.
     *
     * @param reason the reason why the MPDU was dropped
     * @param mpdu the dropped MPDU
     */
    void NotifyTxError(WifiMacDropReason reason, Ptr<const WifiMpdu> mpdu);
    /// MAC acknowledged a data frame (Q-learning feedback)
    void QAcked(Ptr<const WifiMpdu> mpdu);

    // Protocol parameters.
    uint32_t m_rreqRetries; ///< Maximum number of retransmissions of RREQ with TTL = NetDiameter to
                            ///< discover a route
    uint16_t m_ttlStart;    ///< Initial TTL value for RREQ.
    uint16_t m_ttlIncrement; ///< TTL increment for each attempt using the expanding ring search for
                             ///< RREQ dissemination.
    uint16_t m_ttlThreshold; ///< Maximum TTL value for expanding ring search, TTL = NetDiameter is
                             ///< used beyond this value.
    uint16_t m_timeoutBuffer;  ///< Provide a buffer for the timeout.
    uint16_t m_rreqRateLimit;  ///< Maximum number of RREQ per second.
    uint16_t m_rerrRateLimit;  ///< Maximum number of REER per second.
    Time m_activeRouteTimeout; ///< Period of time during which the route is considered to be valid.
    uint32_t m_netDiameter; ///< Net diameter measures the maximum possible number of hops between
                            ///< two nodes in the network
    /**
     * NodeTraversalTime is a conservative estimate of the average one hop traversal time for
     * packets and should include queuing delays, interrupt processing times and transfer times.
     */
    Time m_nodeTraversalTime;
    Time m_netTraversalTime;  ///< Estimate of the average net traversal time.
    Time m_pathDiscoveryTime; ///< Estimate of maximum time needed to find route in network.
    Time m_myRouteTimeout;    ///< Value of lifetime field in RREP generating by this node.
    /**
     * Every HelloInterval the node checks whether it has sent a broadcast  within the last
     * HelloInterval. If it has not, it MAY broadcast a  Hello message
     */
    Time m_helloInterval;
    uint32_t m_allowedHelloLoss; ///< Number of hello messages which may be loss for valid link
    /**
     * DeletePeriod is intended to provide an upper bound on the time for which an upstream node A
     * can have a neighbor B as an active next hop for destination D, while B has invalidated the
     * route to D.
     */
    Time m_deletePeriod;
    Time m_nextHopWait;      ///< Period of our waiting for the neighbour's RREP_ACK
    Time m_blackListTimeout; ///< Time for which the node is put into the blacklist
    uint32_t m_maxQueueLen;  ///< The maximum number of packets that we allow a routing protocol to
                             ///< buffer.
    Time m_maxQueueTime;     ///< The maximum period of time that a routing protocol is allowed to
                             ///< buffer a packet for.
    bool m_destinationOnly;  ///< Indicates only the destination may respond to this RREQ.
    bool m_gratuitousReply;  ///< Indicates whether a gratuitous RREP should be unicast to the node
                             ///< originated route discovery.
    bool m_enableHello;      ///< Indicates whether a hello messages enable
    bool m_enableBroadcast;  ///< Indicates whether a a broadcast data packets forwarding enable

    /// IP protocol
    Ptr<Ipv4> m_ipv4;
    /// Raw unicast socket per each IP interface, map socket -> iface address (IP + mask)
    std::map<Ptr<Socket>, Ipv4InterfaceAddress> m_socketAddresses;
    /// Raw subnet directed broadcast socket per each IP interface, map socket -> iface address (IP
    /// + mask)
    std::map<Ptr<Socket>, Ipv4InterfaceAddress> m_socketSubnetBroadcastAddresses;
    /// Loopback device used to defer RREQ until packet will be fully formed
    Ptr<NetDevice> m_lo;

    /// Routing table
    RoutingTable m_routingTable;
    /// A "drop-front" queue used by the routing layer to buffer packets to which it does not have a
    /// route.
    RequestQueue m_queue;
    /// Broadcast ID
    uint32_t m_requestId;
    /// Request sequence number
    uint32_t m_seqNo;
    /// Handle duplicated RREQ
    IdCache m_rreqIdCache;
    /// Handle duplicated broadcast/multicast packets
    DuplicatePacketDetection m_dpd;
    /// Handle neighbors
    Neighbors m_nb;
    /// Number of RREQs used for RREQ rate control
    uint16_t m_rreqCount;
    /// Number of RERRs used for RERR rate control
    uint16_t m_rerrCount;

  private:
    /// Start protocol operation
    void Start();
    /**
     * Queue packet and send route request
     *
     * @param p the packet to route
     * @param header the IP header
     * @param ucb the UnicastForwardCallback function
     * @param ecb the ErrorCallback function
     */
    void DeferredRouteOutput(Ptr<const Packet> p,
                             const Ipv4Header& header,
                             UnicastForwardCallback ucb,
                             ErrorCallback ecb);
    /**
     * If route exists and is valid, forward packet.
     *
     * @param p the packet to route
     * @param header the IP header
     * @param ucb the UnicastForwardCallback function
     * @param ecb the ErrorCallback function
     * @returns true if forwarded
     */
    bool Forwarding(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    UnicastForwardCallback ucb,
                    ErrorCallback ecb);
    /**
     * Repeated attempts by a source node at route discovery for a single destination
     * use the expanding ring search technique.
     * @param dst the destination IP address
     */
    void ScheduleRreqRetry(Ipv4Address dst);
    /**
     * Test whether the provided address is assigned to an interface on this node
     * @param src the source IP address
     * @returns true if the IP address is the node's IP address
     */
    bool IsMyOwnAddress(Ipv4Address src);
    /**
     * Find unicast socket with local interface address iface
     *
     * @param iface the interface
     * @returns the socket associated with the interface
     */
    Ptr<Socket> FindSocketWithInterfaceAddress(Ipv4InterfaceAddress iface) const;
    /**
     * Find subnet directed broadcast socket with local interface address iface
     *
     * @param iface the interface
     * @returns the socket associated with the interface
     */
    Ptr<Socket> FindSubnetBroadcastSocketWithInterfaceAddress(Ipv4InterfaceAddress iface) const;
    /**
     * Create loopback route for given header
     *
     * @param header the IP header
     * @param oif the output interface net device
     * @returns the route
     */
    Ptr<Ipv4Route> LoopbackRoute(const Ipv4Header& header, Ptr<NetDevice> oif) const;

    /**
     * @name Receive control packets
     * @{
     */
    /**
     * Receive and process control packet
     * @param socket input socket
     */
    void RecvAomdv(Ptr<Socket> socket);
    /**
     * Receive RREQ
     * @param p packet
     * @param receiver receiver address
     * @param src sender address
     */
    void RecvRequest(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address src);
    /**
     * Receive RREP
     * @param p packet
     * @param my destination address
     * @param src sender address
     */
    void RecvReply(Ptr<Packet> p, Ipv4Address my, Ipv4Address src);
    /**
     * Receive RREP_ACK
     * @param neighbor neighbor address
     */
    void RecvReplyAck(Ipv4Address neighbor);
    /**
     * Receive RERR
     * @param p packet
     * @param src sender address
     */
    /// Receive  from node with address src
    void RecvError(Ptr<Packet> p, Ipv4Address src);
    /** @} */

    /**
     * @name Send
     * @{
     */
    /** Forward packet from route request queue
     * @param dst destination address
     * @param route route to use
     */
    void SendPacketFromQueue(Ipv4Address dst, Ptr<Ipv4Route> route);
    /// Send hello
    void SendHello();
    /** Send RREQ
     * @param dst destination address
     */
    void SendRequest(Ipv4Address dst);
    /** Send RREP_ACK
     * @param neighbor neighbor address
     */
    void SendReplyAck(Ipv4Address neighbor);
    /** @} */

    /**
     * Send packet to destination socket
     * @param socket destination node socket
     * @param packet packet to send
     * @param destination destination node IP address
     */
    void SendTo(Ptr<Socket> socket, Ptr<Packet> packet, Ipv4Address destination);

    /// @name AOMDV (ns-2.35 port)
    //\{
    /**
     * Send a RREP (ns-2.35 AOMDV::sendReply).
     * @param origin RREQ source (RREP IP destination)
     * @param hopCount advertised hop count
     * @param dst RREQ destination
     * @param dstSeqNo destination sequence number
     * @param lifetime route lifetime
     * @param nextHop MAC next hop
     * @param bcastId broadcast id of the RREQ answered
     * @param firstHop first hop of the advertised path
     * @param iface outgoing interface
     */
    void SendReply(Ipv4Address origin,
                   uint16_t hopCount,
                   Ipv4Address dst,
                   uint32_t dstSeqNo,
                   Time lifetime,
                   Ipv4Address nextHop,
                   uint32_t bcastId,
                   Ipv4Address firstHop,
                   Ipv4InterfaceAddress iface);
    /**
     * Unicast a control packet to a neighbour over an explicit one-hop route.
     * @param packet packet starting with the AOMDV type header
     * @param nextHop neighbour
     * @param iface outgoing interface
     */
    void SendUnicastControl(Ptr<Packet> packet, Ipv4Address nextHop, Ipv4InterfaceAddress iface);
    /**
     * Broadcast a RERR with TTL 1 (ns-2.35 AOMDV::sendError).
     * @param rerrHeader RERR header
     */
    void BroadcastRerr(const RerrHeader& rerrHeader);
    /**
     * Neighbour lost (ns-2.35 nb_delete + handle_link_failure).
     * @param nb lost neighbour
     */
    void HandleLinkFailure(Ipv4Address nb);
    /**
     * Failed route discovery: mark the entry invalid but keep it (and its sequence number).
     * @param dst destination
     */
    void ForgetSearch(Ipv4Address dst);
    /**
     * Use the head path of a VALID entry for a data packet (ns-2.35 forward()).
     * @param rt the entry (updated in the table)
     * @param transit true if the packet was not originated by this node
     */
    void UseHeadPath(RoutingTableEntry& rt, bool transit);
    /**
     * PMAODV on the AOMDV core: draw one valid path with probability proportional to 1/hop count, refresh
     * its expiry and return a route through its next hop (the head path stays the head of the list).
     * @param rt the routing table entry
     * @param transit true for a packet not originated here
     * @return the route to use
     */
    Ptr<Ipv4Route> UseDrawnPath(RoutingTableEntry& rt, bool transit);
    /// counts a data-packet routing decision (read-only: route selection opportunity of every rule)
    void CountDecision(const RoutingTableEntry& rt) const;
    /// @return true if data packets are spread over the paths (PathSelection=Probabilistic)
    bool ProbabilisticPaths() const
    {
        return m_pathSelection == "Probabilistic";
    }
    /// @return the drawing weight of a path (PMAODV): 1/hop count
    double DrawWeight(uint16_t hopCount) const
    {
        return 1.0 / std::max<uint16_t>(1, hopCount);
    }
    /// @return true if data packets choose their path by Q-learning (PathSelection=QLearning)
    bool LearningPaths() const
    {
        return m_pathSelection == "QLearning" || m_pathSelection == "SA" || m_pathSelection == "HQA";
    }
    /**
     * QMAODV on the AOMDV core: epsilon-greedy choice among the valid paths by Q(dst, next hop); Q starts
     * at the normalised inverse hop count of the paths and learns from the MAC outcome of the data frames.
     * @param rt the routing table entry
     * @param transit true for a packet not originated here
     * @param nh [out] next hop chosen
     * @return the route to use
     */
    Ptr<Ipv4Route> UseLearntPath(RoutingTableEntry& rt, bool transit, Ipv4Address& nh);
    /// MAC outcome of a data frame routed by the Q-policy
    void QFeedback(Ptr<const WifiMpdu> mpdu, bool acked);
    /// QMAODV: exploration decreases by EpsilonStep every AdaptInterval (floor 0)
    void AdaptTick();
    /// residual energy fraction of this node (1 without an energy source)
    double GetEnergyFraction() const;
    /// @return true if the packet is control traffic of this node
    static bool IsOwnControl(Ptr<const Packet> p);
    /// Q value of (destination, next hop)
    struct QEntry
    {
        double q{0.0};    ///< Q value
        uint32_t tx{0};   ///< MAC outcomes learnt
        Time born;        ///< insertion time of the path the value belongs to
        Time lastUpd;     ///< time of the last learning update
    };
    Time m_qMemory{Seconds(0)}; ///< keep a learnt value across path re-insertion if updated within this time (0 = reset)
    bool m_qScaledPrior{false}; ///< initialise unlearnt paths on the scale of the learnt values
    std::map<std::pair<uint32_t, uint32_t>, QEntry> m_q; ///< (destination, next hop) -> Q
    Timer m_adaptTimer;                                  ///< exploration decay period
    double m_alpha0{0.5}, m_gamma{0.9}, m_epsilon0{0.5}, m_epsilonStep{0.02};
    double m_w1Normal{0.6}, m_w2Normal{0.4}, m_delayRef{0.001};
    double m_w1{0.6}, m_w2{0.4};                         ///< reward weights in use
    Time m_adaptInterval{Seconds(10)};
    double m_epsilon{0.5}, m_alpha{0.5};                 ///< current exploration and learning rates
    // ---------------------------------------------------------------- H-SAQMAODV
    /// forwarding modes of H-SAQMAODV (and decision modes of HQA-R)
    enum Mode
    {
        GREEDY = 0, ///< exploit Q (SA) / Q route (HQA)
        EXPLORE = 1, ///< epsilon-greedy (SA) / alternation Q route - head path (HQA)
        BYPASS = 2  ///< head path of AOMDV
    };
    /// @return true for PathSelection=SA
    bool SelfAdaptive() const
    {
        return m_pathSelection == "SA";
    }
    /// periodic TVI estimate and mode update
    void TviTick();
    /// R1: expiry of an alternate path inserted now with the given expiry
    Time AltExpire(Time expire);
    /**
     * @return true if the learnt Q values discriminate between the valid paths of dst: the best and the second-best
     * path have at least DiscriminationSamples MAC outcomes each and their relative gap is at least
     * DiscriminationMargin
     */
    bool QDiscriminates(Ipv4Address dst, const std::vector<AomdvPath>& paths, const std::vector<size_t>& idx);
    double m_discMargin{0.0};
    double m_refreshTvi{0.0};          ///< R2 trigger: TVI above this (0 = trigger on the BYPASS mode)
    double m_refreshAckThreshold{0.0}; ///< R2 channel gate: smoothed MAC delivery ratio at least this (0 = off)
    double m_ackRatio{1.0};            ///< smoothed MAC delivery ratio of this node's unicast data frames
    uint64_t m_winAck{0}, m_winDrop{0};
    uint32_t m_discSamples{3};
    /// R2: refresh the route set of dst before its last path breaks
    void MaybeRefresh(Ipv4Address dst, const RoutingTableEntry& rt);
    /// R2: broadcast a RREQ for dst without changing the state of the (valid) route entry
    void SendRefreshRequest(Ipv4Address dst);
    /// R3: forward the packets buffered during the local repair of dst
    void ServeRepair(Ipv4Address dst);
    /// R3: local repair of dst failed
    void FailRepair(Ipv4Address dst);
    /// R4: retransmit a data frame dropped at the retry limit over another valid path
    void Salvage(Ptr<const WifiMpdu> mpdu);
    std::set<Ipv4Address> m_prevNb;                       ///< neighbour set of the previous period
    std::map<Ipv4Address, Time> m_lastSeen;               ///< last period in which each neighbour was present
    Time m_tviMemory{Seconds(3)};                         ///< persistence filter of the TVI neighbour set
    bool m_prevNbValid{false};
    double m_tvi{0.0};                                    ///< topology-volatility index
    Mode m_mode{EXPLORE};                                 ///< current mode
    Mode m_pendingMode{EXPLORE};
    uint32_t m_pendingTicks{0};
    Timer m_tviTimer;
    Time m_tviPeriod{Seconds(1)};
    double m_tviBeta{0.5}, m_tauLow{0.06}, m_tauHigh{0.14}, m_tauDelta{0.02}, m_exploreEpsilon{0.15};
    uint32_t m_modeDwell{2};
    std::string m_fixedMode;                              ///< control rule: "" (TVI-driven) or a fixed mode
    bool m_pathLifeControl{false}, m_proactiveRefresh{false}, m_localRepair{false}, m_salvage{false};
    double m_lifeScaleStable{1.5}, m_lifeScaleVolatile{0.5};
    Time m_refreshHoldoff{Seconds(10)};
    std::map<Ipv4Address, Time> m_lastRefresh;            ///< R2: last refresh per destination
    /// R3: data packet buffered during a local repair
    struct RepairItem
    {
        Ptr<const Packet> p;
        Ipv4Header header;
        UnicastForwardCallback ucb;
        ErrorCallback ecb;
    };
    std::map<Ipv4Address, std::deque<RepairItem>> m_repairQ; ///< R3: buffers per destination
    std::set<Ipv4Address> m_repairing;                       ///< R3: destinations under local repair
    uint32_t m_repairQueueLen{64};
    // ---------------------------------------------------------------- HQA-R
    /// HQA-R: MAC outcome of a data frame routed by the Q-policy (reward, dual update, TD window)
    void HqaFeedback(Ipv4Address dst, Ipv4Address nh, bool acked, double delay, bool viaHead, uint8_t hops);
    /// HQA-R: normalised Q update, returns the TD error
    double HqaUpdate(Ipv4Address dst, Ipv4Address nh, double r, double v);
    /// HQA-R: largest Q value of dst over the valid paths of this node
    double MaxQ(Ipv4Address dst);
    /// HQA-R: periodic Bayesian stability evaluation (Gibbs sampling) of every destination
    void HqaTick();
    std::map<Ipv4Address, std::deque<double>> m_td;       ///< HQA-R: TD errors per destination
    std::map<Ipv4Address, Mode> m_hqaMode;                ///< HQA-R: decision mode per destination
    std::map<Ipv4Address, uint64_t> m_hqaMix;             ///< HQA-R: alternation counter per destination
    std::map<Ipv4Address, double> m_lq;                   ///< HQA-R: link quality (ACK EWMA) per next hop
    Timer m_hqaTimer;
    Time m_hqaInterval{Seconds(1)};
    double m_hqaWL{0.4}, m_hqaWE{0.2}, m_hqaWD{0.4}, m_hqaTheta1{0.3}, m_hqaTheta2{0.8}, m_hqaK{1.0};
    double m_hqaEps{0.05}, m_hqaRmax{1.0};
    Time m_hqaDelayTau{MilliSeconds(10)};
    uint32_t m_hqaWindow{20}, m_hqaIter{60}, m_hqaBurn{20}, m_hqaMinSamples{5};
    Ptr<NormalRandomVariable> m_normRv;                   ///< HQA-R: Gibbs sampling
    Ptr<GammaRandomVariable> m_gammaRv;                   ///< HQA-R: Gibbs sampling
    /**
     * Send buffered packets for dst if rt is VALID.
     * @param dst destination
     * @param rt route entry
     */
    void ServeQueue(Ipv4Address dst, const RoutingTableEntry& rt);
    /**
     * @param iface interface address
     * @return broadcast address to use on that interface
     */
    Ipv4Address BroadcastAddress(const Ipv4InterfaceAddress& iface) const;
    //\}

    /// Hello timer
    Timer m_htimer;
    /// Schedule next send of hello message
    void HelloTimerExpire();
    /// RREQ rate limit timer
    Timer m_rreqRateLimitTimer;
    /// Reset RREQ count and schedule RREQ rate limit timer with delay 1 sec.
    void RreqRateLimitTimerExpire();
    /// RERR rate limit timer
    Timer m_rerrRateLimitTimer;
    /// Reset RERR count and schedule RERR rate limit timer with delay 1 sec.
    void RerrRateLimitTimerExpire();
    /// Map IP address + RREQ timer.
    std::map<Ipv4Address, Timer> m_addressReqTimer;
    /**
     * Handle route discovery process
     * @param dst the destination IP address
     */
    void RouteRequestTimerExpire(Ipv4Address dst);
    /**
     * Mark link to neighbor node as unidirectional for blacklistTimeout
     *
     * @param neighbor the IP address of the neighbor node
     * @param blacklistTimeout the black list timeout time
     */
    void AckTimerExpire(Ipv4Address neighbor, Time blacklistTimeout);

    /// Provides uniform random variables.
    Ptr<UniformRandomVariable> m_uniformRandomVariable;
    std::string m_pathSelection{"Head"};  ///< Head (AOMDV) | Probabilistic (PMAODV) | QLearning (QMAODV) | HQA (HQA-R) | SA (H-SAQMAODV)
    Ptr<UniformRandomVariable> m_pathRv;  ///< draws of the probabilistic path selection (own stream)
    /// Keep track of the last bcast time
    Time m_lastBcastTime;
    /// Maximum number of paths per destination (ns-2 aomdv_max_paths_)
    uint32_t m_maxPaths;
    /// Maximum hop difference between primary and alternate path (ns-2 aomdv_prim_alt_path_len_diff_)
    uint32_t m_primAltPathLenDiff;
};

} // namespace hsaqmaodv
} // namespace ns3

#endif /* HSAQMAODVROUTINGPROTOCOL_H */
