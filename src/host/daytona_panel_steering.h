#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <span>

class daytona_panel_steering {
    static constexpr int center=0x80;
    static constexpr int limits[3]={center,160,224};
    const int ramp=[] {
        const char *setting=std::getenv("DAYTONA_PANEL_STEER");
        return setting?std::clamp(std::atoi(setting),0,24):-1;
    }();
    static constexpr int release_ticks=4;
    static constexpr int initial_repeat=48;
    static constexpr int next_repeat=24;
    static constexpr int reversal_ticks=3;
    int choice=0, held=0, repeat=0, centered=0, opposite=0, previous_menu=0;
    float wheel=0.0f, output=0.0f;

    int digital_race(int direction){
        // Saturn's 20 Hz steering moves 1/7 of the remaining distance per
        // tick, then applies a 5-unit dead zone, 75-unit limit, and half-step
        // output filter. These coefficients preserve those rates at 60 Hz.
        constexpr float wheel_ease=0.05008575f;  // 1 - cbrt(6/7)
        constexpr float output_ease=0.20629947f; // 1 - cbrt(1/2)
        if(!direction||wheel*direction<0.0f)wheel=0.0f;
        wheel+=(112.0f*direction-wheel)*wheel_ease;
        const float magnitude=std::clamp(std::abs(wheel)-5.0f,0.0f,75.0f);
        const float target=std::copysign(magnitude*(96.0f/75.0f),wheel);
        output+=(target-output)*output_ease;
        return center+int(std::lround(output));
    }
public:
    // Mirror the Rev A guest scheduler's active task chain. The selector's
    // two callbacks dispatch through ROM tables. Only the handlers that
    // read the steering ADC and write the cursor accept steering input.
    template<class ReadRom>
    static int live_selector(std::span<const uint8_t> workram, unsigned task_count, ReadRom read_rom){
        constexpr uint32_t shell = 0x225464, linked_shell = 0x22549c;
        constexpr uint32_t circuit = 0x2256e0, mission = 0x225c24;
        const auto word=[&](size_t offset){
            return uint32_t(workram[offset]) | uint32_t(workram[offset+1])<<8 |
                   uint32_t(workram[offset+2])<<16 | uint32_t(workram[offset+3])<<24;
        };
        int64_t offset=0x4000;
        for(unsigned i=0;i<task_count;++i){
            if(offset<0 || uint64_t(offset)+0x63>workram.size())break;
            const size_t task=size_t(offset);
            if(word(task)&0x80000000u){
                const uint32_t callback=word(task+0x0c);
                if(callback==shell||callback==linked_shell){
                    const unsigned step=workram[task+0x62];
                    if(step<17){
                        const uint32_t table=callback==shell?0x22558c:0x2255d0;
                        const uint32_t handler=read_rom(table+4*step);
                        if(handler==circuit)return 1;
                        if(handler==mission)return 2;
                    }
                }
            }
            offset+=static_cast<int32_t>(word(task+8));
        }
        return 0;
    }

    struct debounce_state { int choice, held, repeat, centered, opposite; };
    debounce_state debounce() const { return {choice,held,repeat,centered,opposite}; }

    // 0 = driving, 1 = circuit, 2 = transmission.
    int apply(int value,int direction,int menu,bool both=false,unsigned cursor=0){
        if(menu!=previous_menu){
            // The guest can already have a cursor when a selector opens.
            choice=menu?int(std::min(cursor,menu==1?2u:1u)):0;
            repeat=centered=opposite=0;
            held=direction;
            wheel=output=0.0f;
            previous_menu=menu;
        }
        if(menu){
            const int last_choice=menu==1?2:1;
            if(both){
                centered=opposite=0;
            }else if(!direction){
                opposite=0;
                if(centered<release_ticks&&++centered==release_ticks){
                    held=0;
                    repeat=0;
                }
            }else{
                if(!held){
                    choice=std::clamp(choice+direction,0,last_choice);
                    repeat=initial_repeat;
                    held=direction;
                }else if(direction==held){
                    opposite=0;
                    if(repeat&&--repeat==0){
                        choice=std::clamp(choice+direction,0,last_choice);
                        repeat=next_repeat;
                    }
                }else if((centered||opposite)&&++opposite>=reversal_ticks){
                    // A deliberate fast reversal can leave only one neutral
                    // tick. Require a sustained new direction to reject bounce.
                    choice=std::clamp(choice+direction,0,last_choice);
                    repeat=initial_repeat;
                    held=direction;
                    opposite=0;
                }
                centered=0;
            }
            // The guest selects by absolute wheel position. Keep the virtual
            // wheel at the chosen item until the guest confirms the course.
            return limits[menu==2?choice*2:choice];
        }
        if(!ramp)return legacy(value,direction);
        if(ramp<0)return digital_race(direction);
        const int target=center+96*direction;
        const bool reversing=direction&&(value-center)*direction<0;
        const int rate=direction?(reversing?32:ramp):24;
        return value+std::clamp(target-value,-rate,rate);
    }

    static int legacy(int value,int direction){
        return direction?std::clamp(value+direction*10,0x20,0xe0):
            value+std::clamp(center-value,-16,16);
    }
};
