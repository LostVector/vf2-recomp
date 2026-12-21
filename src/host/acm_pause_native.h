// Cabinet-styled pause screens for acm_pause_screen.
//
// At pause time, reads the cabinet's own menu sprites from its installed
// image directory (ACM_STOCK_IMAGES, default /usr/astro/images) and lays them
// out at the 1280x720 scene positions of the stock System Menu, Save List and
// Load List. No image data lives in this repository. Each sprite is resampled
// once to its on-screen size, then composed on the CPU into a landscape ARGB
// frame. open() loads everything; destruction frees it, so nothing stays
// resident during play. If any required file is missing, open() fails and the
// caller keeps acm_pause_screen::draw.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "acm_pause_screen.h"
#include "../../third_party/stb/stb_image.h"

class acm_pause_native {
public:
    struct sprite { int x=0,y=0,w=0,h=0; std::vector<uint32_t> px; };

    // width/height: the landscape logical frame (for example 800x480).
    // title_id: three-digit menu ID ("050"). lang: stock locale directory 0-3.
    bool open(int width,int height,const char *title_id,int lang){
        W=width; H=height;
        const char *env=std::getenv("ACM_STOCK_IMAGES");
        root=env&&*env?env:"/usr/astro/images";
        const std::string L=root+"/lang/"+std::to_string(lang)+"/";
        bool ok=load(bg,root+"/break_time_bg.png",64,24)&&
            load(frame,root+"/menu_frame_02.png",0,606)&&
            load(menu_title,L+"system_menu_txt.png",377,46)&&
            load(save_title,L+"system_save_list_txt.png",377,49)&&
            load(load_title,L+"system_load_list_txt.png",377,49)&&
            load(help_menu,L+"operation_help_03.png",0,662)&&
            load(help_list,L+"operation_help_04.png",0,662)&&
            load(warning,L+"warning_01.png",180,208)&&
            load(cursor,root+"/load_cursor.png",225,211)&&
            load(card[0],root+"/no_data_bg.png",255,219)&&
            load(card[1],root+"/no_data_bg.png",663,219)&&
            load(card_label[0],root+"/savedata_1.png",276,419)&&
            load(card_label[1],root+"/savedata_2.png",684,419);
        // Rows by acm_pause_screen index (resume, save, load, reset, exit) in
        // the stock order top to bottom: Save, Load, Reset, Main Menu, Back to Game.
        static constexpr int rows[5]={543,167,261,355,449};
        static constexpr const char *names[5]={"system_return_txt","system_save_txt","system_load_txt",
            "system_reset_txt","system_title_txt"};
        static constexpr int label_pos[5][2]={{196,552},{266,177},{266,270},{260,365},{157,458}};
        for(int i=0;i<5&&ok;++i)
            ok=load(button_off[i],root+"/config_btn_off.png",-13,rows[i])&&
                load(button_on[i],root+"/config_btn_on.png",-13,rows[i])&&
                load(label[i],L+names[i]+".png",label_pos[i][0],label_pos[i][1]);
        if(!ok){close(); return false;}
        // The control guide is centred on (886, 376) in ChangeSceneResume.
        int pw=0,ph=0;
        const std::string panel=L+"control_panel_"+title_id+".png";
        if(probe(panel,pw,ph)) load(controls,panel,886-pw/2,376-ph/2);
        // A blank dialog: the warning box with its message band repainted from
        // each row's own background, for Save, Load and Reset confirmations.
        dialog=warning;
        blank_band(dialog,int(80*sy()),int(150*sy()));
        return true;
    }
    void close(){*this=acm_pause_native{};}
    bool ready() const {return !bg.px.empty();}

    // Thumbnails written by the save path (160x120 PNG), shown in the cards.
    void slot_thumbnail(unsigned n,const std::string &png){
        if(n>1)return;
        thumb[n]=sprite{};
        int iw,ih,comp;
        unsigned char *rgba=stbi_load(png.c_str(),&iw,&ih,&comp,4);
        if(!rgba)return;
        // Fill the card's picture area (inside its border, above the label).
        const int lx=(n?663:255)+4,ly=223,lw=354,lh=194;
        const int dx=sx_px(lx),dy=sy_px(ly),dw=sx_px(lx+lw)-dx,dh=sy_px(ly+lh)-dy;
        // Cover the area and crop the overflow, keeping the picture centred.
        const double s=std::max(double(dw)/iw,double(dh)/ih);
        const double cw=dw/s,ch=dh/s,cx=(iw-cw)/2,cy=(ih-ch)/2;
        thumb[n]=resample(rgba,iw,ih,cx,cy,cw,ch,dx,dy,dw,dh);
        stbi_image_free(rgba);
    }

    // Compose the current state of menu into an ARGB frame of W*H pixels,
    // top row first, in the same 0xAARRGGBB layout acm_pause_screen uses.
    void draw(const acm_pause_screen &menu,std::vector<uint32_t> &out) const {
        out.assign(size_t(W)*H,0xff000000u);
        put(out,bg); put(out,frame);
        using A=acm_pause_screen::action;
        const bool list=menu.mode==A::save||menu.mode==A::load;
        if(list){
            put(out,menu.mode==A::save?save_title:load_title);
            for(int i=0;i<2;++i){
                put(out,card[i]);
                if(menu.slots[i]) put(out,thumb[i]);
                put(out,card_label[i]);
            }
            put(out,cursor,sx_px((menu.slot?844:436)-211)-cursor.x,0);
            put(out,help_list);
        }else{
            put(out,menu_title);
            for(int i=0;i<5;++i){
                put(out,unsigned(i)==menu.selected?button_on[i]:button_off[i]);
                put(out,label[i]);
            }
            put(out,controls);
            put(out,help_menu);
        }
        // Stock dims the scene with its fade sprite under any dialog.
        if(menu.confirming()||menu.message=="SAVE FAILED")
            for(uint32_t &p:out)p=0xff000000u|(p>>1&0x7f7f7f);
        if(menu.confirming()){
            if(menu.mode==A::exit) put(out,warning);
            else{
                put(out,dialog);
                const sprite &word=label[menu.mode==A::save?1:menu.mode==A::load?2:3];
                put_centered(out,word,640,208+115);
            }
        }else if(menu.message=="SAVE FAILED"){
            put(out,dialog);
            text(out,"SAVE FAILED",640,208+115,3,0xffff6060u);
        }
    }
    int width() const {return W;}
    int height() const {return H;}

private:
    int W=0,H=0;
    std::string root;
    sprite bg,frame,menu_title,save_title,load_title,help_menu,help_list,warning,dialog,cursor,controls;
    sprite card[2],card_label[2],thumb[2],button_off[5],button_on[5],label[5];

    double sx() const {return W/1280.0;}
    double sy() const {return H/720.0;}
    int sx_px(double x) const {return int(x*sx()+.5);}
    int sy_px(double y) const {return int(y*sy()+.5);}

    static bool probe(const std::string &path,int &w,int &h){
        int comp; return stbi_info(path.c_str(),&w,&h,&comp)!=0;
    }
    // Load a PNG placed at logical (x, y) at its native size.
    bool load(sprite &s,const std::string &path,int x,int y){
        int iw,ih,comp;
        unsigned char *rgba=stbi_load(path.c_str(),&iw,&ih,&comp,4);
        if(!rgba){std::fprintf(stderr,"Pause art missing: %s\n",path.c_str()); return false;}
        const int dx=sx_px(x),dy=sy_px(y),dw=std::max(1,sx_px(x+iw)-dx),dh=std::max(1,sy_px(y+ih)-dy);
        s=resample(rgba,iw,ih,0,0,iw,ih,dx,dy,dw,dh);
        stbi_image_free(rgba);
        return true;
    }
    // Area-average the source rectangle (cx, cy, cw, ch) into dw x dh pixels,
    // in premultiplied space so transparent edges do not darken.
    static sprite resample(const unsigned char *rgba,int iw,int ih,double cx,double cy,double cw,double ch,
                           int dx,int dy,int dw,int dh){
        sprite s; s.x=dx; s.y=dy; s.w=dw; s.h=dh; s.px.resize(size_t(dw)*dh);
        const double fx=cw/dw,fy=ch/dh;
        for(int y=0;y<dh;++y){
            const double y0=cy+y*fy,y1=y0+fy;
            for(int x=0;x<dw;++x){
                const double x0=cx+x*fx,x1=x0+fx;
                double r=0,g=0,b=0,a=0,area=0;
                for(int sy=int(y0);sy<int(std::ceil(y1))&&sy<ih;++sy){
                    const double wy=std::min(y1,sy+1.0)-std::max(y0,double(sy));
                    if(wy<=0||sy<0)continue;
                    for(int sx=int(x0);sx<int(std::ceil(x1))&&sx<iw;++sx){
                        const double wx=std::min(x1,sx+1.0)-std::max(x0,double(sx));
                        if(wx<=0||sx<0)continue;
                        const unsigned char *p=rgba+4*(size_t(sy)*iw+sx);
                        const double w=wx*wy,al=p[3]/255.0;
                        r+=p[0]*al*w; g+=p[1]*al*w; b+=p[2]*al*w; a+=al*w; area+=w;
                    }
                }
                uint32_t v=0;
                if(area>0&&a>0){
                    const double A=a/area;
                    auto c=[&](double t){return uint32_t(std::clamp(t/a+.5,0.0,255.0));};
                    v=uint32_t(std::clamp(A*255+.5,0.0,255.0))<<24|c(r)<<16|c(g)<<8|c(b);
                }
                s.px[size_t(y)*dw+x]=v;
            }
        }
        return s;
    }
    static void blank_band(sprite &s,int y0,int y1){
        const int edge=std::max(1,s.w/23);
        for(int y=std::max(0,y0);y<std::min(s.h,y1);++y){
            const uint32_t fill=s.px[size_t(y)*s.w+edge];
            for(int x=edge;x<s.w-edge;++x)s.px[size_t(y)*s.w+x]=fill;
        }
    }
    void put(std::vector<uint32_t> &out,const sprite &s,int ox=0,int oy=0,uint32_t tint=0xffffffffu) const {
        if(s.px.empty())return;
        const int X=s.x+ox,Y=s.y+oy;
        const uint32_t tr=tint>>16&255,tg=tint>>8&255,tb=tint&255;
        for(int y=std::max(0,-Y);y<s.h&&Y+y<H;++y)
            for(int x=std::max(0,-X);x<s.w&&X+x<W;++x){
                const uint32_t p=s.px[size_t(y)*s.w+x],a=p>>24;
                if(!a)continue;
                uint32_t &d=out[size_t(Y+y)*W+X+x];
                auto mix=[&](int sh,uint32_t t){
                    const uint32_t sc=(p>>sh&255)*t/255,dc=d>>sh&255;
                    return ((sc*a+dc*(255-a))/255)<<sh;
                };
                d=0xff000000u|mix(16,tr)|mix(8,tg)|mix(0,tb);
            }
    }
    // Message text from the boot-status 8x8 font, centred on logical (cx, cy).
    void text(std::vector<uint32_t> &out,std::string_view s,int cx,int cy,int scale,uint32_t color) const {
        const int w=int(s.size())*8*scale,x0=sx_px(cx)-w/2,y0=sy_px(cy)-4*scale;
        for(size_t i=0;i<s.size();++i){
            const unsigned char c=s[i];
            for(int row=0;row<8;++row)for(int col=0;col<8;++col){
                if(!(bootstatus_font8x8[c<128?c:'?'][row]&(1<<col)))continue;
                for(int dy=0;dy<scale;++dy)for(int dx=0;dx<scale;++dx){
                    const int x=x0+int(i)*8*scale+col*scale+dx,y=y0+row*scale+dy;
                    if(x>=0&&x<W&&y>=0&&y<H)out[size_t(y)*W+x]=color;
                }
            }
        }
    }
    void put_centered(std::vector<uint32_t> &out,const sprite &s,int cx,int cy,uint32_t tint=0xffffffffu) const {
        put(out,s,sx_px(cx)-s.w/2-s.x,sy_px(cy)-s.h/2-s.y,tint);
    }
};
