// SPDX-License-Identifier: MIT
// Clean-room Lenovo Yoga Slim 7x (83ED) EC Fan RPM reader over Qualcomm GENI I2C5 (0x00B94000, addr 0x76).
// Protocol verified from Yoga Slim 7x ACPI DSDT & Linux yoga_slim7x_fan:
//   Write { 0x22, 0x01 } with repeated-start (STOP_STRETCH), Read 3 bytes { 0x02, rpm_lo, rpm_hi }.
// Register offsets and bit meanings follow Qualcomm QUPv3 GENI SE I2C specification
// (cross-verified with tools/stage1-kc/native-input/geni-i2c.h on live X1E80100 hardware).
// Bounded microsecond polling only; never modifies clocks, GPIOs, or firmware cooling curves.
#pragma once

#include <stdint.h>
#include <stddef.h>

namespace x1e_yoga_ec {

static constexpr uint64_t kI2c5PhysBase     = 0x00B94000ULL;
static constexpr uint64_t kI2c5PhysSize     = 0x00004000ULL;
static constexpr uint8_t  kEcI2cAddr        = 0x76u;

// GENI SE I2C5 寄存器偏移（均位于首个 4 KB MMIO 页内）
static constexpr uint32_t kGeniStatus       = 0x040u; // SE 状态寄存器（bit 0 = M_GENI_CMD_ACTIVE）
static constexpr uint32_t kGeniFwRev        = 0x068u; // 固件协议版本寄存器（0 / 0xFFFFFFFF 表示未上电/不可访问）
static constexpr uint32_t kTxTransLen       = 0x26cu; // I2C 写事务字节长度
static constexpr uint32_t kRxTransLen       = 0x270u; // I2C 读事务字节长度
static constexpr uint32_t kMCmd0            = 0x600u; // 主状态机命令寄存器（[31:27]=opcode, [15:9]=addr, [2]=STOP_STRETCH）
static constexpr uint32_t kMCmdCtrl         = 0x604u; // 主状态机控制寄存器（bit 1=ABORT, bit 2=CANCEL）
static constexpr uint32_t kMIrqStatus       = 0x610u; // 主状态机中断状态寄存器
static constexpr uint32_t kMIrqEn           = 0x614u; // 主状态机中断使能寄存器
static constexpr uint32_t kMIrqClear        = 0x618u; // 主状态机中断清除寄存器（写 1 清除）
static constexpr uint32_t kTxFifo           = 0x700u; // 发送 FIFO 入口（32-bit word）
static constexpr uint32_t kRxFifo           = 0x780u; // 接收 FIFO 出口（32-bit word）
static constexpr uint32_t kTxFifoStatus     = 0x800u; // 发送 FIFO 字数状态
static constexpr uint32_t kRxFifoStatus     = 0x804u; // 接收 FIFO 字数状态（[24:0]=RX_FIFO_WC）

// GENI_STATUS 位定义
static constexpr uint32_t kCmdActive        = (1u << 0);  // M_GENI_CMD_ACTIVE：主命令正在执行

// GENI_M_CMD0 操作码与参数位定义（opcode 位于 [31:27]）
static constexpr uint32_t kOpcodeWrite      = (1u << 27); // I2C_WRITE
static constexpr uint32_t kOpcodeRead       = (2u << 27); // I2C_READ
static constexpr uint32_t kOpcodeStopOnBus  = (7u << 27); // I2C_STOP_ON_BUS：在 SDA/SCL 上显式发送 I2C STOP 释放总线
static constexpr uint32_t kStopStretch      = (1u << 2);  // 保持总线不发 STOP，供紧随其后的 Repeated-START 读事务使用

// GENI_M_CMD_CTRL 控制位定义（注意：bit 1=ABORT、bit 2=CANCEL；旧版误把 CANCEL 写成 bit 0 导致无法取消卡死命令）
static constexpr uint32_t kCtrlAbort        = (1u << 1);  // M_GENI_CMD_ABORT：强制中止卡死命令
static constexpr uint32_t kCtrlCancel       = (1u << 2);  // M_GENI_CMD_CANCEL：优雅取消当前命令

// GENI_M_IRQ_STATUS 位定义（与 native-input/geni-i2c.h 及 QUPv3 GENI SE 规范对齐）
static constexpr uint32_t kIrqCmdDone       = (1u << 0);  // 命令正常完成
static constexpr uint32_t kIrqOverrun       = (1u << 1);  // M_CMD_OVERRUN：上一条命令尚未结束就写入了新 M_CMD0
static constexpr uint32_t kIrqIllegalCmd    = (1u << 2);  // M_ILLEGAL_CMD：非法命令
static constexpr uint32_t kIrqFailure       = (1u << 3);  // M_CMD_FAILURE：控制器内部命令失败
static constexpr uint32_t kIrqCmdCancel     = (1u << 4);  // M_CMD_CANCEL_DONE：CANCEL 完成确认
static constexpr uint32_t kIrqCmdAbort      = (1u << 5);  // M_CMD_ABORT_DONE：ABORT 完成确认
static constexpr uint32_t kIrqGp0           = (1u << 9);  // GP_IRQ_0（控制器通用异常）
static constexpr uint32_t kIrqNack          = (1u << 10); // GP_IRQ_1：从机地址或数据 NACK
static constexpr uint32_t kIrqBusProto      = (1u << 12); // GP_IRQ_3：I2C 总线协议错误
static constexpr uint32_t kIrqArbLost       = (1u << 13); // GP_IRQ_4：I2C 总线仲裁丢失
static constexpr uint32_t kIrqRxRdErr       = (1u << 24); // RX FIFO 读下溢错误
static constexpr uint32_t kIrqRxWrErr       = (1u << 25); // RX FIFO 写上溢错误
static constexpr uint32_t kIrqTxRdErr       = (1u << 28); // TX FIFO 读下溢错误
static constexpr uint32_t kIrqTxWrErr       = (1u << 29); // TX FIFO 写上溢/非法写错误

// 所有需触发总线恢复的错误中断掩码
static constexpr uint32_t kIrqErrMask       = kIrqOverrun | kIrqIllegalCmd | kIrqFailure |
                                              kIrqGp0 | kIrqNack | kIrqBusProto | kIrqArbLost |
                                              kIrqRxRdErr | kIrqRxWrErr | kIrqTxRdErr | kIrqTxWrErr;

static constexpr uint32_t kRxFifoWcMask     = 0x01FFFFFFu;
static constexpr uint32_t kMaxDrainWords    = 32u; // 接收 FIFO 排空上限，防止异常寄存器值导致死循环

// 寄存器读写回调抽象：内核侧走真实 MMIO + dsb sy，宿主机单元测试可注入模拟寄存器状态机
struct RegIo {
    void *ctx;
    uint32_t (*rd32)(void *ctx, uint32_t off);
    void (*wr32)(void *ctx, uint32_t off, uint32_t val);
};

static inline uint32_t mmioRd32(void *ctx, uint32_t off) {
    auto *b = static_cast<volatile uint8_t *>(ctx);
    return *reinterpret_cast<volatile uint32_t *>(b + off);
}

static inline void mmioWr32(void *ctx, uint32_t off, uint32_t v) {
    auto *b = static_cast<volatile uint8_t *>(ctx);
    *reinterpret_cast<volatile uint32_t *>(b + off) = v;
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __sync_synchronize();
#endif
}

// 排空 RX FIFO 中残留的旧字，防止上次失败或错位传输的残留数据污染本次 3 字节风扇应答
static inline void drainRxFifo(const RegIo &io) {
    uint32_t words = io.rd32(io.ctx, kRxFifoStatus) & kRxFifoWcMask;
    if (words > kMaxDrainWords)
        words = kMaxDrainWords;
    for (uint32_t i = 0; i < words; ++i) {
        (void)io.rd32(io.ctx, kRxFifo);
    }
}

// 优雅 CANCEL -> 必要时强制 ABORT -> 排空 RX FIFO 并清中断，均带严格有界超时（最多 ~4 ms）
static inline void cancelAndAbort(const RegIo &io, void (*delayUs)(uint32_t)) {
    io.wr32(io.ctx, kMCmdCtrl, kCtrlCancel);
    for (int i = 0; i < 100; ++i) {
        if (io.rd32(io.ctx, kMIrqStatus) & (kIrqCmdCancel | kIrqCmdDone))
            break;
        delayUs(20);
    }
    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);

    if (io.rd32(io.ctx, kGeniStatus) & kCmdActive) {
        io.wr32(io.ctx, kMCmdCtrl, kCtrlAbort);
        for (int i = 0; i < 100; ++i) {
            if (io.rd32(io.ctx, kMIrqStatus) & kIrqCmdAbort)
                break;
            delayUs(20);
        }
        io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);
    }
    drainRxFifo(io);
}

// 显式在物理 I2C5 总线上发送 STOP 条件（I2C_STOP_ON_BUS, opcode=7）：
// 此前写 {0x22, 0x01} 使用了 STOP_STRETCH，一旦超时或 NACK 后仅 cancel 控制器而未发 STOP，
// Lenovo EC 会一直停留在时钟延展/等待 Repeated-START 状态，导致后续写命令持续报 OVERRUN + TX_WR_ERR（rc=-4）。
static inline void issueStopOnBus(const RegIo &io, void (*delayUs)(uint32_t)) {
    if (io.rd32(io.ctx, kGeniStatus) & kCmdActive)
        return;

    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);
    io.wr32(io.ctx, kMCmd0, kOpcodeStopOnBus);

    uint32_t st = 0;
    for (int i = 0; i < 100; ++i) {
        st = io.rd32(io.ctx, kMIrqStatus);
        if (st & (kIrqCmdDone | kIrqErrMask))
            break;
        delayUs(20);
    }
    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);

    // 若 STOP_ON_BUS 本身超时或卡住，再执行一次有界 cancel/abort 兜底复位状态机
    if (!(st & kIrqCmdDone) || (io.rd32(io.ctx, kGeniStatus) & kCmdActive)) {
        cancelAndAbort(io, delayUs);
    }
}

// 完整 I2C5 总线自愈流程：
// 1) 若主命令仍处于 ACTIVE，先 CANCEL / ABORT 退出卡死状态机；
// 2) 显式发送 I2C_STOP_ON_BUS 释放可能被 STOP_STRETCH 锁住的 SDA/SCL 与 EC 从机状态；
// 3) 排空残留 RX FIFO 并清空所有锁存错误中断位；
// 4) 短暂等待 200 us 让 Lenovo EC 复位其 I2C 从机接收状态机，供紧随的重试使用。
static inline void recoverBus(const RegIo &io, void (*delayUs)(uint32_t)) {
    if (io.rd32(io.ctx, kGeniStatus) & kCmdActive) {
        cancelAndAbort(io, delayUs);
    }
    issueStopOnBus(io, delayUs);
    drainRxFifo(io);
    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);
    delayUs(200);
}

struct FanResult {
    int rc;           // 0 = OK, negative = error (-2=无时钟, -3=总线持续卡死, -4=写命令失败, -5=读命令失败, -6=应答头校验失败)
    uint32_t rpm;
    uint32_t fwRev;
    uint32_t irqSt;
    uint8_t  reply[4];
};

// 单次 EC 风扇 RPM 读取（不含重试）；任何阶段出错均会触发 recoverBus() 避免遗留卡死态
static inline FanResult readFanRpmOnce(const RegIo &io, void (*delayUs)(uint32_t)) {
    FanResult r = { -1, 0, 0, 0, {} };

    r.fwRev = io.rd32(io.ctx, kGeniFwRev);
    if (r.fwRev == 0u || r.fwRev == 0xFFFFFFFFu) {
        r.rc = -2; // controller not clocked/accessible
        return r;
    }

    // 入口预检：若控制器仍处于 ACTIVE、残留锁存错误（例如 OVERRUN/TX_WR_ERR）或 RX FIFO 非空，
    // 先执行一次总线自愈，再开始干净的 Write+Read 事务。
    const bool engineBusy = (io.rd32(io.ctx, kGeniStatus) & kCmdActive) != 0u;
    const bool latchedErr = (io.rd32(io.ctx, kMIrqStatus) & kIrqErrMask) != 0u;
    const bool staleRx    = (io.rd32(io.ctx, kRxFifoStatus) & kRxFifoWcMask) != 0u;
    if (engineBusy || latchedErr || staleRx) {
        recoverBus(io, delayUs);
        if (io.rd32(io.ctx, kGeniStatus) & kCmdActive) {
            r.irqSt = io.rd32(io.ctx, kMIrqStatus);
            r.rc = -3; // bus stuck active even after recovery
            return r;
        }
    }

    // 1. Write { 0x22, 0x01 } with STOP_STRETCH (Lenovo Yoga Slim 7x EC 读风扇 RPM 指令)
    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);
    io.wr32(io.ctx, kTxTransLen, 2u);
    uint32_t cmdW = kOpcodeWrite | ((uint32_t)kEcI2cAddr << 9) | kStopStretch;
    io.wr32(io.ctx, kMCmd0, cmdW);
    io.wr32(io.ctx, kTxFifo, 0x00000122u); // LE bytes: 0x22, 0x01

    uint32_t st = 0;
    for (int i = 0; i < 200; ++i) {
        st = io.rd32(io.ctx, kMIrqStatus);
        if (st & (kIrqCmdDone | kIrqErrMask))
            break;
        delayUs(25);
    }
    r.irqSt = st;
    io.wr32(io.ctx, kMIrqClear, st);
    if (!(st & kIrqCmdDone) || (st & kIrqErrMask)) {
        // 写阶段超时或出错：立刻 cancel/abort 并发送 STOP_ON_BUS 释放总线，避免留下永久卡死态
        recoverBus(io, delayUs);
        r.rc = -4;
        return r;
    }

    // 2. Repeated-START Read 3 bytes { len=2, rpm_lo, rpm_hi }
    io.wr32(io.ctx, kMIrqClear, 0xFFFFFFFFu);
    io.wr32(io.ctx, kRxTransLen, 3u);
    uint32_t cmdR = kOpcodeRead | ((uint32_t)kEcI2cAddr << 9);
    io.wr32(io.ctx, kMCmd0, cmdR);

    st = 0;
    for (int i = 0; i < 200; ++i) {
        st = io.rd32(io.ctx, kMIrqStatus);
        if (st & (kIrqCmdDone | kIrqErrMask))
            break;
        delayUs(25);
    }
    r.irqSt = st;
    if (!(st & kIrqCmdDone) || (st & kIrqErrMask)) {
        io.wr32(io.ctx, kMIrqClear, st);
        recoverBus(io, delayUs);
        r.rc = -5;
        return r;
    }

    uint32_t rxWords = io.rd32(io.ctx, kRxFifoStatus) & kRxFifoWcMask;
    uint32_t w0 = (rxWords > 0u) ? io.rd32(io.ctx, kRxFifo) : 0u;
    // 消费完首字后若仍有意外多余字则排空，保持 FIFO 干净
    if (rxWords > 1u)
        drainRxFifo(io);
    io.wr32(io.ctx, kMIrqClear, st);

    r.reply[0] = (uint8_t)(w0 & 0xFFu);
    r.reply[1] = (uint8_t)((w0 >> 8) & 0xFFu);
    r.reply[2] = (uint8_t)((w0 >> 16) & 0xFFu);
    r.reply[3] = (uint8_t)((w0 >> 24) & 0xFFu);
    if (r.reply[0] != 2u) {
        // 应答头不是预期长度 2（常见于 EC 刚从异常状态恢复），补发一次 STOP 保证总线干净
        recoverBus(io, delayUs);
        r.rc = -6;
        return r;
    }
    r.rpm = (uint32_t)r.reply[1] | ((uint32_t)r.reply[2] << 8);
    r.rc = 0;
    return r;
}

// 对外读取接口（支持注入 RegIo 供宿主机单测）：
// 若首次读取遇到瞬态总线错误（-4/-5/-6），在 recoverBus() 已释放总线并等待 EC 稳定后自动重试 1 次。
static inline FanResult readFanRpmWithIo(const RegIo &io, void (*delayUs)(uint32_t)) {
    FanResult r = readFanRpmOnce(io, delayUs);
    if (r.rc == -4 || r.rc == -5 || r.rc == -6) {
        r = readFanRpmOnce(io, delayUs);
    }
    return r;
}

// 内核侧默认入口（保持与 X1EGopDisplay.cpp 签名完全兼容）
static inline FanResult readFanRpm(volatile uint8_t *b, void (*delayUs)(uint32_t)) {
    FanResult r = { -1, 0, 0, 0, {} };
    if (!b || !delayUs)
        return r;
    RegIo io = { const_cast<uint8_t *>(b), mmioRd32, mmioWr32 };
    return readFanRpmWithIo(io, delayUs);
}

} // namespace x1e_yoga_ec
