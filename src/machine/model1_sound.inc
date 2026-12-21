// license:BSD-3-Clause
// copyright-holders:R. Belmont
// Sega Model 1 sound board wiring, based on MAME's shared/segam1audio.cpp.
#include "../../third_party/mame/m68000/m68000.h"
#include "../../third_party/model1-multipcm/multipcm.h"
#include "../../third_party/ymfm/ymfm_opn.h"

struct model2a::original_sound_board : m68000_bus, ymfm::ymfm_interface
{
	static constexpr u32 FM_CLOCK = 8000000;
	static constexpr u32 PCM_CLOCK = 10000000;
	static constexpr u32 FM_DIVISOR = 144, PCM_DIVISOR = 224;
	static constexpr uint64_t NEVER = UINT64_MAX;

	explicit original_sound_board(model2a &board)
		: m(board), rom(m.m_roms.regions[romset::AUDIOCPU]),
		  pcm1(PCM_CLOCK, samples(0), sample_size()), pcm2(PCM_CLOCK, samples(1), sample_size())
	{
		ym.reset();
		if (std::getenv("DAYTONA_R86_DEFER_FM")) {
			fm_deferred = std::make_unique<deferred_fm>();
			fm_deferred->chip.reset();
		}
		if (std::getenv("VF2_R56_PAGE_MAP")) build_memory_pages();
	}

	const direct_pages *memory_pages() const override { return direct.get(); }

	unsigned quiet_scan_budget(uint64_t now, unsigned budget) const override
	{
		// The scheduler caps run() at its next timer, including UART. YM timers
		// and busy expiry are private to the board and normally caught by flush.
		// Stop strictly before the earliest future one even without an MMIO read.
		static_assert(SOUND_CPU_CLOCK == 10000000 && FM_CLOCK == 8000000);
		for (uint64_t clock : {fm_timers[0], fm_timers[1], busy_end}) {
			if (clock == NEVER) continue;
			const uint64_t cpu = clock + (clock + 3) / 4;
			if (cpu > now && cpu - now < budget)
				budget = unsigned(cpu - now);
		}
		return budget;
	}

	void detach_program_rom()
	{
		if (!direct) return;
		// The detached board takes ownership of the program region.
		for (auto &page : direct->read)
			page = nullptr;
		map_ram();
		std::vector<u16>().swap(rom_words);
	}

	void receive(u8 byte)
	{
		if (!(uart_command & 4) || !m.m_sound_on) return;
		if (rx_ready) uart_errors |= 0x10;
		rx_data = byte;
		rx_ready = true;
		m.set_input_line(L_68K_IRQ0 + 2, ASSERT_LINE);
	}

	u16 peek(offs_t addr) override
	{
		addr &= ~1u;
		if (addr >= 0xf00000 && addr < 0xf10000) return ram[(addr - 0xf00000) >> 1];
		if (addr >= 0x080000 && addr < 0x0a0000) addr -= 0x060000;
		if (addr < rom.size()) return (u16(rom[addr]) << 8) | rom[addr + 1];
		return 0xffff;
	}

	u16 read(int space, offs_t addr, u16 mask) override
	{
		if (space == CPU_SPACE) return 0x18 + ((addr >> 1) & 7);
		if (!(mask & 0xff)) return peek(addr);
		addr &= ~1u;
		if (addr == 0xc20000) {
			rx_ready = false;
			m.set_input_line(L_68K_IRQ0 + 2, CLEAR_LINE);
			return rx_data;
		}
		if (addr == 0xc20002) return 0x85 | (rx_ready ? 2 : 0) | uart_errors;
		if ((addr & 0xfffff8) == 0xc40000 || (addr & 0xfffff8) == 0xc60000) return 0;
		if (addr >= 0xd00000 && addr < 0xd00008) {
			flush_fm(cycles());
			return ym.read((addr - 0xd00000) >> 1);
		}
		return peek(addr);
	}

	void write(offs_t addr, u16 data, u16 mask) override
	{
		addr &= ~1u;
		if (addr >= 0xf00000 && addr < 0xf10000) {
			u16 &storage = ram[(addr - 0xf00000) >> 1];
			storage = (storage & ~mask) | (data & mask);
			return;
		}
		if (!(mask & 0xff)) return;
		if (addr == 0xc20002) {
			if (uart_needs_mode) uart_needs_mode = false;
			else {
				uart_command = u8(data);
				uart_needs_mode = BIT(data, 6);
				if (BIT(data, 4)) uart_errors = 0;
			}
		} else if ((addr & 0xfffff8) == 0xc40000 || (addr & 0xfffff8) == 0xc60000) {
			auto &chip = BIT(addr, 17) ? pcm2 : pcm1;
			const auto now = cycles();
			if (defer_pcm) {
				if (chip.deferred_queue_full()) flush_pcm(now);
				pcm_write_sample = std::max({pcm_write_sample, pcm.generated, pcm_due(now)});
				chip.defer_write((addr & 7) >> 1, u8(data), pcm_write_sample);
			} else {
				flush_pcm(now);
				chip.write((addr & 7) >> 1, u8(data));
			}
		} else if (addr == 0xc50000 || addr == 0xc70000) {
			flush_pcm(cycles());
			(BIT(addr, 17) ? pcm2 : pcm1).set_bank(data);
		} else if (addr >= 0xd00000 && addr < 0xd00008) {
			flush_fm(cycles());
			const auto port = (addr - 0xd00000) >> 1;
			if (fm_deferred) write_deferred_fm(port, u8(data));
			else ym.write(port, u8(data));
		}
	}

	void update()
	{
		const uint64_t now = cycles();
		flush_fm(now);
		if (fm_deferred) drain_deferred_fm();
		flush_pcm(now);
		const uint64_t end = now * SOUND_RATE / SOUND_CPU_CLOCK;
		while (output_samples < end) {
			++output_samples;
			const auto &f = fm.at(fm_output.advance());
			const auto &p = pcm.at(pcm_output.advance());
			for (unsigned ch = 0; ch < 2; ++ch) {
				int value = int((0.30f * f[ch] + 0.50f * p[ch]) * 32768.0f);
				value = std::clamp(value, -32768, 32767);
				m.m_sound_peak = std::max(m.m_sound_peak, std::abs(value));
				m.m_audio_out.push_back(int16_t(value));
			}
		}
	}

	void ymfm_set_timer(uint32_t timer, int32_t clocks) override
	{
		fm_timers[timer] = clocks < 0 ? NEVER : fm_clock + uint32_t(clocks);
	}
	void ymfm_set_busy_end(uint32_t clocks) override { busy_end = fm_clock + clocks; }
	bool ymfm_is_busy() override { return fm_clock < busy_end; }

	bool at_frame_boundary() const
	{
		return pcm1.at_frame_boundary() && pcm2.at_frame_boundary() &&
			(!fm_deferred || fm_deferred->events.empty());
	}

	template<class IO> void checkpoint_state(IO &io)
	{
		io.pod(ram); io.pod(uart_command); io.pod(uart_errors); io.pod(rx_data);
		io.pod(uart_needs_mode); io.pod(rx_ready); io.pod(fm_clock);
		io.pod(busy_end); io.pod(output_samples); io.pod(pcm_write_sample);
		io.pod(fm_output.index); io.pod(fm_output.remainder);
		io.pod(pcm_output.index); io.pod(pcm_output.remainder);
		for (auto &timer : fm_timers) io.pod(timer);
		bool deferred = bool(fm_deferred), pcm_deferred = defer_pcm;
		io.pod(deferred); io.pod(pcm_deferred);
		if (!io.check(deferred == bool(fm_deferred) && pcm_deferred == defer_pcm)) return;
		pcm1.checkpoint_state(io);
		pcm2.checkpoint_state(io);
		const auto chip_state = [&](ymfm::ym3438 &chip) {
			std::vector<uint8_t> bytes;
			ymfm::ymfm_saved_state writer(bytes, true);
			chip.r131_snapshot(writer, true);
			const size_t size = bytes.size();
			io.vec(bytes);
			if constexpr (IO::loading) {
				if (!io.check(bytes.size() == size)) return;
				ymfm::ymfm_saved_state reader(bytes, false);
				chip.r131_snapshot(reader, true);
			}
		};
		chip_state(ym);
		if (fm_deferred) {
			io.pod(fm_deferred->address);
			chip_state(fm_deferred->chip);
		}
		for (auto *mix : {&fm, &pcm}) {
			io.pod(mix->generated); io.pod(mix->consumed);
			io.bytes(mix->latest.data(), sizeof(stereo));
			uint32_t pending = mix->queue.size();
			io.pod(pending);
			if (!io.check(pending <= 8192 && mix->generated >= mix->consumed &&
				mix->generated - mix->consumed == pending)) return;
			if constexpr (IO::loading) mix->queue.resize(pending);
			for (auto &sample : mix->queue) io.bytes(sample.data(), sizeof(stereo));
		}
	}

private:
	void map_ram()
	{
		for (unsigned offset = 0; offset < sizeof ram; offset += page_bytes) {
			const auto index = (0xf00000 + offset) >> page_shift;
			direct->read[index] = direct->write[index] = ram.data() + offset / 2;
		}
	}

	void build_memory_pages()
	{
		direct = std::make_unique<direct_pages>();
		// Decode ROM in big-endian order once so opcode and data reads can
		// use the same aligned native word load as RAM.
		rom_words.resize(rom.size() / 2);
		for (size_t i = 0; i < rom_words.size(); ++i)
			rom_words[i] = (u16(rom[2 * i]) << 8) | rom[2 * i + 1];

		unsigned rom_pages = 0;
		for (unsigned addr = 0; addr < 0xc20000; addr += page_bytes) {
			const unsigned offset = addr >= 0x080000 && addr < 0x0a0000 ? addr - 0x060000 : addr;
			if (offset + page_bytes > rom_words.size() * 2) continue;
			direct->read[addr >> page_shift] = rom_words.data() + offset / 2;
			++rom_pages;
		}
		map_ram();
		std::fprintf(stderr, "R56 page map: %u ROM pages, %zu RAM pages\n", rom_pages, sizeof ram / page_bytes);
	}

	// Advance floor(output_samples * Clock / Denominator) exactly.
	// Both board ratios lie between one and two source samples per output.
	template<u32 Clock, u32 Denominator>
	struct output_phase {
		static_assert(Clock >= Denominator && Clock < 2 * Denominator);
		uint64_t index = 0;
		u32 remainder = 0;

		uint64_t advance()
		{
			++index;
			remainder += Clock - Denominator;
			if (remainder >= Denominator) {
				remainder -= Denominator;
				++index;
			}
			return index;
		}
	};

	using stereo = std::array<float, 2>;
	struct samples_pending {
		std::deque<stereo> queue;
		stereo latest{};
		uint64_t generated = 0, consumed = 0;

		const stereo &at(uint64_t index)
		{
			while (consumed < index && !queue.empty()) {
				latest = queue.front();
				queue.pop_front();
				++consumed;
			}
			return latest;
		}
	};

	uint64_t cycles() const { return m.snd_cycles(); }
	u32 sample_size() const { return u32(m.m_roms.regions[romset::SAMPLES].size() / 2); }
	const u8 *samples(unsigned chip) const
	{
		const auto &data = m.m_roms.regions[romset::SAMPLES];
		return data.empty() ? nullptr : data.data() + chip * sample_size();
	}

	void generate_fm(uint64_t clock)
	{
		ymfm::ym3438::output_data data[64];
		const uint64_t due = clock / FM_DIVISOR;
		while (fm.generated < due) {
			const unsigned count = unsigned(std::min<uint64_t>(std::size(data), due - fm.generated));
			ym.generate(data, count);
			for (unsigned i = 0; i < count; ++i)
				fm.queue.push_back({data[i].data[0] / 32768.0f, data[i].data[1] / 32768.0f});
			fm.generated += count;
		}
	}

	void flush_fm(uint64_t now)
	{
		const uint64_t target = now * FM_CLOCK / SOUND_CPU_CLOCK;
		for (;;) {
			const unsigned timer = fm_timers[1] < fm_timers[0];
			const uint64_t next = fm_timers[timer];
			if (next > target) break;
			if (!fm_deferred) generate_fm(next);
			fm_clock = next;
			fm_timers[timer] = NEVER;
			m_engine->engine_timer_expired(timer);
			if (fm_deferred) queue_fm(uint16_t(0x200 + timer), 0);
		}
		if (!fm_deferred) generate_fm(target);
		fm_clock = target;
	}

	struct deferred_fm {
		// These callbacks intentionally have no external effects. The
		// eager YM shadow owns guest timer, IRQ and busy scheduling.
		ymfm::ymfm_interface audio_interface;
		ymfm::ym3438 chip{audio_interface};
		std::vector<ymfm::ym3438::timed_event> events;
		uint16_t address = 0;
	};

	void write_deferred_fm(unsigned port, u8 data)
	{
		auto &pending = *fm_deferred;
		if (!(port & 1)) {
			pending.address = ((port & 2) << 7) | data;
			return;
		}
		if ((pending.address >> 8) != (port >> 1)) return;
		// Only these registers influence eager status and timer periods.
		if (pending.address >= 0x24 && pending.address <= 0x27) {
			ym.set_timer_sample_count(std::max(fm.generated, fm_clock / FM_DIVISOR));
			ym.write_address(uint8_t(pending.address));
			ym.write_data(data);
		} else {
			ymfm_set_busy_end(32 * (FM_DIVISOR / 24));
		}
		queue_fm(pending.address, data);
	}

	void queue_fm(uint16_t address, u8 data)
	{
		auto &events = fm_deferred->events;
		if (events.size() == 512) drain_deferred_fm();
		uint64_t sample = std::max(fm.generated, fm_clock / FM_DIVISOR);
		if (!events.empty()) sample = std::max(sample, events.back().sample);
		events.push_back({sample, address, data});
	}

	void drain_deferred_fm()
	{
		ymfm::ym3438::output_data data[1024];
		auto &events = fm_deferred->events;
		uint64_t due = std::max(fm.generated, fm_clock / FM_DIVISOR);
		if (!events.empty()) due = std::max(due, events.back().sample);
		size_t cursor = 0;
		do {
			const auto count = unsigned(std::min<uint64_t>(std::size(data), due - fm.generated));
			const size_t first = cursor;
			while (cursor < events.size() && events[cursor].sample <= fm.generated + count) ++cursor;
			fm_deferred->chip.generate_timed(data, count, fm.generated,
				std::span(events).subspan(first, cursor - first));
			for (unsigned i = 0; i < count; ++i)
				fm.queue.push_back({data[i].data[0] / 32768.0f, data[i].data[1] / 32768.0f});
			fm.generated += count;
		} while (fm.generated < due);
		events.clear();
	}

	void flush_pcm(uint64_t now)
	{
		if (defer_pcm) {
			flush_deferred_pcm(std::max({pcm_write_sample, pcm.generated, pcm_due(now)}));
			return;
		}
		float left1[64], right1[64], left2[64], right2[64];
		const uint64_t due = pcm_due(now);
		while (pcm.generated < due) {
			const int count = int(std::min<uint64_t>(std::size(left1), due - pcm.generated));
			pcm1.generate(left1, right1, count);
			pcm2.generate(left2, right2, count);
			for (int i = 0; i < count; ++i) pcm.queue.push_back({left1[i] + left2[i], right1[i] + right2[i]});
			pcm.generated += count;
		}
	}

	static uint64_t pcm_due(uint64_t now)
	{
		return now * PCM_CLOCK / (SOUND_CPU_CLOCK * uint64_t(PCM_DIVISOR));
	}

	void flush_deferred_pcm(uint64_t due)
	{
		// Bank writes call this before changing the shared ROM window.
		float left1[1024], right1[1024], left2[1024], right2[1024];
		do {
			const int count = int(std::min<uint64_t>(std::size(left1), due - pcm.generated));
			pcm1.generate_deferred(left1, right1, count, pcm.generated);
			pcm2.generate_deferred(left2, right2, count, pcm.generated);
			for (int i = 0; i < count; ++i) pcm.queue.push_back({left1[i] + left2[i], right1[i] + right2[i]});
			pcm.generated += count;
		} while (pcm.generated < due);
	}

	bool defer_pcm = std::getenv("DAYTONA_R84_DEFER_PCM") != nullptr;
	uint64_t pcm_write_sample = 0;
	model2a &m;
	const std::vector<u8> &rom;
	std::array<u16, 0x8000> ram{};
	std::unique_ptr<direct_pages> direct;
	std::vector<u16> rom_words;
	u8 uart_command = 0, uart_errors = 0, rx_data = 0;
	bool uart_needs_mode = true, rx_ready = false;
	snd::MultiPcm pcm1, pcm2;
	std::array<uint64_t, 2> fm_timers{NEVER, NEVER};
	uint64_t fm_clock = 0, busy_end = 0, output_samples = 0;
	ymfm::ym3438 ym{*this};
	std::unique_ptr<deferred_fm> fm_deferred;
	samples_pending fm, pcm;
	output_phase<FM_CLOCK, SOUND_RATE * FM_DIVISOR> fm_output;
	output_phase<PCM_CLOCK, SOUND_RATE * PCM_DIVISOR> pcm_output;
};
