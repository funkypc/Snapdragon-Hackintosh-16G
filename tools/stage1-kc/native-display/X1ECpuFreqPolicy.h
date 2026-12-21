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
    uint32_t headroomNum;        // Linux schedutil 1.25x headroom: 5/4 (steady-state util <= 80%)
    uint32_t headroomDen;
    uint32_t saturateJumpUtil;   // High-freq single-core saturation >= 88% (901/1024): jump to max OPP
    uint32_t saturateSumUtil;    // Cluster sum util >= 260% (2662/4096): jump to max OPP
    uint32_t nearSaturateUtil;   // High-freq near-saturation >= 83% (850/1024): ramp 2.0x curKhz
    uint32_t lowFreqCapKhz;      // Low-freq pit ceiling (1440 MHz)
    uint32_t lowFreqSatUtil;     // Low-freq pit saturation >= 70% (717/1024): instant 3.42 GHz
    uint32_t lowFreqKickUtil;    // Low-freq pit burst >= 45% (461/1024) with +20% rising edge -> 2.52 GHz
    uint32_t lowFreqSustainedUtil;// Low-freq pit sustained >= 55% (563/1024) -> 2.52 GHz
    uint32_t lowFreqKickDelta;   // Rising-edge delta (+20% = 205/1024) to avoid steady-load sawtooth
    uint32_t lowFreqKickKhz;     // Immediate jump target out of low-freq pit (2515.2 MHz = OPP 8)
    uint32_t decayNum;           // PELT-like asymmetric EWMA decay: 3/4 per tick
    uint32_t decayDen;
    uint32_t downRateLimitTicks; // Down-rate limit: 5 ticks (~30ms at 6ms active period)
    uint32_t inputFloorLvl;      // Responsive HID floor on active clusters (7 = 2188.8 MHz)
};

struct X1ESchedutilClusterState {
    uint32_t emaDemandKhz;
    uint32_t downTicks;
    uint32_t prevMaxUtil1024;
    bool     initialized;
};

struct X1ESchedutilState {
    X1ESchedutilClusterState cluster[kNumClusters];
};

static inline X1ESchedutilParams defaultSchedutilParams()
{
    X1ESchedutilParams p = {};
    p.headroomNum          = 5u;
    p.headroomDen          = 4u;
    p.saturateJumpUtil     = 901u;     // 88% of 1024 (above 80% steady-state headroom ceiling)
    p.saturateSumUtil      = 2662u;    // 260% of 1024 (4 cores)
    p.nearSaturateUtil     = 850u;     // 83% of 1024 -> 2.0x curKhz
    p.lowFreqCapKhz        = 1440000u; // <= 1.44 GHz low-freq pit
    p.lowFreqSatUtil       = 717u;     // 70% at <=1.44 GHz -> 3.42 GHz
    p.lowFreqKickUtil      = 461u;     // 45% rising burst at <=1.44 GHz -> 2.52 GHz
    p.lowFreqSustainedUtil = 563u;     // 55% at <=1.44 GHz -> 2.52 GHz
    p.lowFreqKickDelta     = 205u;     // +20% rising-edge burst detector
    p.lowFreqKickKhz       = 2515200u; // OPP 8 (2.52 GHz) immediate launchpad
    p.decayNum             = 3u;
    p.decayDen             = 4u;
    p.downRateLimitTicks   = 5u;
    p.inputFloorLvl        = 7u;       // 2188800 kHz
    return p;
}

static inline void resetSchedutilState(X1ESchedutilState &st)
{
    for (uint32_t d = 0u; d < kNumClusters; ++d) {
        st.cluster[d].emaDemandKhz    = 0u;
        st.cluster[d].downTicks       = 0u;
        st.cluster[d].prevMaxUtil1024 = 0u;
        st.cluster[d].initialized     = false;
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

    // 2. Polling saturation & low-freq pit escape fast-paths:
    //    - High-freq (>= 88% core or >= 260% cluster sum) or low-freq (>= 70% core) -> instant maxKhz (3.42 GHz).
    //    - Low-freq pit (curKhz <= 1.44 GHz): sudden mid-tick burst (>= 45% with +20% rising edge)
    //      or >= 55% sustained leaps immediately to >= 2.52 GHz so cold app launches don't crawl.
    //    - High-freq near-saturation (>= 83%): ramp at least 2.0x curKhz (keeps 1.25x steady-state <= 80% oscillation-free).
    const bool inLowFreqPit = (curKhz <= rawParams.lowFreqCapKhz);
    const bool risingBurst = !st.initialized ||
                             (maxCoreUtil1024 >= st.prevMaxUtil1024 + rawParams.lowFreqKickDelta);
    if (maxCoreUtil1024 >= rawParams.saturateJumpUtil ||
        sumCoreUtil1024 >= rawParams.saturateSumUtil ||
        (inLowFreqPit && maxCoreUtil1024 >= rawParams.lowFreqSatUtil)) {
        rawDemand = maxKhz;
    } else if (inLowFreqPit &&
               (maxCoreUtil1024 >= rawParams.lowFreqSustainedUtil ||
                (maxCoreUtil1024 >= rawParams.lowFreqKickUtil && risingBurst))) {
        if (rawDemand < rawParams.lowFreqKickKhz)
            rawDemand = rawParams.lowFreqKickKhz;
    } else if (maxCoreUtil1024 >= rawParams.nearSaturateUtil) {
        const uint64_t rampKhz = static_cast<uint64_t>(curKhz) * 2ULL;
        if (rawDemand < rampKhz)
            rawDemand = rampKhz;
    }
    st.prevMaxUtil1024 = maxCoreUtil1024;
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
