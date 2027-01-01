# H-SAQMAODV: protocol and evaluation design

**H-SAQMAODV** = *Hybrid Self-Adaptive Q-learning Multipath AODV*. Throughout this project, **MAODV denotes Multipath
AODV** (not the Multicast AODV of Royer and Perkins), consistent with the naming of PMAODV and QMAODV. "Hybrid" refers
to the combination of learning-based path selection with self-adaptive maintenance of the route set.

Author: Trong-Hien Le

Status: **draft, not frozen**. The final configuration is selected in the DEV stage by the fixed rule of Section 6.11,
before any TEST run.

Naming note: during screening (Sections 6.1-6.10) the protocol was called TVQ-MAODV and its path-selection value `TVQ`;
the variant labels of those rounds (TVQ, TVQ2-GREEDY, TVQ4, ...) are kept as recorded. The code was renamed (module
`hsaqmaodv`, `PathSelection=SA`) after the fifth round. A screening stage reproduces its published numbers only at the
commit recorded in its archive.

---

## 1. Problem and line of protocols

The protocol line, each step addressing a weakness of the previous one:

| Step | Protocol | Added mechanism | Weakness left to the next step |
|---|---|---|---|
| single path | AODV | on-demand single route | every break forces a new discovery |
| multipath | PMAODV (AOMDV core as reference) | several node-disjoint paths; probabilistic use (p ~ 1/HC) | the choice ignores observed link quality |
| reinforcement learning | QMAODV | Q-learning over the paths (MAC ACK and delay reward) | exploration with a fixed decay wastes frames on lossy links; no maintenance of the route set |
| self-adaptation | **H-SAQMAODV** | exploitation of the learnt values, local repair, and route-set maintenance that adapts to the observed mobility and channel | - |

Observation that motivates the last step: on the AOMDV core only about 13 % of the forwarding decisions have a valid
alternative path (S1), so a better selection rule alone has little room. The losses that remain are dominated by route
breaks. H-SAQMAODV therefore adapts **the route set** (when to repair and when to refresh it) rather than the learning
parameters; self-adaptive exploration, learning rates and reward weights are deliberately not used, to remain distinct
from the conference version SA-QMAODV.

## 2. Common core (every multipath protocol)

- Module `src/hsaqmaodv`: AOMDV (the ns-2.35 logic on top of the ns-3.48 AODV module): node-disjoint paths, loop
  freedom by the advertised hop count, `MaxPaths` 3, `PrimAltPathLenDiff` 1. Control packets always take the head path.
- The protocols differ only in the attribute `PathSelection` and in the H-SAQMAODV attributes, which are disabled by default;
  AOMDV, PMAODV and QMAODV are therefore unchanged when H-SAQMAODV is added. With every selection, learning and H-SAQMAODV
  switch off, all multipath protocols reduce to AOMDV.
- **Hello is a scenario-wide switch** (`--hello=1|0`, default 1): it sets `EnableHello` of whichever protocol is run
  (AODV or the core), so every protocol of a comparison uses the same neighbour-sensing mechanism. With Hello off,
  link breaks are detected only from MAC feedback (frames dropped at the retry limit). The effect of the switch is
  measured in the check stage and, if relevant, in screening; the value used for TEST is fixed before TEST.
- Mechanisms that served only other studies (adaptive exploration and learning rates, adaptive reward weights,
  diagnostic counters) are removed from the core.

## 3. H-SAQMAODV

### 3.0 Structure after screening

`PathSelection=SA` with:
1. **Exploitation of the learnt values**: forwarding follows the largest Q value over the valid paths (`FixedMode`
   GREEDY; Q-learning as in QMAODV, ties to the shorter path).
2. **Local repair (R3)**: a relay that loses the last path of a destination with transit traffic buffers the packets
   and searches locally (Section 3.3).
3. **Self-adaptive route-set maintenance (R2)**: a source refreshes the route set of an active destination when the
   persistence-filtered TVI (Section 3.1) exceeds `RefreshTvi` and the node's smoothed MAC delivery ratio of its own
   unicast data frames is at least `RefreshAckThreshold` (breaks are then attributed to mobility, not to channel
   losses); hold-off `RefreshHoldoff` per destination. Whether this element is kept, and with which gate, is selected
   in DEV among three declared candidates (Section 6.11).

The three-mode rule (3.2) and R1/R4 remain in the code as switches, off; they were rejected in screening.

### 3.1 Neighbour set and TVI

- Neighbour set N(t): the neighbour table of the core, maintained from Hello messages (1 s, `AllowedHelloLoss` 2) and
  from the forwarding of data packets. Hello is on for every protocol (Section 5), so TVI adds no packet and no
  separate Hello control is required. (A MAC-overhearing source was considered and is not implemented, because Hello
  is fixed on.)
- **Persistence filter** (`TviMemory` L, default 3 s; added after the first screening, Section 6.2): a neighbour
  counts as present in N(t) until it has been absent from the neighbour table for more than L. Short absences caused
  by lost Hello messages on fading links are therefore not counted as topology changes; TVI measures persistent
  neighbour churn, i.e. churn caused by mobility.
- Every period T = 1 s (`TviPeriod`): J(t) = |N(t) Δ N(t-1)| / |N(t) ∪ N(t-1)| (Jaccard distance),
  TVI(t) = β·TVI(t-1) + (1-β)·J(t), β = 0.5 (`TviBeta`). Cost: O(d) per second, d = node degree.

### 3.2 Three modes with hysteresis

| Mode | Condition | Path of a data packet | Route set |
|---|---|---|---|
| GREEDY | low TVI | argmax Q over the valid paths | paths kept longer (Section 3.3) |
| EXPLORE | intermediate TVI | ε-greedy, fixed ε [SELECT 0.10/0.15/0.20] | core default |
| BYPASS | high TVI | head path of AOMDV (Q still learns from the feedback) | early refresh, stale paths dropped sooner (Section 3.3) |

A node moves up when TVI > τ + δ and down when TVI < τ - δ, and only after the condition has held for two
consecutive periods; τ_low, τ_high [SELECT], δ = 0.02.

Q-learning is that of QMAODV (reward 0.6·ACK + 0.4/(1 + d/1 ms) from the MAC outcome of each data frame; α and γ as in
QMAODV). The step from QMAODV to H-SAQMAODV thus adds only the TVI-driven control.

### 3.3 TVI-driven control of the route set (candidates; the mechanisms kept are decided in screening and DEV)

Every mechanism is an attribute that is off by default (ON/OFF flags). R1 and R2 depend on the mode and require
`PathSelection=SA`; R3 and R4 are generic and can be switched on for any protocol, which provides the controls
AOMDV+R3 and AOMDV+R3R4.

| Code | Attribute | Mechanism |
|---|---|---|
| R1 | `PathLifeControl` | The expiry of an alternate path inserted from a RREQ or RREP is scaled by `LifeScaleStable` (1.5) in GREEDY and by `LifeScaleVolatile` (0.5) in BYPASS; unchanged in EXPLORE. |
| R2 | `ProactiveRefresh` | In BYPASS, a source sending data to a destination with a single valid path broadcasts a RREQ (TTL = hop count + 2) without changing the state of the valid entry; the destination answers with a newer sequence number and the source replaces its route set by fresh paths. At most once per `RefreshHoldoff` (10 s since the second screening; 2 s in the first) per destination. |
| R3 | `LocalRepair` | When a relay loses the last path of a destination that carried transit traffic, it does not send a RERR: it marks the route for repair, buffers the transit packets of that destination (`RepairQueueLen` 64) and sends one RREQ (TTL = last hop count + 2, RFC 3561, Section 6.12). If a route is found the buffer is forwarded; otherwise the buffer is dropped and the RERR is sent. |
| R4 | `Salvage` | A data frame dropped by the MAC at the retry limit is retransmitted once over the head path of its destination, after the link-failure handling has removed the paths through the failed next hop. |

Not used: initialising Q from neighbour-advertised values (to avoid overlap with NBQ-MAODV); self-adaptive
exploration, learning rate or reward weights (the ideas of SA-QMAODV).

**Control rule.** `FixedMode` = GREEDY, EXPLORE or BYPASS keeps the mode constant (TVI is still computed), to test
whether the TVI-driven mode selection matters.

**Presets.** The preset history of the screening rounds is given in Sections 6.1-6.10. Current preset `H-SAQMAODV`
= DEV candidate SA-B (Section 6.11); after DEV it is set to the selected candidate. With `PathSelection=Head` and every
flag off, every multipath protocol reduces to AOMDV.

## 4. Compared protocols

| Name | Definition |
|---|---|
| AODV | unmodified ns-3.48 module |
| AOMDV | core, `PathSelection=Head` |
| PMAODV | core, `PathSelection=Probabilistic` (p ∝ 1/HC, at every node and for every packet) |
| QMAODV | core, `PathSelection=QLearning` (ε-greedy, ε0 = 0.5, decreased by 0.02 every 10 s) |
| HQA-R | re-implementation of HQA (Sun et al., *Vehicular Communications* 55, 2025, 100947) on the core; the original code is not public |
| H-SAQMAODV | Section 3 |

**HQA-R on the AOMDV core** (`PathSelection=HQA`; parameters as attributes `Hqa*`). The "AODV route" of HQA is the
head path of AOMDV.
- Q values Q(d, n) per destination and next hop over the valid paths, initialised as in QMAODV (normalised 1/HC) and
  updated from the MAC outcome of each data frame with the normalised target
  Q <- Q + α[(1-γ)r + γ·max Q(d, ·) - Q], Q ∈ [0, 1] (α, γ as in QMAODV).
- Reward on success: (w_L·LQ + w_E·E + w_D·exp(-d/τ)) / (w_L + w_E + w_D), (w_L, w_E, w_D) = (0.4, 0.2, 0.4),
  τ = 10 ms; LQ = EWMA (0.1) of the MAC acknowledgements of the next hop; E = residual energy of the node (1 without
  batteries); reward 0 on failure.
- AODV-assisted dual update: when the data frame took the head path, a second sample is learnt: R_max/H (H = hop
  count of the path, R_max = 1) on success; on failure 0.5 (minor void: another valid path exists) or 0 (severe void).
- Stability: the last 20 TD errors per destination; Normal/Inverse-Gamma model (μ0 = 0, τ0 = 1, a0 = 2, b0 = 0.01),
  Gibbs sampling with 60 iterations of which 20 are discarded, every 1 s; UF = σ̂² - k·μ̂ (k = 1).
  UF ≤ θ1 (0.3): Q route (ε-greedy, ε = 0.05); θ1 < UF < θ2 (0.8): alternation between the Q route and the head path;
  UF ≥ θ2, or fewer than 5 samples: head path.
- Points left open by the original paper and fixed here: the weights, τ, the energy signal, the normalised update,
  the priors, and the evaluation of UF every 1 s instead of at every decision. They are stated in the manuscript.

**Controls** (to attribute the gains; expected reviewer questions):

| Control | Question answered |
|---|---|
| QMAODV+R3, AOMDV+R3 | is the gain due to local repair alone? |
| H-SAQMAODV without R3 | contribution of local repair on top of exploitation |
| H-SAQMAODV without self-adaptive maintenance (if selected) | contribution of the adaptive route-set refresh |
| H-SAQMAODV with refresh but without the channel gate | is the adaptation to the channel needed? |

## 5. Scenarios

- **S1 (unified FANET):** 30 UAVs, 3-D random waypoint in 1000 × 1000 m at 80-120 m altitude, speed U[5, vmax], no
  pause; ground station at the centre; every UAV sends to the station, UDP CBR 512 B, 250 kbit/s in total; 200 s,
  measured from 30 s; IEEE 802.11b DSSS 2 Mb/s, no RTS/CTS.
- **Channels:** K0 ideal 250-m disc; K1 log-distance (exponent 2) + Nakagami m = 10; K2 log-distance + Nakagami
  m = 3/2/1.5; effective range ≈ 250 m in all cases.
- **Additional scenarios [proposed]:**
  - S1-HS: vmax 50, 60, 70 m/s (high-TVI regime).
  - S2 (correlated mobility): 3-D Gauss-Markov, α = 0.85, otherwise as S1; tests TVI under smooth motion.
  - S3 (peer-to-peer traffic): 10 random UAV-to-UAV flows instead of UAV-to-station traffic; longer paths and more
    decisions with alternative paths.
  - S4 (HQA setting): the evaluation setting of the HQA paper, for a direct comparison with HQA-R.
- Energy: Wi-Fi radio energy model for every protocol (with the patch in `ns3-patches/`); unlimited batteries unless
  stated otherwise.
- Hello: on for every protocol (`--hello=1`), fixed after the check stage (Hello on was better than or equal to
  Hello off for every protocol and channel, and it is the ns-3 default).
- ARP: one setting for every protocol (`--arpDead`). The ns-3 default keeps a neighbour marked dead for 100 s after a
  single failed ARP resolution; the check stage showed a strong effect of this setting (multipath protocols on K2:
  +9 points with 1 s). The value is selected in a dedicated stage **before H-SAQMAODV exists**, on the baselines only
  (AODV, AOMDV, PMAODV, QMAODV), so that it cannot favour the proposed protocol: DeadTimeout ∈ {0.5, 1, 2, 5, 10 s,
  ns-3 default}, S1 × K0/K1/K2 × vmax 10/40, seeds 801-805. Rule: highest mean PDR over all protocols and
  conditions; values within 0.5 points of the best are ranked by mean end-to-end delay. The ns-3 default is kept
  as a sensitivity check in the manuscript.
  **Result (720 runs, commit f7346b8): DeadTimeout = 5 s** for every later stage. Every finite value from 0.5 to
  10 s raised the mean PDR from 50.8 % (ns-3 default) to 63.0-63.5 % for all four baselines (AODV +8.0, AOMDV +14.2,
  PMAODV +13.6, QMAODV +14.4 points); 5 s had the lowest mean delay among the values within 0.5 points of the best
  (`results/arp/selection_arp.json`). The higher delay than with the default reflects packets that are delivered
  instead of dropped, mainly on the fading channels.

## 6. Procedure and seeds

| Stage | Seeds | Purpose |
|---|---|---|
| Check | 901-902 | build, one run of every protocol, run time; effect of the Hello and ARP switches |
| ARP | 801-805 | common ARP setting, selected on the baselines only |
| Screening | 501-510 | discard ineffective mechanisms, check the TVI range and the mode rule (Section 6.1) |
| DEV | 601-610 | selection of the H-SAQMAODV configuration among three declared candidates (Section 6.11) |
| TEST | 701-730 | every comparison reported in the manuscript, configuration frozen |

### 6.1 Screening design

S1 with Hello on and ARP DeadTimeout 5 s; K0/K1/K2 × vmax 10/40/70; seeds 501-510; 11 configurations
(990 runs, about 2.5 h on the VM). Every configuration is first run once for 40 s (preflight); the stage stops if any
configuration fails.

| Configuration | Purpose |
|---|---|
| AOMDV, QMAODV, HQA-R | references |
| H-SAQMAODV (R1-R4 on, thresholds 0.06/0.14, ε = 0.15) | full design |
| TVQ-noR1, -noR2, -noR3, -noR4 | contribution of each route-set mechanism (one switched off) |
| TVQ-GREEDY, TVQ-BYPASS | is the TVI-driven mode better than a fixed mode? |
| AOMDV+R3R4 | how much of the gain is generic repair (no TVI)? |

Outputs: paired differences to the full H-SAQMAODV, PDR per condition, and the TVQ internals per condition (mean TVI,
time share of each mode, number of mode switches, refreshes, repairs, salvages). Decisions taken from the screening
(before DEV): mechanisms whose removal changes the mean PDR by less than 0.3 points and that cost control bytes are
removed; the threshold grid of DEV is centred on the observed TVI range; the mode rule is kept only if it is not worse
than both fixed modes.

### 6.2 First screening: results and decisions (990 runs, commit 799cdd1)

| Configuration | mean PDR (%) | paired Δ to H-SAQMAODV | control kB |
|---|---|---|---|
| AOMDV | 67.10 | +1.87 | 1931 |
| QMAODV / HQA-R | 67.72 / 67.60 | +2.49 / +2.36 | 1939 / 1938 |
| H-SAQMAODV (R1-R4) | 65.23 | 0 | 2265 |
| without R1 / R2 / R3 / R4 | 65.25 / 69.54 / 63.49 / 65.31 | +0.01 / +4.31 / -1.74 / +0.08 | 2257 / 1544 / 2587 / 2232 |
| fixed GREEDY / BYPASS | 69.75 / 64.19 | +4.52 / -1.05 | 1542 / 2575 |
| AOMDV+R3R4 | 69.24 | +4.01 | 1539 |

- R2 helped on the ideal channel K0 (93.6 % with R2, 92.1 % without) and hurt strongly on the fading channels
  (K1 -6.7, K2 -7.5 points, about +900 kB of control traffic per run).
- Cause: on fading channels lost Hello messages make neighbours disappear and reappear; the unfiltered TVI was
  0.16 (K1) and 0.27 (K2) already at 10 m/s, higher than on K0 at 70 m/s (0.14). Nodes stayed in BYPASS for
  55-97 % of the time and R2 fired continuously. TVI measured channel-induced flapping, to which rediscovery is the
  wrong response.
- R1 and R4 changed the mean PDR by at most 0.1 point: removed (switches kept for the ablation record). R3 is
  effective (-1.7 points without it). QMAODV and HQA-R are within 0.6 points of AOMDV.
- Decisions: persistence-filtered TVI (Section 3.1), R2 hold-off 10 s, R1 and R4 off; second screening on the same
  seeds (Section 6.3).

### 6.3 Second screening design (seeds 501-510, paired with the first; 720 runs)

| Configuration | Purpose |
|---|---|
| TVQ2 (TviMemory 3 s, R2 hold-off 10 s, R3) | revised design |
| TVQ2-L2, TVQ2-L5 | persistence window 2 s and 5 s |
| TVQ2-H5 | R2 hold-off 5 s |
| TVQ2-noR2 | mode rule and R3 without R2 |
| TVQ2-GREEDY, TVQ2-BYPASS | TVI-driven mode against fixed modes |
| AOMDV+R3 | generic local repair without TVI (control) |

References (AOMDV, QMAODV, HQA-R, AOMDV+R3R4) are taken from the first screening (same seeds; the added attribute
does not change these protocols). Decisions before DEV: the TVQ2 configuration with the highest mean PDR (ties within
0.3 points: fewer control bytes) is carried to DEV; R2 is kept only if the best configuration with R2 beats TVQ2-noR2
by at least 0.3 points; the TVI-driven mode is kept only if it is not worse than both fixed modes. The comparison with
AOMDV+R3 is reported whatever its outcome.

### 6.4 Second screening: results (720 runs + 360 reference runs, commit c9c7f24)

| Configuration | mean PDR (%) | paired Δ to TVQ2 | control kB |
|---|---|---|---|
| AOMDV / QMAODV / HQA-R | 67.10 / 67.72 / 67.60 | -2.94 / -2.32 / -2.45 | 1931 / 1939 / 1938 |
| AOMDV+R3 / AOMDV+R3R4 | 69.60 / 69.24 | -0.44 / -0.80 | 1499 / 1539 |
| TVQ2 (L 3 s, R2 10 s, R3) | 70.04 | 0 | 1559 |
| TVQ2-L2 / -L5 / -H5 | 69.82 / 70.10 / 69.94 | -0.23 / +0.06 / -0.10 | 1593 / 1537 / 1581 |
| TVQ2-noR2 | 70.14 | +0.10 | 1513 |
| TVQ2-GREEDY / -BYPASS | 70.31 / 68.40 | +0.26 / -1.64 | 1504 / 1801 |

Paired differences with 95 % confidence intervals (normal approximation, n = 90; per channel n = 30):

- The persistence filter removed most of the channel-induced churn: mean TVI 0.04/0.08/0.11 on K0 at 10/40/70 m/s,
  0.06/0.09/0.11 on K1, 0.08/0.10/0.11 on K2 (first screening: up to 0.30 on K2).
- TVQ2 - AOMDV: +2.94 [+2.41, +3.47]; TVQ2 - QMAODV: +2.32; TVQ2 - HQA-R: +2.45; positive on every channel.
- AOMDV+R3 - AOMDV: +2.50 [+1.93, +3.07]: local repair explains most of the gain.
- TVQ2 - AOMDV+R3: +0.44 [+0.13, +0.75] (K0 +0.68 [+0.27, +1.08]; K1 +0.15 and K2 +0.50, not significant).
- R2: TVQ2-noR2 - TVQ2 = +0.10 [-0.19, +0.39]; R2 does not reach the required 0.3 points.
- Mode rule against the fixed GREEDY mode: overall -0.26 [-0.57, +0.04], but with opposite signs per channel:
  K0 +0.70 [+0.30, +1.11] for the TVI-driven mode; K1 -0.68 and K2 -0.81 (both significant) in favour of GREEDY.
  On K0 the TVI-driven mode spends 48-55 % of the time in EXPLORE at 40-70 m/s, which helps; on the fading channels
  the same exploration costs delivery, because the learnt Q values discriminate between unreliable links there.
- Applying the rule of Section 6.3 literally selects TVQ2-GREEDY (highest mean PDR; within 0.3 points the fewest
  control bytes), i.e. greedy Q exploitation with local repair, in which TVI plays no role. Decision pending
  (discussed with the author before any further stage).

### 6.5 Third screening design: learning first (seeds 501-510, paired; 360 runs)

Hypothesis from Section 6.4: exploration helps when the valid paths are equivalent (ideal channel, fast topology
change) and hurts when the learnt Q values already identify the reliable link (fading channels). Revised mode rule
(`DiscriminationMargin` m, `DiscriminationSamples` k): in EXPLORE and BYPASS the learnt Q values are followed
greedily whenever they discriminate, i.e. the best and the second-best valid path both have at least k MAC outcomes
and (Q1 - Q2) >= m·Q1; the TVI-driven exploration (EXPLORE) or head-path fallback (BYPASS) applies only while
learning is uninformative. GREEDY is unchanged. R2 is removed (Section 6.4); the preset is TVI with a 3-s persistence
filter + this rule (m = 0.10, k = 3) + R3.

| Configuration | Purpose |
|---|---|
| TVQ3 (m 0.10, k 3) | revised design |
| TVQ3-M05, TVQ3-M20 | margin 0.05 and 0.20 |
| TVQ3-S6 | 6 MAC outcomes required |

References from the earlier screenings (same seeds): AOMDV, QMAODV, HQA-R; TVQ2, TVQ2-GREEDY (= greedy Q-learning
with local repair; R2 never fires in GREEDY), AOMDV+R3.

**Stop rule (fixed before the run).** The best TVQ3 configuration must exceed TVQ2-GREEDY by at least 0.5 points of
mean PDR (paired). If it does, it is carried to DEV. If it does not, TVI-driven control is not pursued: the evaluation
continues with greedy Q-learning plus local repair, and the manuscript reports the TVI results as a negative finding.

### 6.6 Third screening: result (360 runs + references, commit 644c45d) - stop rule met: STOP

| Configuration | mean PDR (%) | paired Δ to TVQ2-GREEDY [95 % CI] | K0 / K1 / K2 |
|---|---|---|---|
| TVQ3 (m 0.10, k 3) | 70.13 | -0.18 [-0.44, +0.09] | +0.24 / -0.40 / -0.36 |
| TVQ3-M05 | 70.07 | -0.24 [-0.49, +0.02] | +0.10 / -0.45 / -0.36 |
| TVQ3-M20 | 70.02 | -0.29 [-0.56, -0.02] | -0.03 / -0.28 / -0.54 |
| TVQ3-S6 | 70.18 | -0.12 [-0.40, +0.16] | +0.34 / -0.22 / -0.49 |
| TVQ2-GREEDY (greedy Q + R3) | 70.31 | 0 | |
| AOMDV+R3 | 69.60 | -0.71 [-1.04, -0.37] | +0.03 / -0.83 / -1.32 |

No TVQ3 configuration exceeds greedy Q-learning with local repair; the stop rule of Section 6.5 applies. TVI-driven
control (mode switching, exploration, head-path fallback, proactive refresh, path-lifetime scaling) is not pursued
further and is reported as a negative finding. The components with a measurable effect are local repair (R3:
+2.50 points over AOMDV) and greedy exploitation of the MAC-learnt link reliability (+0.71 over AOMDV+R3, mainly on
the fading channels). The continuation of the study is decided with the author before any further stage.

Selection rule (DEV): highest mean PDR over the DEV conditions (S1, K0/K1/K2 × vmax 10/40/70); candidates within
0.5 points of the best are ranked by control bytes per received data packet (lowest first). The result is written
to `results/selection.json` and the repository is tagged `design-frozen` before TEST. The design is not changed after
TEST results have been seen; any further analysis is labelled post hoc.

### 6.7 Fourth screening: channel-gated route refresh (design, fixed before the run)

Motivation (post-hoc, therefore treated as a hypothesis and screened under a stop rule). Taking, per condition, the
best TVQ configuration of the three screenings minus TVQ2-GREEDY gives a mean upper bound of +0.84 points; the gains
lie on K0 only (+1.10 / +2.39 / +3.21 at vmax 10 / 40 / 70 m/s) and come from first-round configurations with frequent
proactive refresh (R2, hold-off 2 s). On the fading channels the same refresh lost PDR. Interpretation: on a clean
channel, route breaks are caused by mobility and early rediscovery pays; on a lossy channel, breaks are caused by frame
loss and rediscovery only adds load. The learning-first rule of Section 6.5 is not pursued: its ceiling is TVQ2-GREEDY
itself, and per-next-hop evidence gates overlap with earlier work.

Mechanism (H-SAQMAODV preset). Forwarding is greedy on Q (FixedMode GREEDY). The TVI controls the route set only:
R2 issues a refresh request for an active destination when the persistence-filtered TVI exceeds `RefreshTvi` (0.08)
and the node's smoothed MAC delivery ratio of its own unicast data frames (EWMA, beta 0.5, windows of at least five
frames) is at least `RefreshAckThreshold` (0.95); hold-off 2 s per destination. R3 local repair stays on. The delivery
ratio acts only as a gate on route-set maintenance; it does not enter the reward or the path choice. Observed node means
in the first screening: K0 0.98, K1 0.86, K2 0.68 (ratios per run).

Variants (seeds 501-510, 9 conditions, 540 runs): TVQ4 (defaults), TVQ4-T06 / TVQ4-T10 (RefreshTvi 0.06 / 0.10),
TVQ4-G90 (gate 0.90), TVQ4-noGate (gate off), TVQ4-H5 (hold-off 5 s). References from earlier screenings on the same
seeds: AOMDV, QMAODV, HQA-R, TVQ (first round), TVQ2-GREEDY, AOMDV+R3.

Stop rule (unchanged): the best variant must exceed TVQ2-GREEDY by at least 0.5 points (paired mean over the 90 runs);
otherwise the TVI is reported as a negative result and the protocol is greedy Q-learning with local repair. If met, the
best variant is frozen for DEV (seeds 601-610) without further tuning.

### 6.8 Fourth screening: result (540 runs + references, commit c0ca6cc) - stop rule met: STOP

| Configuration | mean PDR (%) | paired delta to TVQ2-GREEDY [95 % CI] | K0 / K1 / K2 |
|---|---|---|---|
| TVQ4 (TVI > 0.08, gate 0.95, hold-off 2 s) | 70.21 | -0.09 [-0.43, +0.24] | +1.20 / -1.37 / -0.11 |
| TVQ4-T06 | 70.08 | -0.23 [-0.61, +0.16] | +1.46 / -1.84 / -0.30 |
| TVQ4-T10 | 70.30 | -0.00 [-0.29, +0.29] | +1.23 / -0.85 / -0.39 |
| TVQ4-G90 | 69.80 | -0.50 [-0.90, -0.11] | +1.32 / -2.25 / -0.58 |
| TVQ4-noGate | 67.34 | -2.96 [-3.70, -2.23] | +1.42 / -4.67 / -5.64 |
| TVQ4-H5 | 70.22 | -0.08 [-0.39, +0.22] | +1.10 / -1.13 / -0.21 |

Findings.
1. Mobility-driven proactive refresh helps on the clean channel: +1.1 to +1.5 points on K0 in every variant, rising
   with speed (TVQ4 at 70 m/s: 90.58 % against 89.17 %).
2. The channel gate is necessary: without it the same refresh loses 4.7 (K1) and 5.6 (K2) points; with it the losses
   shrink to 0.1-1.4 points. The gate is imperfect on K1 because the per-node delivery ratio is spread around the
   threshold (mean 0.87-0.90; 387-508 refreshes and 1410-3899 suppressed refreshes per run).
3. Even a perfect gate (K0 gain, no loss elsewhere) would give at most +0.40 to +0.49 points on the mean over the three
   channels, below the 0.5-point rule.

Decision. By the pre-registered rule the TVI-driven mechanisms are not part of the proposed protocol. The configuration
carried forward is TVQ2-GREEDY (greedy Q-learning with local repair); channel-gated refresh is reported as a
condition-specific ablation (positive on K0, negative on fading channels).

### 6.9 Fifth screening: better learning (design, fixed before the run)

Position in the protocol line AODV -> AOMDV -> PMAODV -> QMAODV: the fifth round changes how the Q values are learnt,
not how learning is adapted (exploration, learning rate and reward weights stay fixed), so that it does not overlap
with self-adaptive variants of QMAODV.

Observation. A Q value belongs to a (destination, next hop) pair and to the insertion time of the path. AOMDV re-inserts
paths often (rediscovery, local repair), and every re-insertion resets the value and its sample count, even when the
next hop, and hence the first link, is unchanged. In addition, an unlearnt path is initialised with the normalised
inverse hop count in [0, 1], whereas learnt values lie on the scale r / (1 - gamma) (up to 10): a new path therefore
never competes with a learnt one under greedy selection.

Mechanisms (both off by default; with both off the protocols are unchanged).
- `QMemory` (time): on re-insertion through a next hop whose value was updated within QMemory, the value and its sample
  count are kept (evidence about the first link survives route maintenance).
- `QScaledPrior` (flag): an unlearnt path is initialised with its inverse-hop-count prior scaled to the largest learnt
  value among the valid paths, so that the shortest new path starts level with the best learnt one (ties go to the
  shorter path).

Variants (seeds 501-510, 9 conditions, 540 runs): TVQ5-base (preset, reproduces TVQ2-GREEDY with the new code),
TVQ5-M5 / TVQ5-M10 (QMemory 5 / 10 s), TVQ5-S (QScaledPrior), TVQ5-M5S (both), QMAODV-M5S (both on QMAODV, to show that
the learning changes are not specific to the greedy policy). The H-SAQMAODV preset is reset to greedy Q forwarding with
local repair (TVQ2-GREEDY); the R2 attributes of Section 6.7 stay available but off.

Stop rule (unchanged): the best TVQ5 variant must exceed TVQ2-GREEDY by at least 0.5 points (paired mean over the 90
runs). Otherwise TVQ2-GREEDY is frozen for DEV.

### 6.10 Fifth screening: result (540 runs + references, commit afe165a) - stop rule met: STOP

| Configuration | mean PDR (%) | paired delta to TVQ2-GREEDY [95 % CI] | K0 / K1 / K2 |
|---|---|---|---|
| TVQ5-base | 70.31 | +0.00 [+0.00, +0.00] | identical to TVQ2-GREEDY (reproduction check passed) |
| TVQ5-M5 | 70.26 | -0.04 [-0.33, +0.25] | +0.17 / +0.03 / -0.33 |
| TVQ5-M10 | 70.28 | -0.03 [-0.30, +0.25] | -0.13 / +0.07 / -0.02 |
| TVQ5-S | 70.35 | +0.04 [-0.27, +0.36] | -0.20 / +0.19 / +0.15 |
| TVQ5-M5S | 70.22 | -0.09 [-0.37, +0.19] | +0.02 / -0.11 / -0.18 |
| QMAODV-M5S (vs QMAODV) | 67.48 | -0.24 (sd 1.05) | - |

Findings. Both mechanisms act (per run: 850-5100 values kept across re-insertion, 1200-4700 scaled initialisations)
but do not change the PDR. Decisions with at least two valid paths remain 13 % of the data decisions; the room for any
path-selection rule is structurally small in scenario S1.

Summary of the five screening rounds (paired, seeds 501-510, 90 runs per configuration).
- Effective: local repair R3 (AOMDV+R3 - AOMDV = +2.50) and greedy Q selection on top of it (TVQ2-GREEDY - AOMDV+R3 =
  +0.71, on the fading channels: K0 -0.02, K1 +0.83, K2 +1.32).
- Not effective under the pre-registered rule: TVI-driven modes (round 2), learning-first rule (round 3),
  channel-gated proactive refresh (round 4, +1.2 on K0 only), learning persistence and scaled prior (round 5).
- Reproducibility: the same seeds and configuration give bit-identical results across code revisions.

### 6.11 DEV stage: selection of the final configuration (fixed before the run)

Candidates (preset H-SAQMAODV plus attributes):

| Candidate | Attributes | Content |
|---|---|---|
| SA-A | `ProactiveRefresh=false` | exploitation + local repair (TVQ2-GREEDY of the screening) |
| SA-B | preset | SA-A + self-adaptive maintenance: `RefreshTvi` 0.10, `RefreshAckThreshold` 0.95, hold-off 2 s (TVQ4-T10) |
| SA-C | `RefreshAckThreshold=0.97` | SA-B with a stricter channel gate (fewer refreshes on mildly fading links) |

Conditions: S1, K0/K1/K2 x vmax 10/40/70, Hello on, ARP DeadTimeout 5 s; seeds 601-610 (not used before); 270 runs.
Rule: highest mean PDR over the 90 runs of each candidate; candidates within 0.3 points of the best are ranked by mean
end-to-end delay (lowest first). Output `results/dev/selection.json`; the preset is then set to the selected candidate,
`results/selection.json` is committed and the repository is tagged `design-frozen`. No other value is changed after
DEV.

The stage also runs a timing probe (AOMDV, 50 and 70 UAVs, K1, vmax 40, seeds 601-602; not used for the selection)
to size the density scenarios of TEST.

### 6.12 DEV stage: result (274 runs, commit a8b7ea8) - selected SA-A

| Candidate | mean PDR (%) | mean delay (ms) | paired delta to SA-A [95 % CI] | K0 / K1 / K2 |
|---|---|---|---|---|
| SA-A | 70.92 | 120.5 | - | 91.57 / 75.65 / 45.54 |
| SA-B | 71.00 | 126.9 | +0.08 [-0.28, +0.43] | +1.16 [+0.81, +1.52] / -1.02 [-1.68, -0.37] / +0.09 |
| SA-C | 71.00 | 123.1 | +0.08 [-0.23, +0.39] | +1.19 [+0.85, +1.53] / -1.07 [-1.52, -0.63] / +0.13 |

Rule (Section 6.11): the three candidates lie within 0.3 points; the lowest mean delay selects **SA-A** (exploitation
of the learnt values + local repair). The preset `H-SAQMAODV` is set accordingly; `results/selection.json`.

Finding (replicated on seeds not used before): the self-adaptive refresh gains about 1.2 points on the clean channel
and loses about 1.0 point on the mildly fading channel K1, where the per-node delivery ratio (mean 0.87-0.90) does not
separate mobility-induced breaks from loss-induced ones; on K2 the gate closes and the refresh has no effect. This is
reported as a measured limitation of the delivery-ratio signal, with SA-B as a variant in TEST.

Timing probe (AOMDV, K1, vmax 40): 50 UAVs 154 s and 70 UAVs 242 s of wall time per run (30 UAVs: about 70 s).

## 7. TEST experiments (frozen with the tag design-frozen)

Configurations: AODV, AOMDV, PMAODV, QMAODV, HQA-R, **H-SAQMAODV** (preset = DEV selection SA-A) and
**H-SAQMAODV+AR** (with the self-adaptive refresh of candidate SA-B: `ProactiveRefresh` on, `RefreshHoldoff` 2 s,
`RefreshTvi` 0.10, `RefreshAckThreshold` 0.95). Hello on, ARP DeadTimeout 5 s everywhere. Four stages, run in this
order (T4 is paired with T1):

| Stage | Question | Conditions | Configurations | Seeds | Runs |
|---|---|---|---|---|---|
| test-t1 | speed x channel (main result) | S1, vmax 10/40/70 x K0, K1, K2 | the seven above | 701-730 | 1890 |
| test-t4 | controls | as T1 | QMAODV+R3, AOMDV+R3, H-SAQMAODV without R3, H-SAQMAODV+AR without the channel gate | 701-730 | 1080 |
| test-t2 | density (comparison scenario) | N 50, 70 (N 30 from T1) x K0, K1, K2, vmax 40 | the seven | 701-710 | 420 |
| test-t3 | offered load | 100, 500 kbit/s (250 from T1) x K0, K2, vmax 40 | the seven | 701-710 | 280 |

Each step of the protocol line is read against its predecessor (PMAODV vs AODV and AOMDV, QMAODV vs PMAODV,
H-SAQMAODV vs QMAODV), and the controls attribute the differences: QMAODV+R3 and AOMDV+R3 separate local repair from
exploitation; H-SAQMAODV without R3 is exploitation alone; H-SAQMAODV+AR without the gate shows whether adaptation to
the channel is needed. No value is tuned on TEST results.

Metrics: PDR; end-to-end delay; normalised routing load and control bytes; connectivity (upper bound of the PDR).
Diagnostics of the core protocols (they expose the weakness each step addresses): share of decisions with an
alternative path, packets routed by exploration, link breaks, RERR messages, local repairs and their success rate,
refreshes issued and suppressed by the gate. Statistics: comparisons paired by
seed, Wilcoxon signed-rank test, Holm correction within each table.

### 7.1 TEST results (3670 runs, commit d72d4be, tag design-frozen; no failed run)

**T1, speed x channel (seeds 701-730, 270 paired runs per comparison).** H-SAQMAODV minus configuration, PDR points;
Wilcoxon signed-rank, Holm:

| vs | mean | p (Holm) | K0 | K1 | K2 |
|---|---|---|---|---|---|
| AODV | +17.92 | 7e-36 | +0.06 | +28.97 | +24.74 |
| AOMDV | +3.08 | 2e-32 | -0.30 | +5.62 | +3.93 |
| PMAODV | +2.90 | 5e-31 | -0.41 | +5.61 | +3.51 |
| QMAODV | +2.62 | 2e-28 | -0.60 | +5.32 | +3.14 |
| HQA-R | +2.54 | 2e-28 | -0.51 | +4.87 | +3.25 |
| H-SAQMAODV+AR | -0.21 | 0.08 (n.s.) | -1.53 | +0.64 | +0.26 |

Delay and load: on K1 the mean delay falls from 146-162 ms (AOMDV, QMAODV) to 80-116 ms and the normalised routing
load from 5.3-5.6 to 2.7-3.3; RERR messages per run fall from about 3600 to about 500 (local repair succeeds in 83 % of
the cases). On K0 the differences are within one point; the adaptive refresh (+AR) gains 1.5 points there at a higher
routing load.

**T4, attribution (paired with T1).** H-SAQMAODV minus: QMAODV+R3 -0.01 (n.s.); AOMDV+R3 +0.52 (p 1e-8; K2 +1.20);
H-SAQMAODV without R3 +2.51; H-SAQMAODV+AR without the channel gate +1.91 (K0 -1.55, K1 +2.91, K2 +4.35). Reading
along the protocol line: route maintenance by local repair is the dominant step (about +2.5 points); learning-based
selection adds about +0.5 points over head-path forwarding once repair is present; exploitation and QMAODV's decaying
exploration are equivalent once repair is present; refresh without adaptation to the channel is harmful (-1.9), with
the gate it is neutral on average and positive on the clean channel.

**T2, density (comparison scenario, seeds 701-710).** H-SAQMAODV minus: AOMDV -1.34, PMAODV -1.49, QMAODV -1.92,
HQA-R -1.90 (Holm p 0.003-0.04); K0 within +-0.4, but K1 at 70 UAVs -6.5 and K2 at 50/70 UAVs -3.7/-5.6 against QMAODV.
Measured cause (K1/K2, 70 UAVs): local repairs still succeed in 72-80 % of the cases, but only about half of the
buffered packets are delivered after a repair, link breaks increase by 7-9 %, the MAC delivery ratio drops
(0.76 -> 0.72, 0.58 -> 0.53) and the control bytes increase; suppressing the RERR keeps sources on long, fragile routes
in a congested channel. Weakness reported: local repair needs to be aware of congestion and density. (AODV collapses
at 70 UAVs even on K0, 15 %.)

**T3, offered load (seeds 701-710).** H-SAQMAODV minus: AOMDV +2.25, PMAODV +1.64, HQA-R +1.42, QMAODV +1.32 (Holm
p < 0.004); largest on K2 at 100 kbit/s (+4.1 vs QMAODV); on K0 at 500 kbit/s -0.5 vs QMAODV.

### 7.2 Supplementary experiments (after the test; frozen code, declared before the run, no tuning)

Motivated by an internal review of the manuscript. Stage `supp`, 1710 runs, same S1 settings as T1 unless stated.

| Group | Question | Conditions | Configurations | Seeds | Runs |
|---|---|---|---|---|---|
| S1 | fair single-path baseline with repair | K0/K1/K2 x vmax 10/40/70 | single-path core (AOMDV, `MaxPaths=1`) without and with local repair | 701-730 | 540 |
| S2 | sensitivity to the ARP dead timeout | K1, K2, vmax 40; DeadTimeout 1, 10, 30 s (5 s from T1) | the seven T1 configurations | 701-710 | 420 |
| S3 | dependence of the route-choice share on the path limit | K0/K1/K2 x vmax 10/40/70; `MaxPaths` 2, 5 (3 from T1) | AOMDV, QMAODV, H-SAQMAODV | 701-710 | 540 |
| S4 | second mobility model | 3-D Gauss-Markov (alpha 0.85, mean speed U[5, 40] m/s), K0/K1/K2 | the seven T1 configurations | 701-710 | 210 |

These results are reported as robustness checks; the selected configuration and the T1-T4 results are unchanged.

**Results (1710 runs, commit 10251da; no failed run).**
- S1: single-path core minus ns-3 AODV +13.25 ± 0.31 (implementation difference, not multipath); AOMDV minus single path
  +1.59 ± 0.11; repair on a single path +3.32 ± 0.16 (K1 +6.73); single path with repair minus QMAODV +1.26;
  H-SAQMAODV minus single path with repair +1.36 ± 0.16 (K0 -1.01, K1 +2.35, K2 +2.73).
- S2: ranking unchanged for DeadTimeout 1-30 s (at 30 s +AR and H-SAQMAODV swap the first two places); H-SAQMAODV minus
  QMAODV 4.9 / 4.9 / 4.2 / 3.4 points at 1 / 5 / 10 / 30 s (K1/K2, vmax 40).
- S3: share of decisions with an alternative path 11.8-13.3 % for MaxPaths 2, 3, 5; H-SAQMAODV minus QMAODV 2.70 / 2.51 /
  2.27 points.
- S4: Gauss-Markov: H-SAQMAODV minus QMAODV +1.64 ± 0.69 (K0 -1.54, K1 +2.58, K2 +3.88); +AR minus H-SAQMAODV on K0 +1.78.

### 7.3 Second supplementary set (after two internal reviews; frozen code, declared before the run, no tuning)

| Stage | Group | Question | Conditions | Configurations | Seeds | Runs |
|---|---|---|---|---|---|---|
| supp2a | E | does a simple link-quality estimate do as well as Q-learning? | S1, K0/K1/K2 x vmax 10/40/70 | EWMA-LR = H-SAQMAODV with `Gamma=0` (score L <- (1-0.5) L + 0.5 r, same feedback, candidates, repair and expiry) | 701-730 | 270 |
| supp2a | A | ARP dead timeout at the ns-3 default | K1, K2, vmax 40, DeadTimeout 100 s | the seven T1 configurations | 701-710 | 140 |
| supp2a | D | does the loss in dense networks come from repair or from greedy selection? | N 50, 70 x K1, K2, vmax 40 | AOMDV+R3, H-SAQMAODV without R3 | 701-730 | 240 |
| supp2b | - | density with 30 seeds | as test-t2 | the seven | 711-730 (20 new) | 840 |
| supp2c | - | offered load with 30 seeds | as test-t3 | the seven | 711-730 (20 new) | 560 |

For supp2b and supp2c the 20 new seeds are reported separately and pooled with test-t2/t3 (30 seeds). Reading of group D:
if AOMDV+R3 also falls behind QMAODV and H-SAQMAODV without R3 does not, the loss is attributed to repair; if H-SAQMAODV
without R3 also falls behind, to greedy selection without exploration.

**Results of the second supplementary set (2050 runs, commit 4dc1626; no failed run).**
- E: H-SAQMAODV minus EWMA-LR -0.10 ± 0.20 (90 % interval [-0.27, +0.06], TOST p < 0.001): equivalent; EWMA-LR minus
  AOMDV+R3 +0.63 ± 0.19. The benefit of the learned values is a link-quality estimate, not the discounted bootstrap.
- A: ARP 100 s: H-SAQMAODV minus QMAODV +3.5 ± 2.4 (K1/K2, vmax 40, 10 seeds); H-SAQMAODV first.
- Density, 30 seeds: H-SAQMAODV minus QMAODV -1.86 ± 0.28 (K0 ~0, K1-50 +4.15, K1-70 -5.99, K2-50 -3.57, K2-70 -5.94);
  the 20 new seeds alone give the same within 0.4 points.
- D (30 seeds): AOMDV+R3 minus AOMDV -6.60 (K1-70), -3.22 (K2-50), -6.25 (K2-70); H-SAQMAODV without R3 minus QMAODV
  between -0.27 and +0.65; MAC queue drops rise with repair for both AOMDV and H-SAQMAODV. The loss in dense networks under
  fading is attributed to local repair (congestion), not to greedy selection.
- Load, 30 seeds: H-SAQMAODV minus QMAODV +1.31 ± 0.29 (K2-100 +4.14, K2-500 +2.19, K0-100 -0.79, K0-500 -0.33).
- No data packet dropped for TTL expiry in any run of the core-based protocols (5550 runs in T1-T4, supp, supp2a).

## 8. Related work to be distinguished

- HQA (Sun et al., 2025): infers instability from fluctuations of the Q values (Bayesian model, MCMC); H-SAQMAODV
  measures the cause (neighbour churn) and also controls the route set.
- TARRAQ (topology-aware resilient routing with adaptive Q-learning, 2023): uses the neighbour change rate to adapt
  the sensing interval; H-SAQMAODV uses neighbour churn to control the route set and the forwarding mode on the AOMDV
  core.
- PMAODV and QMAODV: the preceding steps on the same core.
