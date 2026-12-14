// SPDX-License-Identifier: MIT
//
// X1ECpuFreqPolicy.h: Clean-room Linux schedutil-style frequency-invariant CPU
// governor for Qualcomm X1E80100 (3 SCMI perf domains, 13 OPPs).
// Shared with standalone host unit tests (no XNU/IOKit dependencies).

#ifndef X1E_CPUFREQ_POLICY_H
#define X1E_CPUFREQ_POLICY_H

#include <stdint.h>

namespace x1e_cpufreq_policy {

static constexpr uint32_t kNumClusters = 3u;
static constexpr uint32_t kNumOpps     = 13u;
static constexpr uint32_t kUtilScale   = 1024u; // Linux SCHED_CAPACITY_SCALE

struct X1ESchedutilParams {
    uint32_t headroomNum;        // Linux schedutil 1.25x headroom: 5/4
    uint32_t headroomDen;
    uint32_t saturateJumpUtil;   // Single-core util >= 90% (922/1024): jump to max OPP
    uint32_t saturateSumUtil;    // Cluster sum util >= 280% (2867/4096): jump to max OPP
    uint32_t nearSaturateUtil;   // Single-core util >= 80% (819/1024): at least 1.5x curKhz
    uint32_t decayNum;           // PELT-like asymmetric EWMA decay: 3/4 per 16ms tick (~38ms half-life)
    uint32_t decayDen;
    uint32_t downRateLimitTicks; // Linux down_rate_limit: 3 ticks (~48ms at 16ms period)
    uint32_t inputFloorLvl;      // Mild single-cluster floor during brief HID input (4 = 1440 MHz)
};

struct X1ESchedutilClusterState {
    uint32_t emaDemandKhz;
    uint32_t downTicks;
    bool     initialized;
};

struct X1ESchedutilState {
    X1ESchedutilClusterState cluster[kNumClusters];
};

static inline X1ESchedutilParams defaultSchedutilParams()
{
    X1ESchedutilParams p = {};
    p.headroomNum        = 5u;
    p.headroomDen        = 4u;
    p.saturateJumpUtil   = 922u;  // 90% of 1024
    p.saturateSumUtil    = 2867u; // 280% of 1024 (4 cores)
    p.nearSaturateUtil   = 819u;  // 80% of 1024
    p.decayNum           = 3u;
    p.decayDen           = 4u;
    p.downRateLimitTicks = 3u;
    p.inputFloorLvl      = 4u;    // 1440000 kHz
    return p;
}

static inline void resetSchedutilState(X1ESchedutilState &st)
{
    for (uint32_t d = 0u; d < kNumClusters; ++d) {
        st.cluster[d].emaDemandKhz = 0u;
        st.cluster[d].downTicks    = 0u;
        st.cluster[d].initialized  = false;
    }
}

// Linux CPUFREQ_RELATION_L: lowest OPP whose frequency >= wantKhz, capped at maxLvl.
static inline uint32_t ceilOppForKhz(const uint32_t *oppKhz, uint32_t oppCount,
                                     uint32_t wantKhz, uint32_t maxLvl)
{
    if (!oppKhz || oppCount == 0u)
        return 0u;
    uint32_t hi = (maxLvl < oppCount) ? maxLvl : (oppCount - 1u);
    for (uint32_t i = 0u; i <= hi; ++i) {
        if (oppKhz[i] >= wantKhz)
            return i;
    }
    return hi;
}

static inline uint32_t schedutilStepCluster(const uint32_t *oppKhz, uint32_t oppCount,
                                            const X1ESchedutilParams &rawParams,
                                            X1ESchedutilClusterState &st,
                                            uint32_t curLvl, uint32_t thermalMaxLvl,
                                            uint32_t maxCoreUtil1024, uint32_t sumCoreUtil1024,
                                            bool inputBoostThisCluster)
{
    if (!oppKhz || oppCount == 0u)
        return 0u;

    const uint32_t lastOpp = oppCount - 1u;
    if (curLvl > lastOpp)
        curLvl = lastOpp;
    if (thermalMaxLvl > lastOpp)
        thermalMaxLvl = lastOpp;

    const uint32_t curKhz = oppKhz[curLvl];
    const uint32_t maxKhz = oppKhz[lastOpp];

    if (maxCoreUtil1024 > kUtilScale)
        maxCoreUtil1024 = kUtilScale;
    if (sumCoreUtil1024 > kUtilScale * 4u)
        sumCoreUtil1024 = kUtilScale * 4u;

    const uint32_t headroomNum = (rawParams.headroomNum > 0u) ? rawParams.headroomNum : 5u;
    const uint32_t headroomDen = (rawParams.headroomDen > 0u) ? rawParams.headroomDen : 4u;
    const uint32_t decayDen    = (rawParams.decayDen >= 2u) ? rawParams.decayDen : 4u;
    const uint32_t decayNum    = (rawParams.decayNum < decayDen) ? rawParams.decayNum : (decayDen - 1u);
    const uint32_t downLimit   = (rawParams.downRateLimitTicks > 0u) ? rawParams.downRateLimitTicks : 1u;

    // 1. Frequency-invariant demand: f_next = 1.25 * f_cur * (util / 1024)
    uint64_t rawDemand = (static_cast<uint64_t>(curKhz) * static_cast<uint64_t>(maxCoreUtil1024) *
                          static_cast<uint64_t>(headroomNum)) /
                         (static_cast<uint64_t>(kUtilScale) * static_cast<uint64_t>(headroomDen));

    // 2. Polling saturation fast-path: if a core is pegged at curKhz, true demand is unknown
    //    and may be much higher than curKhz; ramp immediately to avoid burst latency.
    if (maxCoreUtil1024 >= rawParams.saturateJumpUtil ||
        sumCoreUtil1024 >= rawParams.saturateSumUtil) {
        rawDemand = maxKhz;
    } else if (maxCoreUtil1024 >= rawParams.nearSaturateUtil) {
        const uint64_t rampKhz = (static_cast<uint64_t>(curKhz) * 3ULL) / 2ULL;
        if (rawDemand < rampKhz)
            rawDemand = rampKhz;
    }
    if (rawDemand > maxKhz)
        rawDemand = maxKhz;
    const uint32_t rawDemandKhz = static_cast<uint32_t>(rawDemand);

    // 3. PELT-like asymmetric EWMA: instant attack, smooth exponential decay.
    if (!st.initialized) {
        st.emaDemandKhz = rawDemandKhz;
        st.initialized  = true;
    } else if (rawDemandKhz >= st.emaDemandKhz) {
        st.emaDemandKhz = rawDemandKhz;
    } else {
        const uint64_t num = static_cast<uint64_t>(st.emaDemandKhz) * static_cast<uint64_t>(decayNum) +
                             static_cast<uint64_t>(rawDemandKhz) * static_cast<uint64_t>(decayDen - decayNum);
        st.emaDemandKhz = static_cast<uint32_t>(num / static_cast<uint64_t>(decayDen));
    }

    uint32_t targetKhz = st.emaDemandKhz;
    if (inputBoostThisCluster && rawParams.inputFloorLvl <= lastOpp) {
        const uint32_t floorKhz = oppKhz[rawParams.inputFloorLvl];
        if (targetKhz < floorKhz)
            targetKhz = floorKhz;
    }

    const uint32_t wantLvl = ceilOppForKhz(oppKhz, oppCount, targetKhz, thermalMaxLvl);

    // 4. Thermal ceiling takes effect immediately.
    if (curLvl > thermalMaxLvl) {
        st.downTicks = 0u;
        if (st.emaDemandKhz > oppKhz[thermalMaxLvl])
            st.emaDemandKhz = oppKhz[thermalMaxLvl];
        return thermalMaxLvl;
    }

    // 5. Asymmetric rate limits: scale UP immediately, wait downLimit ticks to scale DOWN.
    if (wantLvl > curLvl) {
        st.downTicks = 0u;
        return wantLvl;
    }
    if (wantLvl < curLvl) {
        st.downTicks++;
        if (st.downTicks >= downLimit) {
            st.downTicks = 0u;
            return wantLvl;
        }
        return curLvl;
    }

    st.downTicks = 0u;
    return curLvl;
}

} // namespace x1e_cpufreq_policy

#endif // X1E_CPUFREQ_POLICY_H
