// license:BSD-3-Clause
// copyright-holders:Olivier Galibert
// MAME's 68000 (cpu/m68000/m68000.cpp), reduced to the core (see m68000.h): execution, input
// lines, reset, the decode table. The code kept is MAME's.

#include "emu.h"
#include "m68000.h"
#include <cstdlib>
#include <cstdio>
#ifdef VF2_R77_ORACLE
#include <tuple>
#endif

m68000_device::m68000_device(m68000_bus &bus, u32 clock)
	: cpu_device(machine_config{}, nullptr, "m68000", nullptr, clock)
{
	m_program.bus = m_opcodes.bus = m_cpu_space.bus = &bus;
#ifdef MODEL2_ORIGINAL
	m_program.pages = m_opcodes.pages = bus.memory_pages();
#endif
	m_program.kind = m68000_bus::PROGRAM;
	m_opcodes.kind = m68000_bus::OPCODES;
	m_cpu_space.kind = m68000_bus::CPU_SPACE;
}

void m68000_device::abort_access(u32 reason)
{
	m_post_run = reason;
	m_post_run_cycles = m_icount;
	m_icount = 0;
}

void m68000_device::do_post_run()
{
	m_icount = m_post_run_cycles;
	m_post_run_cycles = 0;
	switch(m_post_run) {
	case PR_BERR:
		m_inst_state = S_BUS_ERROR;
		m_inst_substate = 0;
		m_icount -= 10;
		break;
	}
	m_post_run = 0;
}

#ifdef MODEL2_ORIGINAL
namespace {
constexpr u32 first_scan = 0x1540, second_scan = 0x15c0;
constexpr unsigned scan_slots = 28, slot_bytes = 10;
constexpr int scan_taken_cycles = 52, scan_expiry_cycles = 56;
#if defined(VF2_R77_ORACLE) || defined(VF2_R77_STATS)
struct scan_counters {
    uint64_t stretches=0, slots=0, instructions=0, cycles=0, primary=0, secondary=0;
    uint64_t stop_active=0, stop_slice=0, stop_ym=0, expired=0;
    ~scan_counters()
    {
        if (stretches) std::fprintf(stderr,
            "R77 stretches %llu slots %llu instructions %llu cycles %llu scan1 %llu scan2 %llu active %llu slice %llu ym %llu expiry %llu\n",
            (unsigned long long)stretches,(unsigned long long)slots,(unsigned long long)instructions,
            (unsigned long long)cycles,(unsigned long long)primary,(unsigned long long)secondary,
            (unsigned long long)stop_active,(unsigned long long)stop_slice,(unsigned long long)stop_ym,
            (unsigned long long)expired);
    }
};
thread_local scan_counters scan_stats;
#endif
}

bool m68000_device::quiet_channel_scan()
{
    if (m_inst_substate || m_count_before_instruction_step || m_post_run ||
        m_next_state || m_int_next_state || m_nmi_pending || m_int_level > ((m_sr >> 8) & 7) ||
        (m_sr & SR_T) || access_to_be_redone_noclear() || !m_program.pages || !m_opcodes.pages ||
        m_icount <= scan_taken_cycles || m_ir != 0x082c || m_ird != 0x082c ||
        m_inst_state != m_decode_table[0x082c] || m_irc || m_dbin || m_au != m_pc + 2) return false;

    const u32 entry = m_pc - 2;
    const bool second = entry == second_scan;
    const u32 base = second ? 0xf01618 : 0xf01500;
    const unsigned remaining = u16(m_da[4]);
    if (remaining >= scan_slots || m_da[12] != base + (scan_slots - 1 - remaining) * slot_bytes)
        return false;

    constexpr auto page_shift = m68000_bus::page_shift;
    constexpr auto page_offset = m68000_bus::page_offset;
    const u16 *rom = m_opcodes.pages->read[entry >> page_shift];
    const unsigned ram_page = base >> page_shift;
    const u16 *ram = m_program.pages->read[ram_page];
    if (!rom || !ram || m_program.pages->write[ram_page] != ram ||
        m_opcodes.pages->write[entry >> page_shift]) return false;
    const auto opcode = [&](u32 address) { return rom[(address & page_offset) >> 1]; };
    if (rom != m_quiet_scan_rom) {
        m_quiet_scan_rom = rom;
        m_quiet_scan_qualified = true;
        for (const auto start : {first_scan, second_scan}) {
            const u16 prefix[] = {0x082c,0,0,0x6700,0x0064};
            const u16 tail[] = {0xd9fc,0,slot_bytes,0x51cc,0xff8c,0x4e75};
            for (unsigned i=0; i<std::size(prefix); ++i)
                m_quiet_scan_qualified &= opcode(start+2*i)==prefix[i];
            for (unsigned i=0; i<std::size(tail); ++i)
                m_quiet_scan_qualified &= opcode(start+0x6c+2*i)==tail[i];
        }
    }
    if (!m_quiet_scan_qualified) return false;

    const unsigned budget = m_program.bus->quiet_scan_budget(total_cycles(), unsigned(m_icount));
    unsigned slots = 0, used = 0;
    const u32 offset = m_da[12] & page_offset;
    for (; slots <= remaining; ++slots) {
        const unsigned debit = slots == remaining ? scan_expiry_cycles : scan_taken_cycles;
        if (used + debit >= budget) {
#if defined(VF2_R77_ORACLE) || defined(VF2_R77_STATS)
            if (budget < unsigned(m_icount)) ++scan_stats.stop_ym;
            else ++scan_stats.stop_slice;
#endif
            break;
        }
        // Both table bases and their stride are even. Only the upper byte
        // of each direct RAM word participates in the original BTST.
        if (ram[(offset + slots * slot_bytes) >> 1] & 0x0100) {
#if defined(VF2_R77_ORACLE) || defined(VF2_R77_STATS)
            ++scan_stats.stop_active;
#endif
            break;
        }
        used += debit;
    }
    if (!slots) return false;

#ifdef VF2_R77_ORACLE
    auto state = std::tie(m_da[4],m_da[12],m_ipc,m_pc,m_au,m_at,m_aob,m_dt,m_icount,m_t,
        m_isr,m_sr,m_dbin,m_edb,m_irc,m_ir,m_ird,m_ftu,m_aluo,m_alub,m_irdi,m_base_ssw,m_dcr,
        m_inst_state,m_inst_substate,m_next_state);
    const auto snapshot = [&] {
        return std::apply([](const auto &...values) { return std::make_tuple(values...); },state);
    };
    const auto untouched = [&] {
        std::array<u32,17> registers;
        std::copy_n(m_da,registers.size(),registers.begin());
        registers[4] = registers[12] = 0;
        return std::make_tuple(registers,m_int_vector,m_sp,m_bcount,m_count_before_instruction_step,
            m_movems,m_new_sr,m_dbout,m_alue,m_movemr,m_ssw,m_virq_state,m_nmi_pending,m_int_level,
            m_int_next_state,m_nmi_uses_generic,m_disable_interrupt_callback,m_last_vpa_time,
            m_post_run,m_post_run_cycles,access_to_be_redone_noclear());
    };
    const auto untouched_before = untouched();
    const auto before = snapshot();
    std::array<u16,m68000_bus::page_bytes/2> ram_before;
    std::copy_n(ram,ram_before.size(),ram_before.begin());
#endif

    const bool expired = slots == remaining + 1;
    const u32 next = expired ? entry + 0x76 : entry;
    m_da[12] += slots * slot_bytes;
    m_alub = remaining - (slots - 1);
    alu_add(m_alub,0xffff);
    set_16l(m_da[4],m_aluo);
    m_sr |= SR_Z;
    m_t = expired ? SR_Z : 0;
    m_dt = slot_bytes;
    m_dcr = 0;
    m_irdi = 0x51cc;
    m_ipc = entry + 0x72;
    m_at = entry;
    m_aob = m_pc = next + 2;
    m_au = next + 4;
    m_ir = m_ird = opcode(next);
    m_edb = m_irc = m_dbin = opcode(next+2);
    m_base_ssw = SSW_PROGRAM | SSW_R;
    set_ftu_const();
    m_inst_state = m_decode_table[m_ird];
    m_icount -= int(used);

#ifdef VF2_R77_ORACLE
    const auto after = snapshot();
    if (untouched() != untouched_before || !std::equal(ram_before.begin(),ram_before.end(),ram))
        std::abort();
    state = before;
    for (unsigned n=0; n<slots*4; ++n) {
        m_ipc = m_pc - 2;
        m_irdi = m_ird;
        (this->*(m_handlers_f[m_inst_state]))();
    }
    const auto reference = snapshot();
    if (after != reference || untouched() != untouched_before ||
        !std::equal(ram_before.begin(),ram_before.end(),ram)) {
        std::fprintf(stderr, "R77 oracle mismatch at %06x, %u slots, remaining %u, elapsed %u\n",
            entry,slots,remaining,used);
        unsigned field=0;
        std::apply([&](const auto &...values) {
            std::apply([&](const auto &...expected) {
                ((values==expected ? void() : (void)std::fprintf(stderr,"field %u fused %08x ref %08x\n",
                    field,unsigned(values),unsigned(expected)),++field),...);
            },reference);
        },after);
        std::abort();
    }
    state = after;
#endif
#if defined(VF2_R77_ORACLE) || defined(VF2_R77_STATS)
    ++scan_stats.stretches;
    scan_stats.slots += slots;
    scan_stats.instructions += slots*4;
    scan_stats.cycles += used;
    (second ? scan_stats.secondary : scan_stats.primary) += slots;
    scan_stats.expired += expired;
#endif
    return true;
}

#endif

void m68000_device::execute_run()
{
#ifdef MODEL2_ORIGINAL
    static const bool quiet_scan = std::getenv("DAYTONA_R77_QUIET_SCAN") != nullptr;
    const bool scan = quiet_scan && !on_instruction;
#endif
	m_icount -= m_count_before_instruction_step;
	if(m_icount < 0) {
		m_count_before_instruction_step = -m_icount;
		m_icount = 0;
	} else
		m_count_before_instruction_step = 0;

	for(;;) {
		if(m_icount > 0 && m_inst_substate)
			(this->*(m_handlers_p[m_inst_state]))();

		while(m_icount > 0) {
#ifdef MODEL2_ORIGINAL
            if (scan && (m_pc == first_scan + 2 || m_pc == second_scan + 2) &&
                quiet_channel_scan()) continue;
#endif
			if(m_inst_state >= S_first_instruction) {
				m_ipc = m_pc - 2;
				m_irdi = m_ird;

				debugger_instruction_hook(m_ipc);
			}
			(this->*(m_handlers_f[m_inst_state]))();
		}

		if(m_post_run)
			do_post_run();
		else
			break;
	}

	if(m_icount < 0) {
		m_count_before_instruction_step = -m_icount;
		m_icount = 0;
	}
}

void m68000_device::device_start()
{
	init_decode_table();

	m_handlers_f = s_handlers_df;
	m_handlers_p = s_handlers_dp;

	memset(m_da, 0, sizeof(m_da));
	m_ipc = 0;
	m_pc = 0;
	m_au = 0;
	m_at = 0;
	m_aob = 0;
	m_dt = 0;
	m_int_vector = 0;
	m_sp = 0;
	m_bcount = 0;
	m_count_before_instruction_step = 0;
	m_t = 0;
	m_movems = 0;
	m_isr = 0;
	m_sr = 0;
	m_new_sr = 0;
	m_dbin = 0;
	m_dbout = 0;
	m_edb = 0;
	m_irc = 0;
	m_ir = 0;
	m_ird = 0;
	m_ftu = 0;
	m_aluo = 0;
	m_alue = 0;
	m_alub = 0;
	m_movemr = 0;
	m_irdi = 0;
	m_base_ssw = 0;
	m_ssw = 0;
	m_dcr = 0;

	m_virq_state = 0;
	m_nmi_pending = 0;
	m_int_level = 0;
	m_int_next_state = 0;
	m_nmi_uses_generic = false;
	m_disable_interrupt_callback = false;
	m_last_vpa_time = 0;

	m_inst_state = 0;
	m_inst_substate = 0;
	m_next_state = 0;
	m_post_run = 0;
	m_post_run_cycles = 0;

	state_add(STATE_GENPCBASE, "CURPC", m_ipc);
	state_add(STATE_GENPC,     "PC",    m_pc);
	state_add(1,               "SR",    m_sr);

	set_icountptr(m_icount);
}

void m68000_device::device_reset()
{
	m_inst_state = S_RESET;
	m_inst_substate = 0;
	m_count_before_instruction_step = 0;
	m_post_run = 0;
	m_post_run_cycles = 0;
	m_last_vpa_time = 0;
	update_user_super();
}

void m68000_device::update_user_super()
{
	// the same spaces in user and supervisor mode on this board
	if(m_sr & SR_S)
		m_sp = 16;
	else
		m_sp = 15;
}

void m68000_device::execute_set_input(int inputnum, int state)
{
	if(inputnum == INPUT_LINE_NMI) {
		inputnum = 7;
		m_nmi_uses_generic = true;
	} else if(inputnum == 7)
		m_nmi_uses_generic = false;

	if(inputnum > (m_interrupt_mixer ? 7 : 3))
		return;

	u32 old_level = m_int_level;
	u32 vstate = m_virq_state;
	u32 blevel;

	if(state == ASSERT_LINE)
		vstate |= 1 << inputnum;
	else
		vstate &= ~(1 << inputnum);
	m_virq_state = vstate;

	if(m_interrupt_mixer) {
		for(blevel = 7; blevel > 0; blevel--)
			if(vstate & (1 << blevel))
				break;
	} else
		blevel = vstate;

	m_int_level = blevel;

	/* A transition from < 7 to 7 always interrupts (NMI) */
	/* Note: Level 7 can also level trigger like a normal IRQ */
	// FIXME: This may cause unintended level 7 interrupts if one or two IPL lines are asserted
	// immediately before others are cleared. The actual 68000 imposes an input hold time.
	if(old_level != 7 && m_int_level == 7)
		m_nmi_pending = true;

	update_interrupt();
}

void m68000_device::update_interrupt()
{
	if(m_nmi_pending)
		m_int_next_state = (7 << 24) | S_INTERRUPT;
	else if(m_int_level > ((m_sr >> 8) & 7))
		m_int_next_state = (m_int_level << 24) | S_INTERRUPT;
	else
		m_int_next_state = 0;
}

void m68000_device::init_decode_table()
{
	m_decode_table.resize(0x10000, S_ILLEGAL);

	for(int i=0; s_packed_decode_table[i].mask; i++) {
		u16 value = s_packed_decode_table[i].value;
		u16 mask = s_packed_decode_table[i].mask;
		u16 state = s_packed_decode_table[i].state;

		u16 cvalue = 0;
		do {
			if(m_decode_table[value | cvalue] == S_ILLEGAL)
				m_decode_table[value | cvalue] = state;
			cvalue = ((cvalue | mask) + 1) & ~mask;
		} while(cvalue);
	}
}

void m68000_device::set_ftu_const()
{
	switch(m_ird >> 12) {
	case 0x4: m_ftu = 0x80; break;
	case 0x5: case 0xe: m_ftu = (m_ird >> 9) & 7; if(!m_ftu) m_ftu = 8; break;
	case 0x6: case 0x7: m_ftu = s8(m_ird); break;
	case 0x8: case 0xc: m_ftu = 0xf; break;
	default: m_ftu = 0; break;
	}
}

void m68000_device::start_interrupt_vector_lookup()
{
	// flag for berr -> spurious

	int level = m_next_state >> 24;
	if(!m_disable_interrupt_callback) {
		if(m_interrupt_mixer)
			standard_irq_callback(level == 7 && m_nmi_uses_generic ? INPUT_LINE_NMI : level, m_pc);
		else {
			for(int i=0; i<3; i++)
				if(level & (1<<i))
					standard_irq_callback(i, m_pc);
		}
	}

	// Clear the nmi flag
	if(level == 7) {
		m_nmi_pending = false;
		update_interrupt();
	}
}

void m68000_device::end_interrupt_vector_lookup()
{
	m_int_vector = (m_edb & 0xff) << 2;
	m_int_next_state = 0;
}
