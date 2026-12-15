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

    // 5. Smooth 4-tier UI frequency ladder (744 -> 800 -> 1000 -> 1250 MHz) replaces binary 687->1250 cliff
    assert(x1eDcvsUiFloorOpp(5u,  5u, 1u, 11u) == 5u);  // light UI -> 744 MHz (ACV=0)
    assert(x1eDcvsUiFloorOpp(25u, 5u, 1u, 11u) == 6u);  // moderate anim -> 800 MHz (ACV=0)
    assert(x1eDcvsUiFloorOpp(45u, 5u, 1u, 11u) == 8u);  // heavy blur/Mission Control -> 1000 MHz (ACV=0)
    assert(x1eDcvsUiFloorOpp(65u, 5u, 1u, 11u) == 11u); // peak compositing/3D -> 1250 MHz

    // 6. Decoupled DDR BW floor: never pins bwIdx=8 (ACV=1<<3) on light UI; keeps 10.7/14.4 GB/s (ACV=0)
    assert(x1eDcvsMinBwIdx(true,  true,  true,  true,  true,  true,  11u, 90u) == 0u); // display off -> 0
    assert(x1eDcvsMinBwIdx(false, true,  false, false, false, false, 1u,  0u)  == 0u); // idle -> 0 (allows Slumber)
    assert(x1eDcvsMinBwIdx(false, true,  true,  false, false, false, 5u,  10u) == 5u); // light HID -> 10.7 GB/s (ACV=0)
    assert(x1eDcvsMinBwIdx(false, true,  false, true,  false, true,  6u,  25u) == 5u); // light anim -> 10.7 GB/s (ACV=0)
    assert(x1eDcvsMinBwIdx(false, true,  false, true,  false, true,  8u,  45u) == 7u); // heavy anim -> 14.4 GB/s (ACV=0)
    assert(x1eDcvsMinBwIdx(false, true,  false, false, true,  false, 3u,  5u)  == 7u); // VPU/CDSP -> 14.4 GB/s (ACV=0)
    assert(x1eDcvsMinBwIdx(false, true,  false, true,  false, true,  11u, 65u) == 8u); // peak load -> 16.5 GB/s + ACV

    std::printf("test_gpu_dcvs: ALL PASSED\n");
    return 0;
}
