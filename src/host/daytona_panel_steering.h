#pragma once

class daytona_panel_steering {
    static constexpr int center=0x80;
    static constexpr int limits[3]={center,160,224};
    const int ramp=[] {
        const char *setting=std::getenv("DAYTONA_PANEL_STEER");
        return setting?std::clamp(std::atoi(setting),0,24):8;
    }();
    int choice=0, held=0, repeat=0;
public:
    int apply(int value,int direction,bool course_select){
        if(!ramp)return legacy(value,direction);
        if(course_select){
            if(!direction){
                held=0;
                repeat=0;
            }else if(direction!=held||--repeat<=0){
                choice=std::clamp(choice+direction,0,2);
                repeat=direction==held?12:24;
                held=direction;
            }
            // The guest selects by absolute wheel position. Keep the virtual
            // wheel at the chosen item until the guest confirms the course.
            return limits[choice];
        }
        choice=held=repeat=0;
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
