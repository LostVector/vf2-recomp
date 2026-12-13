// Instruction-level fast path for the cabinet Z80 (chips z80_t core).
//
// The board currently executes the Z80 one T-state at a time through
// z80_tick(), so an instruction costs 4-23 dispatches plus a memory-request
// decode per tick. At 4 MHz that is the largest single simulation cost.
//
// This header executes a supported instruction from an M1/T2 boundary in one
// call and leaves exactly the state chips would leave at the next boundary:
// registers, F, R, wz, pc, addr, dlatch, opcode, pins, cpu.pins and step.
//
// The whole instruction shares one coarse timestamp (the boundary tick), so
// any access whose result depends on the exact T-state must fall back:
//   0xc000-0xc003  ADC shift latch (read shifts it, write reloads the channel)
//   0x8000-0x8006  cabinet ports; port 6 is the EEPROM data bit
//   0x8008         direction mask; the board re-drives newly enabled outputs,
//                  and port 0 clocks the EEPROM at the timestamp
// Reads of 0x8007/0x8009-0x800f and writes of 0x8009/0x800a-0x800f are pure
// state and stay on the fast path. Unsupported opcodes also return 0 without
// touching state or the bus, and the caller continues with the interpreter.
//
// The differential proof tools/acm/z80-fast-proof.cpp compares this path
// against z80_tick over randomized states, so the supported set is verified
// state-for-state, not assumed.
#pragma once
#if __has_include("z80.h")
#include "z80.h"
#else
#include "../../third_party/chips/z80.h"
#endif
#include <cstdint>

// The executor is a template over the access object, not a function-pointer
// table: the board's read()/write() then inline down to a direct array read for
// ROM and RAM, which is most of the remaining cost per instruction. Any object
// with these three methods works, including the adapter below.
//
//   uint8_t read(uint16_t addr);
//   void    write(uint16_t addr, uint8_t data);
//   bool    safe(uint16_t addr);   // false: access depends on the exact T-state
struct z80_fast_io {
    void *ctx;
    uint8_t (*read_fn)(void *, uint16_t);
    void (*write_fn)(void *, uint16_t, uint8_t);
    bool (*safe_fn)(void *, uint16_t);
    uint8_t read(uint16_t a) const { return read_fn(ctx, a); }
    void write(uint16_t a, uint8_t d) const { write_fn(ctx, a, d); }
    bool safe(uint16_t a) const { return safe_fn(ctx, a); }
};

namespace z80fast {

static inline uint8_t sz_flags(uint8_t v) { return v ? (v & Z80_SF) : Z80_ZF; }
static inline uint8_t parity(uint8_t v) {
    v ^= uint8_t(v >> 4); v &= 0x0f;
    return (0x6996u >> v) & 1 ? 0 : Z80_PF;
}
static inline uint8_t szp(uint8_t v) {
    return uint8_t(sz_flags(v) | (v & (Z80_XF | Z80_YF)) | parity(v));
}
static inline uint8_t szyxch_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return uint8_t(sz_flags(uint8_t(res)) | (res & (Z80_YF | Z80_XF)) |
                   ((res >> 8) & Z80_CF) | ((acc ^ val ^ res) & Z80_HF));
}
static inline uint8_t add_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return uint8_t(szyxch_flags(acc, val, res) |
                   ((((val ^ acc ^ 0x80) & (val ^ res)) >> 5) & Z80_VF));
}
static inline uint8_t sub_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return uint8_t(Z80_NF | szyxch_flags(acc, val, res) |
                   ((((val ^ acc) & (res ^ acc)) >> 5) & Z80_VF));
}
static inline uint8_t cp_flags(uint8_t acc, uint8_t val, uint32_t res) {
    return uint8_t(Z80_NF | sz_flags(uint8_t(res)) | (val & (Z80_YF | Z80_XF)) |
                   ((res >> 8) & Z80_CF) | ((acc ^ val ^ res) & Z80_HF) |
                   ((((val ^ acc) & (res ^ acc)) >> 5) & Z80_VF));
}
static inline uint8_t inc_flags(z80_t *c, uint8_t v) {
    uint8_t r = v + 1;
    uint8_t f = uint8_t(sz_flags(r) | (r & (Z80_XF | Z80_YF)) | ((r ^ v) & Z80_HF));
    if (r == 0x80) f |= Z80_VF;
    c->f = uint8_t(f | (c->f & Z80_CF));
    return r;
}
static inline uint8_t dec_flags(z80_t *c, uint8_t v) {
    uint8_t r = v - 1;
    c->f = uint8_t(Z80_NF | sz_flags(r) | (r & (Z80_XF | Z80_YF)) | ((r ^ v) & Z80_HF) |
                   (r == 0x7f ? Z80_VF : 0) | (c->f & Z80_CF));
    return r;
}
static inline uint8_t rot_cb(z80_t *c, uint8_t y, uint8_t v) {
    uint8_t r, carry;
    switch (y) {
    case 0: carry = v >> 7; r = uint8_t((v << 1) | carry); break;          // RLC
    case 1: carry = v & 1; r = uint8_t((v >> 1) | (carry << 7)); break;    // RRC
    case 2: carry = v >> 7; r = uint8_t((v << 1) | (c->f & Z80_CF)); break; // RL
    case 3: carry = v & 1; r = uint8_t((v >> 1) | ((c->f & Z80_CF) << 7)); break; // RR
    case 4: carry = v >> 7; r = uint8_t(v << 1); break;                    // SLA
    case 5: carry = v & 1; r = uint8_t((v >> 1) | (v & 0x80)); break;      // SRA
    case 6: carry = v >> 7; r = uint8_t((v << 1) | 1); break;              // SLL
    default: carry = v & 1; r = uint8_t(v >> 1); break;                    // SRL
    }
    c->f = uint8_t(szp(r) | (carry ? Z80_CF : 0));
    return r;
}

template <class IO>
static inline uint8_t rd(IO &io, uint8_t &bus_data, uint16_t addr) {
    const uint8_t v = io.read(addr);
    bus_data = v;
    return v;
}
template <class IO>
static inline void wr(IO &io, uint8_t &bus_data, uint16_t addr, uint8_t data) {
    bus_data = data;
    io.write(addr, data);
}

// T-states from an M1/T2 boundary to the next M1/T2 boundary are the
// instruction's total T-states. The fetch T1 already happened.
//
// materialize() writes the latches chips would hold at the next boundary. The
// caller supplies the next opcode byte, so a block reads it once and uses it
// both to decode the next instruction and to fill the bus.
static inline void materialize(z80_t *c, uint64_t *pins, uint16_t next,
                               uint8_t next_opcode, uint8_t last_opcode,
                               uint8_t bus_data) {
    c->pc = uint16_t(next + 1);
    c->pins = Z80_MAKE_PINS(Z80_M1 | Z80_MREQ | Z80_RD, next, bus_data);
    *pins = Z80_MAKE_PINS(Z80_M1 | Z80_MREQ | Z80_RD, next, next_opcode);
    c->step = Z80_M1_T2;
    c->prefix_active = false;
    c->hlx_idx = 0;
    c->opcode = last_opcode;
}

template <class IO>
static inline void finish(z80_t *c, IO &io, uint64_t *pins,
                          uint16_t next, uint8_t last_opcode, uint8_t bus_data) {
    materialize(c, pins, next, io.read(next), last_opcode, bus_data);
}

// Runs one instruction. op is the opcode already sitting on the bus and regs
// maps the r/r' encoding onto the CPU registers (hoisted out so a block does
// not rebuild it per instruction). Returns the total T-states, including the
// already-executed fetch T1, or 0 to fall back; on 0 no state and no bus write
// is changed.
template <class IO>
static inline int exec(z80_t *c, uint8_t op, int budget, IO &io,
                       uint8_t *const *regs, uint8_t &last_out, uint8_t &bus_out) {
    uint8_t bus_data = op;                        // last data byte on the bus
    uint16_t pc = c->pc;                          // operand cursor
    const uint16_t hl0 = c->hl;                   // M1/T4 sets addr = HL before dispatch
    int t = 0;
    int r_bump = 1;                               // one M1 for a plain opcode
    bool ea_set = false;
    uint8_t last = op;

    // Every case below assumes the instruction fully fits in the slice and may
    // touch the bus without a later budget check. No supported instruction is
    // longer than four bytes, so the caller's fetch-below-0x7ff8 guard keeps
    // every operand fetch out of the I/O window and lets the boundary
    // materialisation read the next opcode without a timestamp.

    switch (op) {
    case 0x00: t = 4; break;                                       // NOP
    case 0x76: return 0;                                           // HALT
    // LD r,n
    case 0x06: case 0x0E: case 0x16: case 0x1E:
    case 0x26: case 0x2E: case 0x3E: {
        if (pc >= 0x8000 && !io.safe(pc)) return 0;
        *regs[(op >> 3) & 7] = rd(io, bus_data, pc);
        c->pc = uint16_t(pc + 1);
        t = 7;
        break;
    }
    // INC/DEC r
    case 0x04: case 0x0C: case 0x14: case 0x1C:
    case 0x24: case 0x2C: case 0x3C:
        *regs[(op >> 3) & 7] = inc_flags(c, *regs[(op >> 3) & 7]);
        t = 4; break;
    case 0x05: case 0x0D: case 0x15: case 0x1D:
    case 0x25: case 0x2D: case 0x3D:
        *regs[(op >> 3) & 7] = dec_flags(c, *regs[(op >> 3) & 7]);
        t = 4; break;
    // INC/DEC (HL)
    case 0x34: case 0x35: {
        uint16_t ea = c->hl;
        if (!io.safe(ea)) return 0;
        uint8_t v = rd(io, bus_data, ea);
        c->addr = ea; ea_set = true; c->dlatch = v;
        uint8_t r = op == 0x34 ? inc_flags(c, v) : dec_flags(c, v);
        c->dlatch = r;
        wr(io, bus_data, ea, r);
        t = 11; break;
    }
    // INC/DEC rr
    case 0x03: c->bc++; t = 6; break;
    case 0x0B: c->bc--; t = 6; break;
    case 0x13: c->de++; t = 6; break;
    case 0x1B: c->de--; t = 6; break;
    case 0x23: c->hl++; t = 6; break;
    case 0x2B: c->hl--; t = 6; break;
    case 0x33: c->sp++; t = 6; break;
    case 0x3B: c->sp--; t = 6; break;
    // LD rr,nn
    case 0x01: case 0x11: case 0x21: case 0x31: {
        uint8_t lo = rd(io, bus_data, pc);
        uint8_t hi = rd(io, bus_data, uint16_t(pc + 1));
        uint16_t v = uint16_t(lo | (hi << 8));
        if (op == 0x01) c->bc = v;
        else if (op == 0x11) c->de = v;
        else if (op == 0x21) c->hl = v;
        else c->sp = v;
        c->pc = uint16_t(pc + 2);
        t = 10; break;
    }
    // ADD HL,rr
    case 0x09: case 0x19: case 0x29: case 0x39: {
        uint16_t v = op == 0x09 ? c->bc : op == 0x19 ? c->de : op == 0x29 ? c->hl : c->sp;
        uint16_t acc = c->hl;
        c->wz = uint16_t(acc + 1);
        uint32_t res = uint32_t(acc) + v;
        c->hl = uint16_t(res);
        c->f = uint8_t((c->f & (Z80_SF | Z80_ZF | Z80_VF)) |
                       (((acc ^ res ^ v) >> 8) & Z80_HF) | ((res >> 16) & Z80_CF) |
                       ((res >> 8) & (Z80_YF | Z80_XF)));
        t = 11; break;
    }
    // LD r,r' (0x40-0x7F except 0x76)
    case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x47:
    case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4F:
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x57:
    case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5F:
    case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x67:
    case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6F:
    case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7F: {
        uint8_t v = *regs[op & 7];
        *regs[(op >> 3) & 7] = v;
        t = 4; break;
    }
    case 0x46: case 0x4E: case 0x56: case 0x5E:
    case 0x66: case 0x6E: case 0x7E: {
        uint16_t ea = c->hl;
        if (!io.safe(ea)) return 0;
        uint8_t v = rd(io, bus_data, ea);
        c->addr = ea; ea_set = true;
        *regs[(op >> 3) & 7] = v;
        t = 7; break;
    }
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77: {
        uint16_t ea = c->hl;
        if (!io.safe(ea)) return 0;
        c->addr = ea; ea_set = true;
        wr(io, bus_data, ea, *regs[op & 7]);
        t = 7; break;
    }
    // ALU A,r / (HL)
    case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x87:
    case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8F:
    case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x97:
    case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9F:
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xA7:
    case 0xA8: case 0xA9: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAF:
    case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB7:
    case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBF: {
        uint8_t v = *regs[op & 7];
        uint8_t a = c->a;
        switch ((op >> 3) & 7) {
        case 0: c->f = add_flags(a, v, a + v); c->a = uint8_t(a + v); break;
        case 1: { uint32_t r = a + v + (c->f & Z80_CF); c->f = add_flags(a, v, r); c->a = uint8_t(r); break; }
        case 2: { uint32_t r = uint32_t(a - v); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 3: { uint32_t r = uint32_t(a - v - (c->f & Z80_CF)); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 4: c->a = uint8_t(a & v); c->f = uint8_t(szp(c->a) | Z80_HF); break;
        case 5: c->a = uint8_t(a ^ v); c->f = szp(c->a); break;
        case 6: c->a = uint8_t(a | v); c->f = szp(c->a); break;
        default: { uint32_t r = uint32_t(a - v); c->f = cp_flags(a, v, r); break; }
        }
        t = 4; break;
    }
    case 0x86: case 0x8E: case 0x96: case 0x9E:
    case 0xA6: case 0xAE: case 0xB6: case 0xBE: {
        uint16_t ea = c->hl;
        if (!io.safe(ea)) return 0;
        uint8_t v = rd(io, bus_data, ea);
        c->addr = ea; ea_set = true; c->dlatch = v;
        uint8_t a = c->a;
        switch ((op >> 3) & 7) {
        case 0: c->f = add_flags(a, v, a + v); c->a = uint8_t(a + v); break;
        case 1: { uint32_t r = a + v + (c->f & Z80_CF); c->f = add_flags(a, v, r); c->a = uint8_t(r); break; }
        case 2: { uint32_t r = uint32_t(a - v); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 3: { uint32_t r = uint32_t(a - v - (c->f & Z80_CF)); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 4: c->a = uint8_t(a & v); c->f = uint8_t(szp(c->a) | Z80_HF); break;
        case 5: c->a = uint8_t(a ^ v); c->f = szp(c->a); break;
        case 6: c->a = uint8_t(a | v); c->f = szp(c->a); break;
        default: { uint32_t r = uint32_t(a - v); c->f = cp_flags(a, v, r); break; }
        }
        t = 7; break;
    }
    // ALU A,n
    case 0xC6: case 0xCE: case 0xD6: case 0xDE:
    case 0xE6: case 0xEE: case 0xF6: case 0xFE: {
        uint8_t v = rd(io, bus_data, pc);
        c->pc = uint16_t(pc + 1);
        c->dlatch = v;
        uint8_t a = c->a;
        switch ((op >> 3) & 7) {
        case 0: c->f = add_flags(a, v, a + v); c->a = uint8_t(a + v); break;
        case 1: { uint32_t r = a + v + (c->f & Z80_CF); c->f = add_flags(a, v, r); c->a = uint8_t(r); break; }
        case 2: { uint32_t r = uint32_t(a - v); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 3: { uint32_t r = uint32_t(a - v - (c->f & Z80_CF)); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
        case 4: c->a = uint8_t(a & v); c->f = uint8_t(szp(c->a) | Z80_HF); break;
        case 5: c->a = uint8_t(a ^ v); c->f = szp(c->a); break;
        case 6: c->a = uint8_t(a | v); c->f = szp(c->a); break;
        default: { uint32_t r = uint32_t(a - v); c->f = cp_flags(a, v, r); break; }
        }
        t = 7; break;
    }
    // JR
    case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: {
        uint8_t d = rd(io, bus_data, pc);
        bool take;
        switch (op) {
        case 0x18: take = true; break;
        case 0x20: take = !(c->f & Z80_ZF); break;
        case 0x28: take = (c->f & Z80_ZF) != 0; break;
        case 0x30: take = !(c->f & Z80_CF); break;
        default: take = (c->f & Z80_CF) != 0; break;
        }
        const uint16_t fall = uint16_t(pc + 1);
        if (take) {
            const uint16_t tgt = uint16_t(fall + int8_t(d));
            if (tgt >= 0x8000 && !io.safe(tgt)) return 0;
            c->pc = tgt;
            c->dlatch = d;
            c->wz = tgt;
            t = 12;
        } else {
            c->pc = fall;
            c->dlatch = d;
            t = 7;
        }
        break;
    }
    // JP nn / JP cc,nn
    case 0xC3: case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xE2: case 0xEA: case 0xF2: case 0xFA: {
        const uint8_t lo = rd(io, bus_data, pc);
        const uint8_t hi = rd(io, bus_data, uint16_t(pc + 1));
        const uint16_t v = uint16_t(lo | (hi << 8));
        bool take;
        switch (op) {
        case 0xC3: take = true; break;
        case 0xC2: take = !(c->f & Z80_ZF); break;
        case 0xCA: take = (c->f & Z80_ZF) != 0; break;
        case 0xD2: take = !(c->f & Z80_CF); break;
        case 0xDA: take = (c->f & Z80_CF) != 0; break;
        case 0xE2: take = !(c->f & Z80_PF); break;
        case 0xEA: take = (c->f & Z80_PF) != 0; break;
        case 0xF2: take = !(c->f & Z80_SF); break;
        default: take = (c->f & Z80_SF) != 0; break;
        }
        if (take && v >= 0x8000 && !io.safe(v)) return 0;
        c->pc = take ? v : uint16_t(pc + 2);
        c->wz = v;
        t = 10;
        break;
    }
    case 0xE9: {                                                   // JP (HL)
        if (c->hl >= 0x8000 && !io.safe(c->hl)) return 0;
        c->pc = c->hl;
        t = 4;
        break;
    }
    // CALL nn
    case 0xCD: {
        uint8_t lo = rd(io, bus_data, pc);
        uint8_t hi = rd(io, bus_data, uint16_t(pc + 1));
        uint16_t v = uint16_t(lo | (hi << 8));
        if (v >= 0x8000 && !io.safe(v)) return 0;
        uint16_t npc = uint16_t(pc + 2);
        uint16_t sp1 = uint16_t(c->sp - 1), sp2 = uint16_t(c->sp - 2);
        if (!io.safe(sp1) || !io.safe(sp2)) return 0;
        wr(io, bus_data, sp1, uint8_t(npc >> 8));
        wr(io, bus_data, sp2, uint8_t(npc));
        c->sp = sp2; c->pc = v; c->wz = v;
        t = 17;
        break;
    }
    case 0xC9: {                                                   // RET
        uint16_t sp1 = c->sp, sp2 = uint16_t(c->sp + 1);
        if (!io.safe(sp1) || !io.safe(sp2)) return 0;
        uint8_t lo = rd(io, bus_data, sp1), hi = rd(io, bus_data, sp2);
        uint16_t tgt = uint16_t(lo | (hi << 8));
        if (tgt >= 0x8000 && !io.safe(tgt)) return 0;
        c->pc = tgt;
        c->sp = uint16_t(sp1 + 2);
        c->wz = tgt;
        t = 10;
        break;
    }
    // PUSH/POP
    case 0xC5: case 0xD5: case 0xE5: case 0xF5: {
        uint16_t v = op == 0xC5 ? c->bc : op == 0xD5 ? c->de : op == 0xE5 ? c->hl : c->af;
        uint16_t sp1 = uint16_t(c->sp - 1), sp2 = uint16_t(c->sp - 2);
        if (!io.safe(sp1) || !io.safe(sp2)) return 0;
        wr(io, bus_data, sp1, uint8_t(v >> 8));
        wr(io, bus_data, sp2, uint8_t(v));
        c->sp = sp2;
        t = 11;
        break;
    }
    case 0xC1: case 0xD1: case 0xE1: case 0xF1: {
        uint16_t sp1 = c->sp, sp2 = uint16_t(c->sp + 1);
        if (!io.safe(sp1) || !io.safe(sp2)) return 0;
        uint8_t lo = rd(io, bus_data, sp1), hi = rd(io, bus_data, sp2);
        uint16_t v = uint16_t(lo | (hi << 8));
        if (op == 0xC1) c->bc = v;
        else if (op == 0xD1) c->de = v;
        else if (op == 0xE1) c->hl = v;
        else c->af = v;
        c->sp = uint16_t(sp1 + 2);
        t = 10;
        break;
    }
    // CB prefix
    case 0xCB: {
        if (budget < 8) return 0;
        uint16_t a2 = pc;
        if (a2 >= 0x8000 && !io.safe(a2)) return 0;
        uint8_t cb = rd(io, bus_data, a2);
        pc = uint16_t(pc + 1);
        const uint8_t x = cb >> 6, y = (cb >> 3) & 7, z = cb & 7;
        r_bump = 2;
        last = cb;
        if (z == 6) {
            uint16_t ea = c->hl;
            if (!io.safe(ea)) return 0;
            c->addr = ea; ea_set = true;
            uint8_t v = rd(io, bus_data, ea);
            c->dlatch = v;
            if (x == 1) {
                uint8_t bit = uint8_t(v & (1u << y));
                c->f = uint8_t((c->f & Z80_CF) | Z80_HF |
                               (bit ? (bit & Z80_SF) : (Z80_ZF | Z80_PF)) |
                               ((c->wz >> 8) & (Z80_YF | Z80_XF)));
                t = 12;
            } else {
                uint8_t r;
                if (x == 0) r = rot_cb(c, y, v);
                else if (x == 2) r = uint8_t(v & ~(1u << y));
                else r = uint8_t(v | (1u << y));
                c->dlatch = r;
                wr(io, bus_data, ea, r);
                t = 15;
            }
        } else {
            uint8_t v = *regs[z];
            if (x == 1) {
                uint8_t bit = uint8_t(v & (1u << y));
                c->f = uint8_t((c->f & Z80_CF) | Z80_HF |
                               (bit ? (bit & Z80_SF) : (Z80_ZF | Z80_PF)) |
                               (v & (Z80_YF | Z80_XF)));
                t = 8;
            } else {
                uint8_t r;
                if (x == 0) r = rot_cb(c, y, v);
                else if (x == 2) r = uint8_t(v & ~(1u << y));
                else r = uint8_t(v | (1u << y));
                c->dlatch = r;
                *regs[z] = r;
                t = 8;
            }
        }
        c->pc = pc;
        break;
    }
    // FD/DD prefix: the second opcode is fetched here.
    case 0xDD: case 0xFD: {
        if (budget < 8) return 0;
        if (pc >= 0x8000 && !io.safe(pc)) return 0;
        uint8_t op2 = rd(io, bus_data, pc);
        r_bump = 2;
        last = op2;
        pc = uint16_t(pc + 1);
        uint16_t *ix = op == 0xDD ? &c->ix : &c->iy;
        switch (op2) {
        // LD r,(IX/IY+d)
        case 0x46: case 0x4E: case 0x56: case 0x5E:
        case 0x66: case 0x6E: case 0x7E: {
            if (pc >= 0x8000 && !io.safe(pc)) return 0;
            uint8_t d = rd(io, bus_data, pc);
            pc = uint16_t(pc + 1);
            uint16_t ea = uint16_t(*ix + int8_t(d));
            if (!io.safe(ea)) return 0;
            uint8_t v = rd(io, bus_data, ea);
            c->addr = ea; ea_set = true; c->wz = ea;
            *regs[(op2 >> 3) & 7] = v;
            c->pc = pc;
            t = 19;
            break;
        }
        // LD (IX/IY+d),r
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77: {
            if (pc >= 0x8000 && !io.safe(pc)) return 0;
            uint8_t d = rd(io, bus_data, pc);
            pc = uint16_t(pc + 1);
            uint16_t ea = uint16_t(*ix + int8_t(d));
            if (!io.safe(ea)) return 0;
            c->addr = ea; ea_set = true; c->wz = ea;
            wr(io, bus_data, ea, *regs[op2 & 7]);
            c->pc = pc;
            t = 19;
            break;
        }
        // LD (IX/IY+d),n
        case 0x36: {
            if (pc + 1 >= 0x8000 && !io.safe(pc)) return 0;
            uint8_t d = rd(io, bus_data, pc);
            uint8_t n = rd(io, bus_data, uint16_t(pc + 1));
            pc = uint16_t(pc + 2);
            uint16_t ea = uint16_t(*ix + int8_t(d));
            if (!io.safe(ea)) return 0;
            c->addr = ea; ea_set = true; c->wz = ea; c->dlatch = n;
            wr(io, bus_data, ea, n);
            c->pc = pc;
            t = 19;
            break;
        }
        // INC/DEC (IX/IY+d)
        case 0x34: case 0x35: {
            if (pc >= 0x8000 && !io.safe(pc)) return 0;
            uint8_t d = rd(io, bus_data, pc);
            pc = uint16_t(pc + 1);
            uint16_t ea = uint16_t(*ix + int8_t(d));
            if (!io.safe(ea)) return 0;
            c->addr = ea; ea_set = true; c->wz = ea;
            uint8_t v = rd(io, bus_data, ea);
            c->dlatch = v;
            uint8_t r = op2 == 0x34 ? inc_flags(c, v) : dec_flags(c, v);
            c->dlatch = r;
            wr(io, bus_data, ea, r);
            c->pc = pc;
            t = 23;
            break;
        }
        // ALU A,(IX/IY+d)
        case 0x86: case 0x8E: case 0x96: case 0x9E:
        case 0xA6: case 0xAE: case 0xB6: case 0xBE: {
            if (pc >= 0x8000 && !io.safe(pc)) return 0;
            uint8_t d = rd(io, bus_data, pc);
            pc = uint16_t(pc + 1);
            uint16_t ea = uint16_t(*ix + int8_t(d));
            if (!io.safe(ea)) return 0;
            uint8_t v = rd(io, bus_data, ea);
            c->addr = ea; ea_set = true; c->wz = ea; c->dlatch = v;
            uint8_t a = c->a;
            switch ((op2 >> 3) & 7) {
            case 0: c->f = add_flags(a, v, a + v); c->a = uint8_t(a + v); break;
            case 1: { uint32_t r = a + v + (c->f & Z80_CF); c->f = add_flags(a, v, r); c->a = uint8_t(r); break; }
            case 2: { uint32_t r = uint32_t(a - v); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
            case 3: { uint32_t r = uint32_t(a - v - (c->f & Z80_CF)); c->f = sub_flags(a, v, r); c->a = uint8_t(r); break; }
            case 4: c->a = uint8_t(a & v); c->f = uint8_t(szp(c->a) | Z80_HF); break;
            case 5: c->a = uint8_t(a ^ v); c->f = szp(c->a); break;
            case 6: c->a = uint8_t(a | v); c->f = szp(c->a); break;
            default: { uint32_t r = uint32_t(a - v); c->f = cp_flags(a, v, r); break; }
            }
            c->pc = pc;
            t = 19;
            break;
        }
        default: return 0;
        }
        break;
    }
    default: return 0;
    }

    if (t == 0) return 0;
    if (!ea_set) c->addr = hl0;
    c->r = uint8_t((c->r & 0x80) | ((c->r + r_bump) & 0x7f));
    last_out = last;
    bus_out = bus_data;
    return t;
}

// True when c sits on an M1/T2 opcode boundary the executor may take and the
// fetch is far enough below the I/O window that all four potential operand
// bytes stay out of it too.
static inline bool at_boundary(const z80_t *c, uint64_t pins, int budget) {
    return budget >= 23 && c->step == Z80_M1_T2 && !c->prefix_active &&
           !c->hlx_idx && !c->int_bits &&
           (pins & (Z80_M1 | Z80_MREQ | Z80_RD)) == (Z80_M1 | Z80_MREQ | Z80_RD) &&
           Z80_GET_ADDR(pins) < 0x7ff8;
}

static inline void reg_map(z80_t *c, uint8_t *regs[8]) {
    regs[0] = &c->b; regs[1] = &c->c; regs[2] = &c->d; regs[3] = &c->e;
    regs[4] = &c->h; regs[5] = &c->l; regs[6] = nullptr; regs[7] = &c->a;
}

// One instruction per call. Returns the total T-states or 0 to fall back.
template <class IO>
static inline int insn(z80_t *c, uint64_t *pins, int budget, IO &io) {
    if (!at_boundary(c, *pins, budget)) return 0;
    uint8_t *regs[8];
    reg_map(c, regs);
    uint8_t last = 0, bd = 0;
    const int t = exec(c, Z80_GET_DATA(*pins), budget, io, regs, last, bd);
    if (!t) return 0;
    finish(c, io, pins, c->pc, last, bd);
    return t;
}

// A block of instructions per call: keep decoding and executing at each
// boundary until the slice budget runs short or an instruction must fall back.
// The intermediate latches (pins, opcode, addr, dlatch, wz, step) are dead --
// only the state at the exit boundary is visible to z80_tick -- so they are
// written once, at the end, and the per-instruction call/return and boundary
// re-check disappear from the hot path.
//
// Returns the T-states consumed, or 0 when even the first instruction fell
// back (state untouched, caller continues with the interpreter).
template <class IO>
static inline int block(z80_t *c, uint64_t *pins, int budget, IO &io) {
    if (!at_boundary(c, *pins, budget)) return 0;
    uint8_t *regs[8];
    reg_map(c, regs);
    uint8_t last = 0, bd = 0;
    uint8_t op = Z80_GET_DATA(*pins);
    int total = 0;
    for (;;) {
        const int t = exec(c, op, budget, io, regs, last, bd);
        if (!t) {
            if (!total) return 0;
            // c->pc already points one past the opcode of the instruction that
            // fell back, so the boundary is that opcode's address.
            const uint16_t next = uint16_t(c->pc - 1);
            materialize(c, pins, next, io.read(next), last, bd);
            return total;
        }
        total += t;
        budget -= t;
        const uint16_t next = c->pc;
        if (budget < 23 || next >= 0x7ff8) {
            materialize(c, pins, next, io.read(next), last, bd);
            return total;
        }
        op = io.read(next);
        c->pc = uint16_t(next + 1);
    }
}

} // namespace z80fast
