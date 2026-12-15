// Replays a quick left-release-right sequence from the Mini's evdev log.
#include "../../src/host/daytona_panel_steering.h"

#include <cassert>
#include <cstdio>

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
}
