#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include "../../tools/acm/acm-bootstatus-font.h"

class acm_pause_screen {
public:
    enum class action { none, resume, save, load, reset, exit };
    enum button { up=1, down=2, left=4, right=8, ok=16, back=32, opener=64 };
    static constexpr unsigned width=320, height=240;
    std::array<bool,2> slots{};
    action mode=action::none;
    unsigned selected=0, slot=0;
    std::string_view message;
    bool confirming() const {return confirm;}

    action update(unsigned input) {
        const unsigned press=neutral ? input&~previous : 0;
        previous=input;
        if(!input) neutral=true;
        if(press&back){
            if(confirm){confirm=false; message={};}
            else if(mode!=action::none){mode=action::none; message={};}
            else return action::resume;
        }else if(confirm){
            if(press&ok){confirm=false; return mode;}
        }else if(mode==action::save||mode==action::load){
            if(press&(left|right)) {slot=(press&right)!=0; message={};}
            if(press&ok){
                if(mode==action::load&&!slots[slot]) message="THIS SLOT IS EMPTY";
                else if(mode==action::save&&!slots[slot]) return mode;
                else confirm=true;
            }
        }else{
            if(press&up) selected=(selected+4)%5;
            if(press&down) selected=(selected+1)%5;
            if(press&ok){
                message={};
                mode=std::array{action::resume,action::save,action::load,action::reset,action::exit}[selected];
                if(mode==action::resume) return mode;
                if(mode==action::reset||mode==action::exit) confirm=true;
            }
        }
        return action::none;
    }

    void draw(std::array<uint32_t,width*height> &pixels, std::string_view title) const {
        constexpr uint32_t ink=0xfff6eddd, accent=0xfff3ba72, panel=0xff21363b;
        auto box=[&](unsigned x,unsigned y,unsigned w,unsigned h,uint32_t color){
            for(unsigned row=y;row<y+h;++row)
                for(unsigned col=x;col<x+w;++col) pixels[row*width+col]=color;
        };
        auto text=[&](unsigned x,unsigned y,std::string_view label,unsigned scale,uint32_t color){
            for(unsigned char c:label){
                if(x+8*scale>width||y+8*scale>height) break;
                for(unsigned row=0;row<8;++row)
                    for(unsigned col=0;col<8;++col)
                        if(bootstatus_font8x8[c<128?c:'?'][row]&(1<<col))
                            box(x+col*scale,y+row*scale,scale,scale,color);
                x+=8*scale;
            }
        };
        pixels.fill(0xff102125);
        box(0,0,width,4,accent);
        text(16,16,title,1,accent);
        text(16,32,"PAUSED",2,ink);
        if(confirm){
            box(16,68,288,100,panel);
            text(28,84,mode==action::save?"REPLACE THIS SAVE?":mode==action::load?"LOAD THIS SAVE?":
                mode==action::reset?"RESTART THE GAME?":"RETURN TO THE MENU?",1,ink);
            text(28,130,"A CONFIRM / B CANCEL",1,accent);
        }else if(mode==action::save||mode==action::load){
            text(16,65,mode==action::save?"SAVE TO SLOT":"LOAD A SLOT",1,ink);
            for(unsigned i=0;i<2;++i){
                const unsigned x=16+i*148;
                box(x,90,137,77,slot==i?accent:panel);
                const uint32_t color=slot==i?0xff102125:ink;
                text(x+12,104,i?"SLOT 2":"SLOT 1",1,color);
                text(x+12,130,slots[i]?"SAVED":"EMPTY",1,color);
            }
        }else{
            constexpr std::string_view labels[]={"CONTINUE","SAVE GAME","LOAD GAME","RESTART","RETURN TO MENU"};
            for(unsigned i=0;i<5;++i){
                box(16,61+i*27,288,22,i==selected?accent:panel);
                text(27,68+i*27,labels[i],1,i==selected?0xff102125:ink);
            }
        }
        text(16,201,message,1,accent);
        text(16,222,"STICK SELECT   A OK   B BACK",1,ink);
    }
private:
    unsigned previous=0;
    bool neutral=false, confirm=false;
};
