// SPDX-License-Identifier: MIT
#include "X1ECpuFreqPolicy.h"
#include <cassert>
#include <cstdio>

using namespace x1e_cpufreq_policy;

static constexpr uint32_t kOppKhz[kNumOpps] = {
    710400u,  806400u,  998400u,  1190400u, 1440000u,
    1670400u, 1920000u, 2188800u, 2515200u, 2707200u,
    2976000u, 3206400u, 3417600u
};

static uint32_t workKhzToUtil1024(uint32_t workKhz, uint32_t curKhz)
{
    if (curKhz == 0u)
        return kUtilScale;
    uint64_t u = (static_cast<uint64_t>(workKhz) * kUtilScale) / curKhz;
    return (u > kUtilScale) ? kUtilScale : static_cast<uint32_t>(u);
}

int main()
{
    const X1ESchedutilParams params = defaultSchedutilParams();

    // 1. Light desktop workload (~342 MHz actual work) starting at 3.42 GHz must settle to
    //    OPP 0 (710 MHz) and remain rock-solid there without frequency ping-pong.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[12];
        st.initialized = true;
        uint32_t curLvl = 12u;
        const uint32_t workKhz = 342000u; // ~10% at 3.42 GHz, ~48% at 710 MHz

        for (int i = 0; i < 40; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                          curLvl, 12u, u, u, false);
        }
        assert(curLvl == 0u);

        // Verify stability at OPP 0 over 50 more ticks (no gov=3-style sawtooth on steady 48% load).
        for (int i = 0; i < 50; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            assert(u >= 480u && u <= 510u); // ~48% busy at 710 MHz
            uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                                 curLvl, 12u, u, u, false);
            assert(next == 0u);
            curLvl = next;
        }
    }

    // 2. Sudden heavy single-core burst (>=70% util) from 710 MHz jumps straight to 3.42 GHz in 1 tick.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                             0u, 12u, 730u, 730u, false);
        assert(next == 12u);
    }

    // 3. Sudden heavy multi-core burst (>=260% cluster sum) jumps straight to 3.42 GHz in 1 tick.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                             0u, 12u, 680u, 2720u, false);
        assert(next == 12u);
    }

    // 4. Sustained medium workload (1.5 GHz real work) converges smoothly to OPP 6 (1920 MHz, ~1.25x headroom).
    {
        X1ESchedutilClusterState st{};
        uint32_t curLvl = 0u;
        const uint32_t workKhz = 1500000u; // 1.5 GHz * 1.25 = 1.875 GHz -> OPP 6 (1920 MHz)
        for (int i = 0; i < 60; ++i) {
            uint32_t u = workKhzToUtil1024(workKhz, kOppKhz[curLvl]);
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st,
                                          curLvl, 12u, u, u, false);
        }
        assert(curLvl == 6u);
    }

    // 5. Down-rate-limit prevents premature drop during brief frame gaps.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[8];
        st.initialized = true;
        uint32_t curLvl = 8u;
        for (uint32_t i = 0; i + 1u < params.downRateLimitTicks; ++i) {
            curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st, curLvl, 12u, 0u, 0u, false);
            assert(curLvl == 8u);
        }
        // Final idle tick steps down cleanly.
        curLvl = schedutilStepCluster(kOppKhz, kNumOpps, params, st, curLvl, 12u, 0u, 0u, false);
        assert(curLvl < 8u);
    }

    // 6. Brief HID input assist lifts boosted cluster to OPP 7 (2.19 GHz) and leaves idle clusters at OPP 0.
    {
        X1ESchedutilState full{};
        resetSchedutilState(full);
        uint32_t c0 = schedutilStepCluster(kOppKhz, kNumOpps, params, full.cluster[0], 0u, 12u, 50u, 50u, true);
        uint32_t c1 = schedutilStepCluster(kOppKhz, kNumOpps, params, full.cluster[1], 0u, 12u, 50u, 50u, false);
        assert(c0 == params.inputFloorLvl && c0 == 7u);
        assert(c1 == 0u);
    }

    // 7. Thermal ceiling clamps immediately regardless of downRateLimitTicks or load.
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[12];
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 12u, 8u, 1024u, 4096u, true);
        assert(next == 8u);
        next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, next, 1u, 1024u, 4096u, true);
        assert(next == 1u);
    }

    // 8. Low-freq pit escape: sudden mid-tick burst (idle 5% -> 48% at 710 MHz) leaps straight to >= 2.52 GHz!
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[0];
        st.prevMaxUtil1024 = 50u;
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 0u, 12u, 490u, 490u, false);
        assert(kOppKhz[next] >= params.lowFreqKickKhz);
    }

    // 9. Near-saturation at mid-freq (84% at 1.67 GHz) ramps at least 2.0x -> >= 3.2 GHz!
    {
        X1ESchedutilClusterState st{};
        st.emaDemandKhz = kOppKhz[5];
        st.prevMaxUtil1024 = 860u;
        st.initialized = true;
        uint32_t next = schedutilStepCluster(kOppKhz, kNumOpps, params, st, 5u, 12u, 860u, 860u, false);
        assert(kOppKhz[next] >= 3206400u);
    }

    std::printf("test_cpufreq_policy: ALL PASSED\n");
    return 0;
}
