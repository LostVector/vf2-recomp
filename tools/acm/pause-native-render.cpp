// Host check for acm_pause_native: render every pause state to PPM files.
//   pause-native-render IMAGES_DIR OUT_PREFIX [THUMB.png] [WIDTH HEIGHT]
// IMAGES_DIR is a copy of the cabinet's /usr/astro/images (kept off-repo).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../../src/host/acm_pause_native.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../../third_party/stb/stb_image.h"

static bool write_ppm(const std::string &path,const std::vector<uint32_t> &px,int w,int h){
    FILE *f=std::fopen(path.c_str(),"wb"); if(!f)return false;
    std::fprintf(f,"P6\n%d %d\n255\n",w,h);
    for(uint32_t p:px){unsigned char c[3]={uint8_t(p>>16),uint8_t(p>>8),uint8_t(p)};std::fwrite(c,1,3,f);}
    return std::fclose(f)==0;
}

int main(int argc,char **argv){
    if(argc<3){std::fprintf(stderr,"usage: %s IMAGES OUT [THUMB] [W H]\n",argv[0]);return 2;}
    setenv("ACM_STOCK_IMAGES",argv[1],1);
    const int w=argc>5?std::atoi(argv[4]):800,h=argc>5?std::atoi(argv[5]):480;
    const std::string out=argv[2];
    using A=acm_pause_screen::action;
    using B=acm_pause_screen::button;
    int failures=0;
    for(const char *title:{"050","051"}){
        acm_pause_native art;
        if(!art.open(w,h,title,1)){std::fprintf(stderr,"open failed\n");return 1;}
        if(argc>3)art.slot_thumbnail(0,argv[3]);
        std::vector<uint32_t> px;
        auto shot=[&](const acm_pause_screen &m,const char *name){
            art.draw(m,px);
            if(!write_ppm(out+"-"+title+"-"+name+".ppm",px,w,h))++failures;
        };
        // Drive the real state machine with button edges.
        auto press=[](acm_pause_screen &m,unsigned b){m.update(0);return m.update(b);};
        acm_pause_screen m; m.update(0); m.selected=1; m.slots={true,false};
        shot(m,"menu-save");
        press(m,B::down); press(m,B::down); press(m,B::down); shot(m,"menu-return");
        acm_pause_screen s; s.update(0); s.selected=1; s.slots={true,false};
        press(s,B::ok); shot(s,"save-slot1");
        press(s,B::right); shot(s,"save-slot2");
        press(s,B::left); press(s,B::ok); shot(s,"save-confirm");
        acm_pause_screen l; l.update(0); l.selected=2; l.slots={true,false};
        press(l,B::ok); shot(l,"load-slot1");
        acm_pause_screen x; x.update(0); x.selected=4;
        press(x,B::ok); shot(x,"exit-confirm");
        acm_pause_screen r; r.update(0); r.selected=3;
        press(r,B::ok); shot(r,"reset-confirm");
        acm_pause_screen f; f.update(0); f.selected=1;
        press(f,B::ok); f.message="SAVE FAILED"; shot(f,"save-failed");
        if(x.mode!=A::exit||!x.confirming())++failures;
    }
    return failures?1:0;
}
