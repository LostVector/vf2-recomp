#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>

class daytona_panel_steering {
    static constexpr int center=0x80;
    static constexpr int limits[3]={center,160,224};
    const int ramp=[] {
        const char *setting=std::getenv("DAYTONA_PANEL_STEER");
        return setting?std::clamp(std::atoi(setting),0,24):-1;
    }();
    int choice=0, held=0, repeat=0, previous_menu=0;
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
    // 0 = driving, 1 = circuit, 2 = transmission.
    int apply(int value,int direction,int menu){
        if(!ramp)return legacy(value,direction);
        if(menu!=previous_menu){
            choice=held=repeat=0;
            wheel=output=0.0f;
            previous_menu=menu;
        }
        if(menu){
            if(!direction){
                held=0;
                repeat=0;
            }else if(direction!=held||--repeat<=0){
                choice=std::clamp(choice+direction,0,menu==1?2:1);
                repeat=direction==held?12:24;
                held=direction;
            }
            // The guest selects by absolute wheel position. Keep the virtual
            // wheel at the chosen item until the guest confirms the course.
            return limits[menu==2?choice*2:choice];
        }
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
