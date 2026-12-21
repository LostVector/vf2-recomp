// Replays a quick left-release-right sequence from the Mini's evdev log.
#include "../../src/host/daytona_panel_steering.h"

#include <cassert>
#include <cstdio>
#include <vector>

int main()
{
    daytona_panel_steering steering;
    int adc=128;
    auto poll=[&](int dir,bool both=false){
        adc=steering.apply(adc,dir,1,both);
        return adc;
    };
    poll(0);
    assert(poll(1)==160);
    for(int i=0;i<4;++i)poll(0);

    // gpio-keys-polled event1, Linux codes 105 (left), 106 (right).
    // The right press lasts 69 ms. At 57.52 Hz it must qualify even
    // though the neutral gap was only 17.996 ms.
    struct sample { double time; int direction; };
    const sample trace[]={{47.460831,-1},{47.584115,0},{47.602116,1},{47.671184,0}};
    int next=0,dir=0;
    for(int i=0;i<17;++i){
        const double tick=trace[0].time+i/57.52;
        while(next<4&&trace[next].time<=tick)dir=trace[next++].direction;
        std::printf("%.6f dir=%d adc=%d\n",tick,dir,poll(dir));
    }
    assert(adc==160);

    // Both directions and a one-frame rebound cannot change the choice.
    assert(poll(-1)==128);
    assert(poll(0,true)==128);
    assert(poll(1)==128);
    assert(poll(0)==128);
    assert(poll(1)==128);
    for(int i=0;i<4;++i)assert(poll(0)==128);
    assert(poll(1)==160);

    // Match the captured guest cursor on entry, then retain the requested
    // position across guest confirmation, a timer reset and five seconds idle.
    daytona_panel_steering entered;
    assert(entered.apply(128,0,1,false,1)==160);
    for(int i=0;i<300;++i)assert(entered.apply(160,0,1,false,0)==160);
    assert(entered.apply(160,0,2,false,1)==224);
    for(int i=0;i<300;++i)assert(entered.apply(224,0,2,false,0)==224);

    daytona_panel_steering tap;
    assert(tap.apply(128,0,1)==128);
    assert(tap.apply(128,1,1)==160);
    for(int i=0;i<300;++i)assert(tap.apply(160,0,1)==160);
    assert(tap.apply(160,0,2)==128);
    assert(tap.apply(128,1,2)==224);
    for(int i=0;i<300;++i)assert(tap.apply(224,0,2)==224);
    // The sound queue index may change without changing the live handler.
    // Follow the scheduler's linked tasks and ignore callbacks in inactive slots.
    std::vector<uint8_t> workram(0x5000);
    auto put=[&](size_t offset,uint32_t word){
        for(unsigned byte=0;byte<4;++byte)
            workram[offset+byte]=uint8_t(word>>(8*byte));
    };
    put(0x4008,0x380);
    put(0x438c,0x225464);
    auto dispatch=[&](uint32_t address){
        if(address==0x22558c+4 || address==0x2255d0+4)return 0x2256e0u;
        if(address==0x22558c+36 || address==0x2255d0+36)return 0x225c24u;
        return 0u;
    };
    workram[0x43e2]=1;
    assert(daytona_panel_steering::live_selector(workram,2,dispatch)==0);
    put(0x4380,0x80000000);
    for(unsigned index=0;index<16;++index){
        workram[0x3002]=uint8_t(index);
        assert(daytona_panel_steering::live_selector(workram,2,dispatch)==1);
    }
    workram[0x43e2]=9;
    assert(daytona_panel_steering::live_selector(workram,2,dispatch)==2);
    put(0x438c,0x22549c);
    assert(daytona_panel_steering::live_selector(workram,2,dispatch)==2);
    workram[0x43e2]=8;
    assert(daytona_panel_steering::live_selector(workram,2,dispatch)==0);
    put(0x4008,0x80000000);
    assert(daytona_panel_steering::live_selector(workram,2,dispatch)==0);

    std::puts("selector cursor entry, course/transmission transition and five-second holds passed");
}
