// SPDX-License-Identifier: MIT
#include "X1EYogaEC.h"
#include <cassert>
#include <cstdio>

using namespace x1e_yoga_ec;

struct MockGeniI2c {
    uint32_t fwRev = 0x00000303u;
    uint32_t status = 0u;
    uint32_t irqStatus = 0u;
    uint32_t rxFifoWords = 0u;
    uint32_t rxFifoData[8] = {};
    uint32_t rxHead = 0u;

    // 故障注入开关
    int failWritesLeft = 0;
    uint32_t writeFailIrq = kIrqNack;
    int failReadsLeft = 0;
    uint32_t readFailIrq = kIrqBusProto;
    int badHeaderLeft = 0;
    bool ignoreCancel = false;
    bool ignoreAbort = false;
    bool requireStopBeforeNextWrite = false;
    uint16_t fanRpm = 3809u;

    // 观测计数
    int cancelCount = 0;
    int abortCount = 0;
    int stopOnBusCount = 0;
    int writeCount = 0;
    int readCount = 0;
    bool sawWrongCancelBit0 = false;

    void pushRx(uint32_t w) {
        assert(rxFifoWords < 8u);
        rxFifoData[(rxHead + rxFifoWords) % 8u] = w;
        rxFifoWords++;
    }

    uint32_t popRx() {
        if (rxFifoWords == 0u) return 0u;
        uint32_t w = rxFifoData[rxHead];
        rxHead = (rxHead + 1u) % 8u;
        rxFifoWords--;
        return w;
    }

    static uint32_t rd(void *ctx, uint32_t off) {
        auto *m = static_cast<MockGeniI2c *>(ctx);
        switch (off) {
        case kGeniFwRev:    return m->fwRev;
        case kGeniStatus:   return m->status;
        case kMIrqStatus:   return m->irqStatus;
        case kRxFifoStatus: return m->rxFifoWords;
        case kRxFifo:       return m->popRx();
        default:            return 0u;
        }
    }

    static void wr(void *ctx, uint32_t off, uint32_t val) {
        auto *m = static_cast<MockGeniI2c *>(ctx);
        switch (off) {
        case kMIrqClear:
            m->irqStatus &= ~val;
            break;
        case kMCmdCtrl:
            if (val & (1u << 0))
                m->sawWrongCancelBit0 = true;
            if (val & kCtrlCancel) {
                m->cancelCount++;
                if (!m->ignoreCancel) {
                    m->status &= ~kCmdActive;
                    m->irqStatus |= kIrqCmdCancel;
                }
            }
            if (val & kCtrlAbort) {
                m->abortCount++;
                if (!m->ignoreAbort) {
                    m->status &= ~kCmdActive;
                    m->irqStatus |= kIrqCmdAbort;
                }
            }
            break;
        case kMCmd0: {
            const uint32_t op = val & (0x1Fu << 27);
            if (op == kOpcodeStopOnBus) {
                m->stopOnBusCount++;
                m->requireStopBeforeNextWrite = false;
                m->status &= ~kCmdActive;
                m->irqStatus |= kIrqCmdDone;
            } else if (op == kOpcodeWrite) {
                m->writeCount++;
                if (m->requireStopBeforeNextWrite || (m->status & kCmdActive)) {
                    // 模拟真实硬件在未发 STOP_ON_BUS 或总线仍忙时的 OVERRUN + TX_WR_ERR
                    m->irqStatus |= (kIrqOverrun | kIrqTxWrErr);
                } else if (m->failWritesLeft > 0) {
                    m->failWritesLeft--;
                    m->requireStopBeforeNextWrite = true; // 模拟 STOP_STRETCH 卡住从机
                    m->status |= kCmdActive;
                    m->irqStatus |= m->writeFailIrq;
                } else {
                    m->irqStatus |= kIrqCmdDone;
                }
            } else if (op == kOpcodeRead) {
                m->readCount++;
                if (m->failReadsLeft > 0) {
                    m->failReadsLeft--;
                    m->status |= kCmdActive;
                    m->irqStatus |= m->readFailIrq;
                } else {
                    uint8_t hdr = (m->badHeaderLeft > 0) ? 0xFFu : 2u;
                    if (m->badHeaderLeft > 0) m->badHeaderLeft--;
                    uint32_t w = static_cast<uint32_t>(hdr)
                               | (static_cast<uint32_t>(m->fanRpm & 0xFFu) << 8)
                               | (static_cast<uint32_t>((m->fanRpm >> 8) & 0xFFu) << 16);
                    m->pushRx(w);
                    m->irqStatus |= kIrqCmdDone;
                }
            }
            break;
        }
        default:
            break;
        }
    }

    RegIo io() { return RegIo{ this, rd, wr }; }
};

static void noopDelay(uint32_t) {}

int main() {
    // 1. 正常读取风扇转速 (3809 RPM) 与停转 (0 RPM)
    {
        MockGeniI2c m;
        m.fanRpm = 3809u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 3809u);
        assert(!m.sawWrongCancelBit0);
        assert(m.stopOnBusCount == 0);

        m.fanRpm = 0u;
        r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 0u);
    }

    // 2. 复现实机卡死现场：入口检测到 ACTIVE + irq=0x20000002 (OVERRUN | TX_WR_ERR) + STOP_STRETCH
    //    必须先 cancel(bit2) -> STOP_ON_BUS(opcode=7) 自愈，然后一次成功读回转速。
    {
        MockGeniI2c m;
        m.status = kCmdActive;
        m.irqStatus = kIrqOverrun | kIrqTxWrErr; // 0x20000002
        m.requireStopBeforeNextWrite = true;
        m.fanRpm = 4211u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 4211u);
        assert(m.cancelCount == 1);
        assert(m.stopOnBusCount == 1);
        assert(!m.sawWrongCancelBit0);
    }

    // 3. 写阶段瞬态 NACK + STOP_STRETCH 卡住：recoverBus() 释放总线后自动重试第 2 次成功
    {
        MockGeniI2c m;
        m.failWritesLeft = 1;
        m.fanRpm = 3390u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 3390u);
        assert(m.writeCount == 2);
        assert(m.cancelCount == 1);
        assert(m.stopOnBusCount == 1);
    }

    // 4. 读阶段瞬态总线协议错误：recoverBus() 后自动重试成功
    {
        MockGeniI2c m;
        m.failReadsLeft = 1;
        m.fanRpm = 2850u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 2850u);
        assert(m.readCount == 2);
        assert(m.stopOnBusCount == 1);
    }

    // 5. CANCEL 失效时必须回退到 ABORT (bit1)，再发 STOP_ON_BUS 成功自愈
    {
        MockGeniI2c m;
        m.status = kCmdActive;
        m.ignoreCancel = true;
        m.fanRpm = 3100u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 3100u);
        assert(m.cancelCount == 1);
        assert(m.abortCount == 1);
        assert(m.stopOnBusCount == 1);
    }

    // 6. 入口 RX FIFO 残留脏字时必须先排空，不能错读脏字
    {
        MockGeniI2c m;
        m.pushRx(0xDEADBEEFu);
        m.fanRpm = 2400u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 2400u);
        assert(m.rxFifoWords == 0u);
    }

    // 7. 首次应答头异常 -> 自愈重试后恢复；持续异常返回 -6
    {
        MockGeniI2c m;
        m.badHeaderLeft = 1;
        m.fanRpm = 2600u;
        auto r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == 0 && r.rpm == 2600u);

        m.badHeaderLeft = 5;
        r = readFanRpmWithIo(m.io(), noopDelay);
        assert(r.rc == -6);
    }

    // 8. 永久硬件故障边界：无时钟 -> -2；彻底卡死 -> -3；持续 NACK -> -4
    {
        MockGeniI2c m;
        m.fwRev = 0u;
        assert(readFanRpmWithIo(m.io(), noopDelay).rc == -2);

        MockGeniI2c m2;
        m2.status = kCmdActive;
        m2.ignoreCancel = true;
        m2.ignoreAbort = true;
        assert(readFanRpmWithIo(m2.io(), noopDelay).rc == -3);

        MockGeniI2c m3;
        m3.failWritesLeft = 5;
        assert(readFanRpmWithIo(m3.io(), noopDelay).rc == -4);
    }

    std::printf("test_yoga_ec: ALL PASSED\n");
    return 0;
}
