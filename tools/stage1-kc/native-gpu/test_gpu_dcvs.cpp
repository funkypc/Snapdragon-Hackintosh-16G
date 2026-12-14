// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EGpuDcvsPolicy.h"
#include <cassert>
#include <cstdio>

using namespace x1e_dcvs;

static constexpr uint32_t kOppMHz[kNumOpps] = {
    0u, 300u, 390u, 550u, 687u, 744u, 800u,
    925u, 1000u, 1100u, 1175u, 1250u, 1375u, 1500u
};

int main()
{
    X1EDcvsParams params{};
    params.minOpp       = 2u;   // 390 MHz
    params.maxOpp       = 11u;  // 1250 MHz
    params.wakeOpp      = 5u;   // 744 MHz
    params.targetPct    = 50u;
    params.swapFloorOpp = 3u;   // 550 MHz
    params.oppLock      = 0u;
    params.swapHoldNs   = 120000000ULL;
    params.idleFloorNs  = 80000000ULL;
    params.wakeBoostNs  = 50000000ULL;

    constexpr uint64_t kTickNs = 10000000ULL; // 10 ms

    // 1. Light periodic swaps at 5% GPU busy must step down from 1250 MHz to swapFloor (550 MHz)
    //    instead of getting stuck at 1250 MHz forever.
    {
        X1EDcvsState st{};
        st.curOpp = 11u;
        uint64_t t = 1000000000ULL;
        st.idleSinceNs = t;
        for (int i = 0; i < 60; ++i) {
            t += kTickNs;
            X1EDcvsSample s{};
            s.nowNs = t;
            s.dtNs = kTickNs;
            s.busyNs = 500000ULL; // 5% busy
            s.swapDelta = (i % 2 == 0) ? 1ULL : 0ULL;
            s.ringBusy = false;
            auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
            st.curOpp = dec.wantOpp;
        }
        assert(st.curOpp == params.swapFloorOpp);
    }

    // 2. Completely idle drops cleanly to minOpp (390 MHz).
    {
        X1EDcvsState st{};
        st.curOpp = 6u;
        uint64_t t = 2000000000ULL;
        st.idleSinceNs = t;
        st.lastSwapNs = t;
        st.hasLastSwap = true;
        for (int i = 0; i < 25; ++i) {
            t += kTickNs;
            X1EDcvsSample s{};
            s.nowNs = t;
            s.dtNs = kTickNs;
            s.busyNs = 0ULL;
            s.swapDelta = 0ULL;
            s.ringBusy = false;
            auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
            st.curOpp = dec.wantOpp;
        }
        assert(st.curOpp == params.minOpp);
    }

    // 3. Heavy load (>85% busy) jumps immediately to maxOpp (1250 MHz).
    {
        X1EDcvsState st{};
        st.curOpp = 2u;
        X1EDcvsSample s{};
        s.nowNs = 3000000000ULL;
        s.dtNs = kTickNs;
        s.busyNs = 9000000ULL; // 90% busy
        s.swapDelta = 1ULL;
        s.ringBusy = true;
        auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
        assert(dec.wantOpp == params.maxOpp);
    }

    // 4. Active swap below swapFloor is protected by swapFloorOpp.
    {
        X1EDcvsState st{};
        st.curOpp = 2u;
        X1EDcvsSample s{};
        s.nowNs = 4000000000ULL;
        s.dtNs = kTickNs;
        s.busyNs = 100000ULL; // 1% busy
        s.swapDelta = 1ULL;
        s.ringBusy = false;
        auto dec = x1eDcvsStep(kOppMHz, kNumOpps, params, st, s);
        assert(dec.swapFloorActive);
        assert(dec.wantOpp == params.swapFloorOpp);
    }

    std::printf("test_gpu_dcvs: ALL PASSED\n");
    return 0;
}
