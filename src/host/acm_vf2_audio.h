// VF2's detached SCSP worker and ALSA refill policy. Included by acm_main.cpp.
#pragma once

class audio {
    snd_pcm_t *pcm=nullptr;
    // The frame loop must not wait on the device. A writer thread drains a
    // bounded queue; write() only enqueues. With the synchronous write, a
    // backed-up period added ~2.9 ms to the present-grid p95
    // (build/acm/pgo-audio2).
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::vector<int16_t>> queue;
    std::thread writer;
    bool quit=false;
    // Detached mode: the sound worker owns the device and writes to it itself,
    // on its own core. A separate writer thread here lived on the render cores,
    // where a heavy combat frame starved it into dropped blocks.
    bool direct=false;
    unsigned long dropped=0,played=0,enqueued=0;
    uint64_t played_samples=0;
    mutable long last_pcm_delay=-1;
    mutable acm_audio_telemetry::clock::time_point pcm_delay_at{};

    int recover(snd_pcm_sframes_t code, unsigned queued)
    {
        if(code!=-EPIPE&&code!=-ESTRPIPE)return snd_pcm_recover(pcm,code,1);
        using clock=acm_audio_telemetry::clock;
        const auto start=clock::now();
        const auto frame=acm_audio_telemetry::current_frame();
        const int result=snd_pcm_recover(pcm,code,1);
        acm_audio_telemetry::record(start,clock::now(),frame,int(code),queued,
                                    last_pcm_delay,pcm_delay_at,result);
        return result;
    }
    void drain(){
        for(;;){
            std::vector<int16_t> block;
            unsigned queued=0;
            {
                std::unique_lock<std::mutex> held(lock);
                wake.wait(held,[&]{return quit||!queue.empty();});
                if(quit)return;
                queued=queue.size();
                block=std::move(queue.front());queue.pop_front();
            }
            size_t at=0,frames=block.size()/2;
            while(at<frames){
                snd_pcm_sframes_t n=snd_pcm_writei(pcm,block.data()+at*2,frames-at);
                if(n<0){
                    if(n==-EPIPE)++underruns;
                    if(recover(n,queued)<0){++errors;std::fprintf(stderr,"ALSA stopped: %s\n",snd_strerror(n));return;}
                    continue;
                }
                if(!n)break;at+=size_t(n);
            }
            ++played;played_samples+=at;submitted+=at;
        }
    }
public:
    // The device's own view, for the detached sound board's report.
    uint64_t submitted=0,underruns=0,errors=0;
    bool pause_output(){return !pcm||snd_pcm_drop(pcm)>=0;}
    bool resume_output(){return !pcm||snd_pcm_prepare(pcm)>=0;}
    ~audio(){
        {std::lock_guard<std::mutex> held(lock);quit=true;}
        wake.notify_all();
        if(writer.joinable())writer.join();
        if(pcm)snd_pcm_close(pcm);
        std::fprintf(stderr,"Audio: %lu blocks enqueued, %lu to the device (%llu samples), %lu dropped\n",
            enqueued,played,(unsigned long long)played_samples,dropped);
    }
    bool open(){
        // Stock mode: the stock boot scripts and the menu own the mixer. Never
        // change volume or routing when the stock menu launched us.
        if(!std::getenv("VF2_STOCK_HOST")){
        // Match the stock gameapp's analog-codec initialization. Preserve a
        // nonzero setting; the RAM kernel commonly starts with this muted.
        snd_ctl_t *ctl=nullptr;
        if(snd_ctl_open(&ctl,"default",0)>=0){
            snd_ctl_elem_id_t *id;snd_ctl_elem_info_t *info;snd_ctl_elem_value_t *value;
            snd_ctl_elem_id_alloca(&id);snd_ctl_elem_info_alloca(&info);snd_ctl_elem_value_alloca(&value);
            snd_ctl_elem_id_set_interface(id,SND_CTL_ELEM_IFACE_MIXER);snd_ctl_elem_id_set_name(id,"Lineout volume control");
            snd_ctl_elem_info_set_id(info,id);snd_ctl_elem_value_set_id(value,id);
            if(!std::getenv("ACM_STICK_CONTROLS")&&snd_ctl_elem_info(ctl,info)>=0&&snd_ctl_elem_info_get_type(info)==SND_CTL_ELEM_TYPE_INTEGER&&snd_ctl_elem_read(ctl,value)>=0){
                // The RAM kernel starts with this muted (or low), and the stock
                // gameapp that normally sets it is not running here. Raise it
                // to the top of the range (VF2_LINEOUT overrides) instead of
                // only lifting a hard mute, so output is not left quiet.
                const long lo=snd_ctl_elem_info_get_min(info),hi=snd_ctl_elem_info_get_max(info);
                long target=hi;
                if(const char *p=std::getenv("VF2_LINEOUT"))target=std::atol(p);
                target=std::clamp(target,lo,hi);
                unsigned count=snd_ctl_elem_info_get_count(info);
                bool raise=false;
                for(unsigned i=0;i<count;i++)raise|=snd_ctl_elem_value_get_integer(value,i)<target;
                if(raise){
                    for(unsigned i=0;i<count;i++)snd_ctl_elem_value_set_integer(value,i,target);
                    snd_ctl_elem_write(ctl,value);
                    std::fprintf(stderr,"ALSA lineout %ld of %ld..%ld\n",target,lo,hi);
                }
            }
            // The diagnostic kernel defaults to the headset route with the
            // speaker disabled. Select the cabinet's built-in speaker.
            struct route {const char *name;snd_ctl_elem_type_t type;unsigned setting;};
            for(auto r:{route{"Speaker Function",SND_CTL_ELEM_TYPE_ENUMERATED,1},route{"Audio speaker out",SND_CTL_ELEM_TYPE_BOOLEAN,1}}){
                snd_ctl_elem_id_set_name(id,r.name);snd_ctl_elem_info_set_id(info,id);snd_ctl_elem_value_set_id(value,id);
                if(snd_ctl_elem_info(ctl,info)<0||snd_ctl_elem_info_get_type(info)!=r.type||snd_ctl_elem_read(ctl,value)<0)continue;
                if(r.type==SND_CTL_ELEM_TYPE_ENUMERATED){
                    if(r.setting>=snd_ctl_elem_info_get_items(info))continue;
                    snd_ctl_elem_info_set_item(info,r.setting);
                    if(snd_ctl_elem_info(ctl,info)<0||std::strcmp(snd_ctl_elem_info_get_item_name(info),"spk"))continue;
                    snd_ctl_elem_value_set_enumerated(value,0,r.setting);
                }else snd_ctl_elem_value_set_boolean(value,0,r.setting);
                if(snd_ctl_elem_write(ctl,value)<0)std::fprintf(stderr,"ALSA route failed: %s\n",r.name);
            }
            snd_ctl_close(ctl);
        }
        }
        const char *name=getenv("VF2_PCM");if(!name)name="default";
        int e=snd_pcm_open(&pcm,name,SND_PCM_STREAM_PLAYBACK,0);
        unsigned buffer_us=100000;
#ifndef MODEL2_ORIGINAL
        if(direct) {
            if(const char *ms=std::getenv("VF2_SOUND_BUFFER_MS"))
                buffer_us=1000u*std::clamp(std::atoi(ms),80,220);
        }
#endif
        if(e>=0)e=snd_pcm_set_params(pcm,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,2,44100,1,buffer_us);
        if(e<0){std::fprintf(stderr,"ALSA: %s\n",snd_strerror(e));if(pcm)snd_pcm_close(pcm);pcm=nullptr;return false;}
        restore_stock_pcm_gain();
        snd_pcm_hw_params_t *hp=nullptr;snd_pcm_hw_params_malloc(&hp);
        if(hp&&snd_pcm_hw_params_current(pcm,hp)>=0){
            unsigned rate=0,periods=0;
            snd_pcm_uframes_t period=0,buffer=0;
            snd_pcm_hw_params_get_rate(hp,&rate,0);
            snd_pcm_hw_params_get_period_size(hp,&period,0);
            snd_pcm_hw_params_get_buffer_size(hp,&buffer);
            snd_pcm_hw_params_get_periods(hp,&periods,0);
            std::fprintf(stderr,"Audio: %u Hz, period %u frames, buffer %u frames, %u periods\n",
                rate,period,buffer,periods);
        }
        snd_pcm_hw_params_free(hp);
        if(!direct)writer=std::thread([this]{drain();});
        return true;
    }
    void set_direct(bool d){direct=d;}

#ifndef MODEL2_ORIGINAL
    // Keep a PCM reserve so a late video frame cannot starve ALSA
    // while the board synthesizes the next block at the native sample rate.
    std::chrono::microseconds time_until_refill()
    {
        snd_pcm_sframes_t delay=0;
        if(snd_pcm_delay(pcm,&delay)<0)return {};
        last_pcm_delay=delay;
        pcm_delay_at=acm_audio_telemetry::clock::now();
        static const snd_pcm_sframes_t reserve=[] {
            const char *value=std::getenv("VF2_SOUND_RESERVE_MS");
            const int ms=value?std::clamp(std::atoi(value),30,120):40;
            return snd_pcm_sframes_t(ms*441/10);
        }();
        if(delay<=reserve)return {};
        return std::chrono::microseconds((delay-reserve)*1000000ll/44100);
    }
#endif
    // A synchronous write from the caller's thread: in detached mode that is
    // the sound worker, which owns the core the device is serviced on.
    void write_direct(const std::vector<int16_t> &block,unsigned queued)
    {
        if(!pcm||block.empty())return;
        size_t at=0,frames=block.size()/2;
        while(at<frames){
            snd_pcm_sframes_t n=snd_pcm_writei(pcm,block.data()+at*2,frames-at);
            if(n<0){
                if(n==-EPIPE)++underruns;
                if(recover(n,queued)<0){++errors;std::fprintf(stderr,"ALSA stopped: %s\n",snd_strerror(n));return;}
                continue;
            }
            if(!n)break;at+=size_t(n);
        }
        ++played;++enqueued;played_samples+=at;submitted+=at;
    }
    void write(const std::vector<int16_t> &data){
        if(!pcm||data.empty())return;
        std::lock_guard<std::mutex> held(lock);
        // ~8 frames of slack. If the device falls further behind, drop the
        // oldest block rather than let the backlog grow without bound.
        if(queue.size()>=8){queue.pop_front();++dropped;}
        queue.push_back(data);++enqueued;
        wake.notify_one();
    }
};

class detached_sound {
public:
    struct observation {
        uint64_t generated, submitted, underruns, errors, midi_bytes, queued;
        int64_t simulation_ns, write_ns;
    };

    detached_sound(romset::result roms, bool audible, bool trace, uint64_t frames)
        : machine(std::move(roms), false), audible(audible), trace(trace)
    {
        machine.set_sound(true);
        machine.set_sound_only(true);
        machine.set_byte_link(true);
        machine.set_draw_3d(false);
        if (std::getenv("VF2_SOUND_SCSP_STARVE")) machine.set_starve_scsp(true);
        machine.reset();
        cycles_at_start = machine.sound_68k_cycles();
        // Cost probe: which 68000 PCs the driver spends its frames on. A tight
        // poll loop here is the only lever left on a 12.8 ms/tick interpreter.
        if (std::getenv("VF2_68K_PCS")) {
            pc_hits.assign(65536, 0);
            machine.on_68k_instruction = [this](u32 pc) { ++pc_hits[pc & 0xffff]; ++pc_total; };
        }
        if (trace) records.reserve(frames);
    }

    ~detached_sound() { finish(false); }

    model2a &sound_board() { return machine; }

    bool start()
    {
        if (audible) {
            speaker.set_direct(true);
            if (!speaker.open()) return false;
        }
        worker = std::thread([this] {
            // The board is a whole-core job (synth 14.2 ms of a 17.4 ms tick).
            // Give it a core of its own when asked, so render threads cannot
            // preempt it into an underrun, and optionally a real-time priority.
            if (const char *cpu = std::getenv("VF2_SOUND_CPU")) {
                cpu_set_t set;
                CPU_ZERO(&set);
                CPU_SET(std::atoi(cpu), &set);
                if (sched_setaffinity(0, sizeof(set), &set)) std::perror("sound CPU affinity");
            }
            if (const char *prio = std::getenv("VF2_SOUND_PRIO")) {
                sched_param param{};
                param.sched_priority = std::atoi(prio);
                if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &param)) std::perror("sound priority");
            }
            process();
        });
        return true;
    }

    bool submit(const std::vector<model2a::timed_midi_byte> &events)
    {
        {
            std::unique_lock lock(mutex);
            if (pcm_proof) room.wait(lock, [&] { return failed || closing || queue.size() < maximum_queue; });
            if (failed || closing) return false;
            // A playable run must not end because the worker fell behind for a
            // moment. The queue is bounded; on a stall drop the oldest tick
            // (its audio is already late) and keep going, the way the ALSA
            // writer drops a block instead of stopping the device.
            if (queue.size() >= maximum_queue) {
                queue.pop_front();
                ++rejected;
            }
            queue.push_back({events, queue.size()});
        }
        ready.notify_one();
        return true;
    }

    bool pause() {
        std::unique_lock lock(mutex);
        pause_requested=true;
        ready.notify_all();
        if(!ready.wait_for(lock,std::chrono::seconds(2),[&]{return parked||failed;})||failed){
            pause_requested=false;
            ready.notify_all();
            return false;
        }
        if(speaker.pause_output())return true;
        pause_requested=false;
        ready.notify_all();
        return false;
    }

    bool resume() {
        std::lock_guard lock(mutex);
        const bool ok=speaker.resume_output();
        pause_requested=false;
        ready.notify_all();
        return ok;
    }

    bool finish(bool drain)
    {
        {
            std::lock_guard lock(mutex);
            closing = true;
            if (!drain) queue.clear();
        }
        ready.notify_one();
        if (worker.joinable()) worker.join();
        return !failed;
    }

    void report() const
    {
        std::fprintf(stderr, "Detached sound: %llu ticks, %llu MIDI bytes, %llu generated frames, %llu submitted frames, %llu underruns, %llu errors, %llu dropped ticks\n",
            (unsigned long long)processed, (unsigned long long)midi_bytes, (unsigned long long)generated,
            (unsigned long long)speaker.submitted, (unsigned long long)speaker.underruns,
            (unsigned long long)speaker.errors, (unsigned long long)rejected);
#ifndef MODEL2_ORIGINAL
        if (run_ahead) std::fprintf(stderr, "Detached sound refill: %llu extra ticks\n",
            (unsigned long long)refill_ticks);
#endif
        if(pcm_proof)std::fprintf(stderr,"Detached PCM proof: %016llx, %llu frames, %llu ticks\n",
            (unsigned long long)pcm_hash,(unsigned long long)generated,(unsigned long long)processed);
        if (records.empty()) return;
        int64_t synth_total = 0, write_total = 0, synth_max = 0, write_max = 0;
        size_t queue_max = 0;
        for (const observation &r : records) {
            synth_total += r.simulation_ns; write_total += r.write_ns;
            synth_max = std::max(synth_max, r.simulation_ns);
            write_max = std::max(write_max, r.write_ns);
            queue_max = std::max(queue_max, size_t(r.queued));
        }
        const double n = double(records.size());
        std::fprintf(stderr, "Detached sound worker: synth %.3f ms/tick (max %.3f), write %.3f ms/tick (max %.3f), queue max %zu of 16\n",
            synth_total / n / 1e6, synth_max / 1e6, write_total / n / 1e6, write_max / 1e6, queue_max);
        if (machine.sound_scsp_updates())
            std::fprintf(stderr, "Detached board: 68000 %.3f ms/tick, SCSP+convert %.3f ms/tick (%llu updates)\n",
                double(machine.sound_68k_ns()) / n / 1e6, double(machine.sound_scsp_ns()) / n / 1e6,
                (unsigned long long)machine.sound_scsp_updates());
        else
            std::fprintf(stderr, "Detached board: no sound-profile counters (run with --sound-profile)\n");
        if (!pc_hits.empty() && pc_total) {
            std::vector<uint32_t> order(65536);
            for (uint32_t i = 0; i < 65536; ++i) order[i] = i;
            std::partial_sort(order.begin(), order.begin() + 8, order.end(),
                [&](uint32_t a, uint32_t b) { return pc_hits[a] > pc_hits[b]; });
            std::fprintf(stderr, "68000 PCs: %llu instructions; top: ", (unsigned long long)pc_total);
            for (int k = 0; k < 8; ++k)
                std::fprintf(stderr, "%04x %.1f%% ", order[k], 100.0 * double(pc_hits[order[k]]) / double(pc_total));
            std::fprintf(stderr, "\n");
        }
        const uint64_t ran = machine.sound_68k_cycles() - cycles_at_start;
        constexpr double sound_cycles_per_tick = double(model2a::CYCLES_PER_FRAME) * model2a::SOUND_CPU_CLOCK / 25000000;
        std::fprintf(stderr, "Detached board: 68000 %.0f cycles/tick (real time is %.0f), %.1f ns/cycle\n",
            double(ran) / n, sound_cycles_per_tick, double(synth_total) / std::max<uint64_t>(ran, 1));
        if (machine.sound_68k_runs())
            std::fprintf(stderr, "Detached board: 68000 %llu dispatches/tick, %.0f cycles/dispatch\n",
                (unsigned long long)(double(machine.sound_68k_runs()) / n),
                double(ran) / double(std::max<uint64_t>(machine.sound_68k_runs(), 1)));
        if (throttle_mod)
            std::fprintf(stderr, "Detached sound starvation probe: 68000 skipped on %llu of %llu ticks (%zu of every %zu)\n",
                (unsigned long long)starved, (unsigned long long)processed, throttle_skip, throttle_mod);
    }

    std::vector<observation> records;

private:
    struct task {
        std::vector<model2a::timed_midi_byte> events;
        size_t queued;
    };

    void process()
    {
        using clock = std::chrono::steady_clock;
        // Starvation ladder for the headroom probe: "N/M" skips the 68000 on N
        // ticks of every M, while the SCSP keeps producing samples so the ALSA
        // stream stays continuous. "0/4" is the full board.
        if (const char *t = std::getenv("VF2_SOUND_THROTTLE")) {
            unsigned long n = 0, m = 0;
            if (std::sscanf(t, "%lu/%lu", &n, &m) == 2 && m && n <= m) {
                throttle_mod = m;
                throttle_skip = n;
            }
        }
        for (;;) {
            task next{};
            bool refill = false;
            unsigned queued=0;
            {
                std::unique_lock lock(mutex);
                const auto has_work = [&] { return failed || closing || pause_requested || !queue.empty(); };
#ifndef MODEL2_ORIGINAL
                if (run_ahead && speaker.submitted && !speaker.errors && !has_work()) {
                    lock.unlock();
                    const auto wait = speaker.time_until_refill();
                    lock.lock();
                    refill = !ready.wait_for(lock, wait, has_work);
                }
#endif
                if (!refill) {
                    ready.wait(lock, has_work);
                    if(!closing&&!failed&&pause_requested&&queue.empty()){
                        parked=true;
                        ready.notify_all();
                        ready.wait(lock,[&]{return closing||failed||!pause_requested;});
                        parked=false;
                        continue;
                    }
                    if (failed || queue.empty()) return;
                    queued=queue.size();
                    next = std::move(queue.front());
                    queue.pop_front();
                }
            }
            if (pcm_proof) room.notify_one();
            const bool starve = throttle_mod && (processed % throttle_mod) < throttle_skip;
            if (starve) ++starved;
            machine.set_throttle_68k(starve);
            const auto begin = clock::now();
            if (!machine.run_sound_frame(next.events)) {
                std::lock_guard lock(mutex);
                failed = true;
                ready.notify_all();
                if (pcm_proof) room.notify_one();
                std::fprintf(stderr, "Detached sound rejected MIDI at tick %llu\n", (unsigned long long)processed+1);
                return;
            }
            const auto synthesized = clock::now();
            const uint64_t samples = machine.m_audio_out.size()/2;
            if (audible) speaker.write_direct(machine.m_audio_out,queued);
            const auto written = clock::now();
            if(pcm_proof)for(int16_t value:machine.m_audio_out){
                const uint16_t sample=uint16_t(value);
                pcm_hash=(pcm_hash^(sample&0xff))*1099511628211ull;
                pcm_hash=(pcm_hash^(sample>>8))*1099511628211ull;
            }
            machine.m_audio_out.clear();
            ++processed;
            midi_bytes += next.events.size();
            generated += samples;
#ifndef MODEL2_ORIGINAL
            if (refill) ++refill_ticks;
#endif
            if (trace && !refill) {
                const auto ns = [](auto span) { return std::chrono::duration_cast<std::chrono::nanoseconds>(span).count(); };
                records.push_back({samples, speaker.submitted, speaker.underruns, speaker.errors,
                    next.events.size(), next.queued, ns(synthesized-begin), ns(written-synthesized)});
            }
        }
    }

    static constexpr size_t maximum_queue = 16;
    model2a machine;
    audio speaker;
    bool audible, trace;
    std::mutex mutex;
#ifndef MODEL2_ORIGINAL
    const bool run_ahead = audible && std::getenv("VF2_SOUND_REFILL");
    uint64_t refill_ticks = 0;
#endif
    std::condition_variable ready, room;
    const bool pcm_proof = !audible && std::getenv("VF2_SOUND_PCM_HASH");
    uint64_t pcm_hash = 14695981039346656037ull;
    std::deque<task> queue;
    bool failed = false, closing = false, pause_requested=false, parked=false;
    uint64_t processed = 0, midi_bytes = 0, generated = 0, cycles_at_start = 0, pc_total = 0, rejected = 0, starved = 0;
    size_t throttle_skip = 0, throttle_mod = 0;
    std::vector<uint64_t> pc_hits;
    std::thread worker;
};
