#include "vf2_mali_worker.h"
// Small native fbdev/EGL frontend for the Astro City Mini. The board and the
// game's native code are unchanged; desktop SDL3/RmlUi are not needed here.
#include "../machine/model2a.h"
#include "../gpu/gpu3d.h"
#include "../gpu/r106_clip_gate.h"
#include "egl_context.h"
#include "daytona_atlas_preload.h"
#include "gpu_frame_queue.h"
#include "render_timing.h"
#include "atlas_transition_plan.h"
#include "vf2_netplay.h"
#include "arm_cpu_samples.h"
#include "guest_pc_profile.h"
#include "acm_slot_checkpoint.h"
#include "acm_pause_screen.h"
#include "acm_pause_native.h"
#include "acm_save_pair.h"
#include "acm_usb_save.h"
#ifndef MODEL2_ORIGINAL
#include "acm_frame_deadline.h"
#endif
#include "acm_audio_telemetry.h"
#include "gpu3d_snapshot.h"
#include "../gpu/geometry_frame.h"
#include "../gpu/render_size.h"
#include "../machine/geometry_math.h"
#include "input_script.h"
#include "png.h"
#include <GLES2/gl2.h>
#include <alsa/asoundlib.h>
#include <linux/input.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/ioctl.h>
#include <sched.h>
#include <fcntl.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <bit>
#include <condition_variable>
#include <csignal>
#include <deque>
#include <mutex>
#include <cstdlib>
#include <thread>
#include <string>
#include <vector>
#include <algorithm>

#ifdef MODEL2_ORIGINAL
#include <cerrno>
#endif

namespace {
volatile std::sig_atomic_t stopping=0;
volatile std::sig_atomic_t stop_signal=0;
enum class game_stop { normal, chord, escape, power };
game_stop stop_cause=game_stop::normal;
void stop(int sig){stop_signal=sig;stopping=1;}
// Frame-loop probes: read once, not per frame.
const bool g_check_trace=std::getenv("VF2_CHECK_TRACE")!=nullptr;
const bool g_check_regions=std::getenv("VF2_CHECK_REGIONS")!=nullptr;
const bool g_check_trace_geometry=std::getenv("VF2_CHECK_TRACE_GEOMETRY")!=nullptr;
const bool g_render_input_hash=std::getenv("VF2_RENDER_INPUT_HASH")!=nullptr;
const bool g_direct_projection=std::getenv("VF2_DIRECT_PROJECTION")!=nullptr;
const bool g_sync_gpu=std::getenv("VF2_SYNC_GPU")!=nullptr;
// R15: two-slot submit ring. Off by default; the depth-1 path is unchanged.
// R15 diagnostics: per-frame CPU and input-to-present latency.
const bool r15_probe=std::getenv("VF2_R15_PROBE")!=nullptr;
const bool g_rom_residency=std::getenv("VF2_ROM_RESIDENCY")!=nullptr;
#ifdef MODEL2_ORIGINAL
bool cabinet_nvram(model2a &board,const std::string &path,bool save)
{
    const std::string file=save?path+".tmp":path;
    FILE *stream=std::fopen(file.c_str(),save?"wb":"rb");
    if(!stream){
        if(!save&&errno==ENOENT)return true;
        std::perror(file.c_str());
        return false;
    }
    auto &backup=board.backup_ram();
    std::array<u8,128> eeprom{};
    bool ok;
    if(save){
        for(size_t i=0;i<64;++i){
            const u16 cell=board.eeprom_cells()[i];
            eeprom[2*i]=u8(cell>>8);
            eeprom[2*i+1]=u8(cell);
        }
        ok=std::fwrite(backup.data(),1,backup.size(),stream)==backup.size()&&
           std::fwrite(eeprom.data(),1,eeprom.size(),stream)==eeprom.size();
    }else{
        ok=std::fread(backup.data(),1,backup.size(),stream)==backup.size()&&
           std::fread(eeprom.data(),1,eeprom.size(),stream)==eeprom.size()&&
           std::fgetc(stream)==EOF&&!std::ferror(stream);
        if(ok)for(size_t i=0;i<64;++i)board.eeprom_cells()[i]=(u16(eeprom[2*i])<<8)|eeprom[2*i+1];
    }
    if(std::fclose(stream)!=0)ok=false;
    if(save&&ok)ok=std::rename(file.c_str(),path.c_str())==0;
    if(!ok){
        std::fprintf(stderr,"Could not %s cabinet NVRAM %s\n",save?"save":"read",path.c_str());
        if(save)std::remove(file.c_str());
    }
    return ok;
}
#endif
GLuint compile(GLenum type,const char *source){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&source,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048];glGetShaderInfoLog(s,sizeof(log),nullptr,log);std::fprintf(stderr,"Compositor shader: %s\n",log);glDeleteShader(s);return 0;}return s;
}
class compositor {
    GLuint program=0,vbo=0,canvas_vbo=0,textures[2][4]={};
#ifdef MODEL2_ORIGINAL
    const bool static_canvas=std::getenv("DAYTONA_STATIC_COMPOSITE")!=nullptr;
#else
    const bool static_canvas=std::getenv("VF2_STATIC_COMPOSITE")!=nullptr;
#endif
    static constexpr float canvas_vertices[]={-1,1,0,1, 1,1,1,1, -1,-1,0,0, 1,-1,1,0};
    static void bind_vertices(GLuint buffer){
        glBindBuffer(GL_ARRAY_BUFFER,buffer);
        glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,4*sizeof(float),nullptr);
        glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,4*sizeof(float),(void*)(2*sizeof(float)));
    }
    GLint swizzle=-1,rotation=-1;
    // The composed picture is drawn across the 640x480 panel viewport while the
    // source art is 496x384, a 1.29x step. Nearest-neighbour magnification
    // duplicates whole pixels unevenly; linear magnification is the display
    // default. VF2_NEAREST_UPSCALE=1 restores nearest (for pixel comparisons).
    const bool linear_upscale=std::getenv("VF2_NEAREST_UPSCALE")==nullptr;
    int sizes[2][4][2]={};
public:
    ~compositor(){glDeleteTextures(8,&textures[0][0]);glDeleteBuffers(1,&vbo);glDeleteBuffers(1,&canvas_vbo);glDeleteProgram(program);}
    bool init(){
        const char *vs="attribute vec2 aPosition;attribute vec2 aUV;uniform vec2 uRotation;varying mediump vec2 uv;void main(){vec2 p=vec2(aPosition.x*uRotation.x-aPosition.y*uRotation.y,aPosition.x*uRotation.y+aPosition.y*uRotation.x);gl_Position=vec4(p,0.,1.);uv=aUV;}";
        const char *fs="precision mediump float;varying mediump vec2 uv;uniform sampler2D uImage;uniform float uSwizzle;void main(){vec4 c=texture2D(uImage,uv);gl_FragColor=uSwizzle>.5?c.bgra:c;}";
        GLuint a=compile(GL_VERTEX_SHADER,vs),b=compile(GL_FRAGMENT_SHADER,fs);if(!a||!b)return false;
        program=glCreateProgram();glAttachShader(program,a);glAttachShader(program,b);glBindAttribLocation(program,0,"aPosition");glBindAttribLocation(program,1,"aUV");glLinkProgram(program);glDeleteShader(a);glDeleteShader(b);
        GLint ok;glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok)return false;
        swizzle=glGetUniformLocation(program,"uSwizzle");rotation=glGetUniformLocation(program,"uRotation");
        glGenBuffers(1,&vbo);glGenTextures(8,&textures[0][0]);
        if(static_canvas){
            glGenBuffers(1,&canvas_vbo);
            if(!canvas_vbo)return false;
            glBindBuffer(GL_ARRAY_BUFFER,canvas_vbo);
            glBufferData(GL_ARRAY_BUFFER,sizeof(canvas_vertices),canvas_vertices,GL_STATIC_DRAW);
        }
        return true;
    }
    void begin(int w,int h,int angle){
        glBindFramebuffer(GL_FRAMEBUFFER,0);glDisable(GL_SCISSOR_TEST);glViewport(0,0,w,h);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        float aspect=(angle==90||angle==270)?.75f:4.f/3.f;
        int vw=w,vh=int(w/aspect);if(vh>h){vh=h;vw=int(h*aspect);}
        int x=(w-vw)/2,y=(h-vh)/2;glViewport(x,y,vw,vh);glScissor(x,y,vw,vh);glEnable(GL_SCISSOR_TEST);
        glUseProgram(program);glUniform1i(glGetUniformLocation(program,"uImage"),0);
        float c=angle==0?1.f:angle==180?-1.f:0.f,s=angle==90?1.f:angle==270?-1.f:0.f;glUniform2f(rotation,c,s);
        glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glEnable(GL_BLEND);glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        glEnableVertexAttribArray(0);glEnableVertexAttribArray(1);
        bind_vertices(vbo);
    }
    // One texture set per frame slot so the next frame can upload its CPU
    // layers while the previous frame's composition still samples them.
    GLuint upload(int frame_slot,int layer,const uint32_t *pixels,int w,int h){
        GLuint &tex=textures[frame_slot][layer];int *size=sizes[frame_slot][layer];
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,tex);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        if(size[0]!=w||size[1]!=h){glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);size[0]=w;size[1]=h;}
        else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        return tex;
    }
    void canvas(GLuint texture,bool opaque){
        // The composed target is a full-screen picture: its size is the render
        // target's, not the 496x384 arcade canvas image() maps to. Drawing it
        // across the whole viewport makes a 640x480 target 1:1 on the panel
        // (the viewport is the 640x480 picture area, rotated).
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);glUniform1f(swizzle,0.f);
        if(opaque){
            if(linear_upscale)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glDisable(GL_BLEND);
        }
        if(canvas_vbo)bind_vertices(canvas_vbo);
        else glBufferData(GL_ARRAY_BUFFER,sizeof(canvas_vertices),canvas_vertices,GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        if(canvas_vbo)bind_vertices(vbo);
        if(opaque){
            glEnable(GL_BLEND);
            if(linear_upscale)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        }
    }
    void image(GLuint texture,float x,float y,float w,float h,bool cpu,bool top_down=false,bool opaque=false){
        float x0=x/496*2-1,x1=(x+w)/496*2-1,y0=1-y/384*2,y1=1-(y+h)/384*2;
        float t=(cpu||top_down)?0.f:1.f,b=1-t;
        float vertices[]={x0,y0,0,t,x1,y0,1,t,x0,y1,0,b,x1,y1,1,b};
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);glUniform1f(swizzle,cpu?1.f:0.f);
        if(opaque){
            // Filter the composed picture at presentation time. The indexed
            // textures and the layers feeding the canvas keep their own filters.
            if(linear_upscale)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glDisable(GL_BLEND);
        }
        glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STREAM_DRAW);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        if(opaque){
            glEnable(GL_BLEND);
            if(linear_upscale)glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        }
    }
    void end(){glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glDisableVertexAttribArray(0);glDisableVertexAttribArray(1);glBindBuffer(GL_ARRAY_BUFFER,0);}
};
#include "acm_volume_chord.h"
#include "acm_stock_gain.h"
#ifdef MODEL2_ORIGINAL
#include "daytona_panel_steering.h"
#include "daytona_panel_pedals.h"
#endif

static void step_panel_volume(int steps){
    if(!steps)return;
    snd_ctl_t *ctl=nullptr;
    if(snd_ctl_open(&ctl,"default",0)<0)return;
    snd_ctl_elem_id_t *id;
    snd_ctl_elem_info_t *info;
    snd_ctl_elem_value_t *value;
    snd_ctl_elem_id_alloca(&id);
    snd_ctl_elem_info_alloca(&info);
    snd_ctl_elem_value_alloca(&value);
    snd_ctl_elem_id_set_interface(id,SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_id_set_name(id,"Lineout volume control");
    snd_ctl_elem_info_set_id(info,id);
    snd_ctl_elem_value_set_id(value,id);
    if(snd_ctl_elem_info(ctl,info)>=0&&snd_ctl_elem_info_get_type(info)==SND_CTL_ELEM_TYPE_INTEGER&&
       snd_ctl_elem_read(ctl,value)>=0){
        const long low=snd_ctl_elem_info_get_min(info),high=snd_ctl_elem_info_get_max(info);
        for(unsigned i=0;i<snd_ctl_elem_info_get_count(info);++i){
            const long current=snd_ctl_elem_value_get_integer(value,i);
            const long next=std::clamp(current+steps*std::max(1L,(high-low+5)/10),low,high);
            snd_ctl_elem_value_set_integer(value,i,next);
        }
        if(snd_ctl_elem_write(ctl,value)<0)std::fprintf(stderr,"Could not adjust panel volume\n");
    }
    snd_ctl_close(ctl);
}

class controls {
    std::chrono::steady_clock::time_point quit_hold_start{};
    struct device {
        int fd;
        bool down[KEY_MAX+1]{};
        bool dropped=false;
    };
    std::vector<device> fds;
    bool keys[KEY_MAX+1]={};
    acm_volume_chord volume;
    unsigned camera=0;
    int pending_camera=-1;
    bool camera_pulse=false;
#ifdef MODEL2_ORIGINAL
    unsigned gear=1;
    bool race_start_pending=false;
#endif
    const bool stick=std::getenv("ACM_STICK_CONTROLS")!=nullptr;
public:
    controls(){for(int n=0;n<32;n++){char p[64];std::snprintf(p,sizeof(p),"/dev/input/event%d",n);int fd=open(p,O_RDONLY|O_NONBLOCK);if(fd>=0){char name[128]={};ioctl(fd,EVIOCGNAME(sizeof(name)),name);std::fprintf(stderr,"Input %s: %s\n",p,name);
        if(stick){
            unsigned char bits[(KEY_MAX+8)/8]{};
            if(ioctl(fd,EVIOCGKEY(sizeof(bits)),bits)>=0)
                for(unsigned k=0;k<=KEY_MAX;++k)if((bits[k/8]>>(k%8))&1)
                    std::fprintf(stderr,"ACM_INPUT %s initial-key=%u\n",p,k);
            unsigned char axes[(ABS_MAX+8)/8]{};
            if(ioctl(fd,EVIOCGBIT(EV_ABS,sizeof(axes)),axes)>=0)
                for(unsigned a=0;a<=ABS_MAX;++a)if((axes[a/8]>>(a%8))&1){
                    input_absinfo info{};
                    if(ioctl(fd,EVIOCGABS(a),&info)>=0)
                        std::fprintf(stderr,"ACM_INPUT %s initial-abs=%u value=%d min=%d max=%d\n",p,a,info.value,info.minimum,info.maximum);
                }
            // The stock cabinet's non-panel devices are also enumerated.
            if(!std::strcmp(name,"axp22-supplyer")||!std::strcmp(name,"sunxi-ths")||!std::strcmp(name,"headset")){
                close(fd);continue;
            }
        }
        fds.push_back({fd});}}}
    bool pause_enabled=false, menu_poll=false, pause_request=false;
    // Keys still held when the pause menu closed; each is ignored until released.
    bool rearm_held[KEY_MAX+1]={};
    unsigned menu_buttons=0;
    ~controls(){for(const auto &device:fds)if(device.fd>=0)close(device.fd);}
    void poll(uint8_t ports[4]
#ifdef MODEL2_ORIGINAL
              , bool racing=false, bool manual=false
#endif
    ){
        bool pressed[KEY_MAX+1]={};
        volume.begin_poll();
        if(stick)std::fill(std::begin(keys),std::end(keys),false);
        for(auto &device:fds){
            if(device.fd<0)continue;
            input_event event{};
            ssize_t count;
            while((count=read(device.fd,&event,sizeof(event)))==sizeof(event)){
                if(stick&&event.type==EV_SYN&&event.code==SYN_DROPPED){
                    device.dropped=true;
                    volume={};
                }
                if(stick&&device.dropped){
                    if(event.type==EV_SYN&&event.code==SYN_REPORT){
                        unsigned char bits[(KEY_MAX+8)/8]{};
                        ioctl(device.fd,EVIOCGKEY(sizeof(bits)),bits);
                        for(unsigned key=0;key<=KEY_MAX;++key)
                            device.down[key]=(bits[key/8]>>(key%8))&1;
                        device.dropped=false;
                    }
                    continue;
                }
                if(event.type!=EV_KEY||event.code>KEY_MAX)continue;
                (stick?device.down:keys)[event.code]=event.value!=0;
                pressed[event.code]|=event.value==1;
                if(stick&&!menu_poll&&!rearm_held[event.code]){
                    if(event.code==KEY_F2)volume.select(event.value);
                    if(event.code==KEY_C||event.code==KEY_Z)volume.button(event.code==KEY_C,event.value);
                }
            }
            if(!stick)continue;
            if(count==0||(count<0&&errno==ENODEV)){
                close(device.fd);
                device.fd=-1;
                std::fill(std::begin(device.down),std::end(device.down),false);
                volume={};
            }
            for(unsigned key=0;key<=KEY_MAX;++key)keys[key]|=device.down[key];
        }
        if(menu_poll){
            // Retain the physical snapshot from the menu's closing poll.
            std::copy_n(keys,KEY_MAX+1,rearm_held);
        }else{
            for(unsigned key=0;key<=KEY_MAX;++key)
                if(rearm_held[key]){
                    if(keys[key])keys[key]=pressed[key]=false;
                    else rearm_held[key]=false;
                }
        }
        auto active=[&](int key){return keys[key]||pressed[key];};
        for(int i=0;i<4;i++)ports[i]=255;
        if(pause_enabled){
            menu_buttons=(active(KEY_UP)?acm_pause_screen::up:0)|(active(KEY_DOWN)?acm_pause_screen::down:0)|
                (active(KEY_LEFT)?acm_pause_screen::left:0)|(active(KEY_RIGHT)?acm_pause_screen::right:0)|
                ((active(KEY_A)||active(KEY_X))?acm_pause_screen::ok:0)|
                ((active(KEY_B)||active(KEY_Y))?acm_pause_screen::back:0)|
                ((active(KEY_F1)||active(KEY_F2)||active(KEY_C)||active(KEY_Z))?acm_pause_screen::opener:0);
            if(active(KEY_POWER)){stop_cause=game_stop::power;stopping=1;return;}
            if(active(KEY_ESC)){stop_cause=game_stop::escape;stopping=1;return;}
            if(menu_poll)return;
            if(active(KEY_F1)&&active(KEY_F2)){
                std::copy_n(keys,KEY_MAX+1,rearm_held);
                pause_request=true;
                volume={};
                return;
            }
        }
        if(stick)step_panel_volume(volume.steps);
        auto set=[&](int port,uint8_t bit,bool held){if(held)ports[port]&=~bit;};
        set(0,1,(stick?volume.credit:active(KEY_F2))||active(KEY_5));set(0,0x10,active(KEY_F1)||active(KEY_ENTER));
#ifdef MODEL2_ORIGINAL
        static const bool stock_overlay=std::getenv("DAYTONA_STOCK_OVERLAY")!=nullptr;
        set(0,0x04,active(KEY_F3));set(0,0x08,active(KEY_F4));
        if(stick){
            const bool coin=active(KEY_F2)||active(KEY_5);
            const bool shift_up=pressed[KEY_C]&&!volume.suppress(true);
            const bool shift_down=pressed[KEY_Z]&&!volume.suppress(false);
            bool change_view=shift_up||shift_down;
            if(stock_overlay){
                // Commit on release so Coin can join a Start-first quit chord.
                change_view=racing&&!coin&&race_start_pending&&!keys[KEY_F1];
                if(!racing||coin||!keys[KEY_F1])race_start_pending=false;
                if(racing&&!coin&&pressed[KEY_F1]){
                    race_start_pending=keys[KEY_F1];
                    change_view|=!keys[KEY_F1];
                }
                if(!racing||!manual)gear=1;
                if(racing&&manual){
                    if(!coin)
                        gear=std::clamp(int(gear)+int(shift_up)-int(shift_down),1,4);
                    set(3,1<<gear,true);
                }
                if(!racing||coin)pending_camera=-1;
            }
            if(change_view){
                camera=(camera+1)%4;
                pending_camera=int(camera);
            }
            if(!camera_pulse&&pending_camera>=0){
                static constexpr uint8_t camera_bits[]={0x20,0x40,0x80,0x01};
                set(pending_camera==3?1:0,camera_bits[pending_camera],true);
                pending_camera=-1;
                camera_pulse=true;
            }else camera_pulse=false;
            set(0,0x40,active(KEY_D));set(0,0x80,active(KEY_E));set(1,1,active(KEY_F));
        }else{
            set(0,0x20,active(KEY_C)||active(KEY_Z));set(0,0x40,active(KEY_D));
            set(0,0x80,active(KEY_E));set(1,1,active(KEY_F));
        }
        set(2,1,active(KEY_LEFT));set(2,2,active(KEY_RIGHT));
        set(2,4,active(KEY_A)||active(KEY_X)||active(KEY_UP));
        set(2,8,active(KEY_B)||active(KEY_Y)||active(KEY_DOWN));
        if(!stick||!stock_overlay)
            for(int gear_key=0;gear_key<=4;++gear_key)
                set(3,1<<gear_key,active(gear_key?KEY_1+gear_key-1:KEY_0));
#else
        set(1,4,active(KEY_A)||active(KEY_X)); // Guard
        set(1,1,active(KEY_B)||active(KEY_Y)); // Punch
        set(1,2,(active(KEY_C)&&(!stick||!volume.suppress(true)))||
            (active(KEY_Z)&&(!stick||!volume.suppress(false)))); // Kick
        set(1,0x10,active(KEY_DOWN));set(1,0x20,active(KEY_UP));set(1,0x40,active(KEY_RIGHT));set(1,0x80,active(KEY_LEFT));
#endif
#ifdef MODEL2_ORIGINAL
        if(!stock_overlay){
            if(active(KEY_ESC)||active(KEY_POWER)){stop_cause=active(KEY_POWER)?game_stop::power:game_stop::escape;stopping=1;}
            return;
        }
#endif
        if(!pause_enabled&&active(KEY_F1)&&active(KEY_F2)){
            const auto now=std::chrono::steady_clock::now();
            if(quit_hold_start==std::chrono::steady_clock::time_point{})quit_hold_start=now;
            if(now-quit_hold_start>=std::chrono::seconds(2)){stop_cause=game_stop::chord;stopping=1;}
        }else quit_hold_start={};
        if(active(KEY_ESC)){stop_cause=game_stop::escape;stopping=1;}
    }
};
#ifdef MODEL2_ORIGINAL
class audio {
    snd_pcm_t *pcm=nullptr;
    unsigned playback_rate=0;
    snd_pcm_uframes_t playback_period=0,playback_buffer=0;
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
    const bool forward_mode=false
#ifndef MODEL2_ORIGINAL
        ||std::getenv("VF2_PCM_FORWARD_WRAP")!=nullptr
#endif
        ;
    const bool boundary_stop=forward_mode;
    uint64_t forward_corrections=0, recovery_requests=0, recovery_failures=0;
    snd_pcm_uframes_t playback_start=0;
    std::vector<int16_t> recovery_silence;
    const bool pcm_measure=forward_mode;
    int64_t prior_pcm_at=0, prior_pcm_delay=0;
    uint64_t prior_pcm_submitted=0;
    unsigned pointer_glitches=0;
    bool pointer_anomaly=false;
    std::array<unsigned,257> pcm_delay_ms{};

    static int64_t pcm_clock_ns()
    {
        const auto now=acm_audio_telemetry::clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    }

    int configure_software_parameters()
    {
        snd_pcm_sw_params_t *sw;
        snd_pcm_sw_params_alloca(&sw);
        int status=snd_pcm_sw_params_current(pcm,sw);
        snd_pcm_uframes_t boundary=0;
        if(status>=0)status=snd_pcm_sw_params_get_boundary(sw,&boundary);
        if(status>=0&&boundary_stop){
            status=snd_pcm_sw_params_set_stop_threshold(pcm,sw,boundary);
            if(status>=0)status=snd_pcm_sw_params_set_silence_threshold(pcm,sw,0);
            if(status>=0)status=snd_pcm_sw_params_set_silence_size(pcm,sw,forward_mode?0:boundary);
            if(status>=0)status=snd_pcm_sw_params(pcm,sw);
            if(status>=0)status=snd_pcm_sw_params_current(pcm,sw);
        }
        snd_pcm_uframes_t start=0,stop=0,silence_threshold=0,silence_size=0,avail_min=0;
        if(status>=0)status=snd_pcm_sw_params_get_start_threshold(sw,&start);
        if(status>=0)status=snd_pcm_sw_params_get_stop_threshold(sw,&stop);
        if(status>=0)status=snd_pcm_sw_params_get_silence_threshold(sw,&silence_threshold);
        if(status>=0)status=snd_pcm_sw_params_get_silence_size(sw,&silence_size);
        if(status>=0)status=snd_pcm_sw_params_get_avail_min(sw,&avail_min);
        if(status>=0){
            std::fprintf(stderr,"PCM_SW boundary=%lu start=%lu stop=%lu silence_threshold=%lu silence_size=%lu avail_min=%lu\n",
                         (unsigned long)boundary,(unsigned long)start,(unsigned long)stop,
                         (unsigned long)silence_threshold,(unsigned long)silence_size,(unsigned long)avail_min);
            playback_start=start;
            if(boundary_stop&&(!boundary||stop!=boundary||silence_threshold||silence_size!=(forward_mode?0:boundary)))
                return -EINVAL;
        }
        return status;
    }

    bool reprepare_with_silence(int64_t at, const char *reason)
    {
        ++recovery_requests;
        ++recovery_epoch;
        prior_pcm_at=0;
        pointer_anomaly=false;
        const int drop_status=snd_pcm_drop(pcm);
        int status=drop_status<0?drop_status:snd_pcm_prepare(pcm);
        size_t written=0;
        while(status>=0&&written<playback_start){
            const auto result=snd_pcm_writei(pcm,recovery_silence.data()+written*2,playback_start-written);
            if(result<=0){status=result<0?static_cast<int>(result):-EIO;break;}
            written+=result;
        }
        if(status>=0&&snd_pcm_state(pcm)==SND_PCM_STATE_PREPARED)
            status=snd_pcm_start(pcm);
        if(status<0){++recovery_failures;++errors;}
        std::fprintf(stderr,"PCM_FORWARD_RECOVERY ns=%lld reason=%s silence_frames=%zu rc=%d elapsed_ms=%.3f\n",
                     (long long)at,reason,written,status,(pcm_clock_ns()-at)/1e6);
        return status>=0;
    }

    bool observe_pcm(int rc,snd_pcm_sframes_t avail,snd_pcm_sframes_t delay,int64_t at)
    {
        if(!pcm_measure||rc<0||!playback_rate||!playback_buffer||
           snd_pcm_state(pcm)!=SND_PCM_STATE_RUNNING){
            prior_pcm_at=0;
            pointer_anomaly=false;
            return true;
        }
        const auto record_delay=[&](snd_pcm_sframes_t sample){
            if(sample<0)return;
            const size_t bin=std::min<int64_t>(pcm_delay_ms.size()-1,sample*1000ll/playback_rate);
            ++pcm_delay_ms[bin];
        };
        const int64_t elapsed=at-prior_pcm_at;
        const int64_t written=static_cast<int64_t>(submitted-prior_pcm_submitted);
        const int64_t advanced=prior_pcm_delay+written-delay;
        const int64_t expected=elapsed/1000*playback_rate/1000000;
        // ALSA may update by one period at a time. A forward jump greater
        // than elapsed playback plus a period, a backwards jump, or avail
        // beyond capacity is observable, but does not by itself prove cause.
        const bool comparable=prior_pcm_at&&elapsed>0&&elapsed<1000000000;
        const bool overrun=avail>static_cast<snd_pcm_sframes_t>(playback_buffer)||delay<0;
        const bool backwards=comparable&&advanced < -2;
        const bool jumped=comparable&&advanced>expected+static_cast<int64_t>(playback_period)+2;
        if((overrun||backwards||jumped)&&!pointer_anomaly){
            ++pointer_glitches;
            std::fprintf(stderr,
                "PCM_POINTER_GLITCH ns=%lld count=%u avail=%ld delay=%ld buffer=%lu before_delay=%lld written=%lld advanced=%lld expected=%lld comparable=%d beyond_buffer=%d backwards=%d jumped=%d\n",
                (long long)at,pointer_glitches,(long)avail,(long)delay,(unsigned long)playback_buffer,
                (long long)prior_pcm_delay,(long long)written,(long long)advanced,(long long)expected,
                comparable,overrun,backwards,jumped);
        }
        pointer_anomaly=overrun||backwards||jumped;
        if(forward_mode&&comparable&&jumped&&
           std::abs(advanced-expected-static_cast<int64_t>(playback_buffer))<=static_cast<int64_t>(playback_period)){
            const auto forwarded=snd_pcm_forward(pcm,playback_buffer);
            snd_pcm_sframes_t new_avail=-1,new_delay=-1;
            const int verify=snd_pcm_avail_delay(pcm,&new_avail,&new_delay);
            const auto checked=pcm_clock_ns();
            const auto elapsed_frames=(checked-prior_pcm_at)/1000*playback_rate/1000000;
            const auto expected_delay=prior_pcm_delay+written-elapsed_frames;
            std::fprintf(stderr,
                "PCM_FORWARD ns=%lld before_delay=%lld after_jump=%ld after_delay=%ld expected_delay=%lld elapsed_ms=%.3f frames=%ld verify=%d\n",
                (long long)at,(long long)prior_pcm_delay,(long)delay,(long)new_delay,(long long)expected_delay,
                (checked-prior_pcm_at)/1e6,(long)forwarded,verify);
            if(forwarded!=static_cast<snd_pcm_sframes_t>(playback_buffer)||verify<0||
               new_delay<static_cast<snd_pcm_sframes_t>(playback_period))
                return reprepare_with_silence(checked,"forward-verification");
            ++forward_corrections;
            ++recovery_epoch;
            delay=new_delay;
            at=checked;
            pointer_anomaly=false;
        }else if(forward_mode&&(pointer_anomaly||delay<static_cast<snd_pcm_sframes_t>(playback_period))){
            return reprepare_with_silence(at,pointer_anomaly?"non-ring-anomaly":"low-delay");
        }
        record_delay(delay);
        prior_pcm_at=at;
        prior_pcm_delay=delay;
        prior_pcm_submitted=submitted;
        return true;
    }

    void report_pcm() const
    {
        if(!pcm_measure)return;
        unsigned count=0;
        for(auto bin:pcm_delay_ms)count+=bin;
        const auto percentile=[&](unsigned percent){
            if(!count)return -1;
            const unsigned target=(count-1)*percent/100;
            unsigned seen=0;
            for(size_t i=0;i<pcm_delay_ms.size();++i){
                seen+=pcm_delay_ms[i];
                if(seen>target)return int(i);
            }
            return -1;
        };
        std::fprintf(stderr,"PCM_DELAY samples=%u p50_ms=%d p95_ms=%d p99_ms=%d pointer_glitches=%u\n",
                     count,percentile(50),percentile(95),percentile(99),pointer_glitches);
        if(forward_mode&&direct)
            std::fprintf(stderr,"PCM_FORWARD_COUNTS corrected=%llu manual_recoveries=%llu failures=%llu\n",
                         (unsigned long long)forward_corrections,(unsigned long long)recovery_requests,
                         (unsigned long long)recovery_failures);
    }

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
    bool pause_output(){prior_pcm_at=0;pointer_anomaly=false;return !pcm||snd_pcm_drop(pcm)>=0;}
    bool resume_output(){return !pcm||snd_pcm_prepare(pcm)>=0;}
    ~audio(){
        {std::lock_guard<std::mutex> held(lock);quit=true;}
        wake.notify_all();
        if(writer.joinable())writer.join();
        if(forward_mode&&direct)report_pcm();
        if(pcm)snd_pcm_close(pcm);
        std::fprintf(stderr,"Audio: %lu blocks enqueued, %lu to the device (%llu samples), %lu dropped\n",
            enqueued,played,(unsigned long long)played_samples,dropped);
    }
    bool open(){
        // Match the stock gameapp's analog-codec initialization. Preserve a
        // nonzero setting; the RAM kernel commonly starts with this muted.
        snd_ctl_t *ctl=nullptr;
        if(!std::getenv("ACM_STICK_CONTROLS")&&snd_ctl_open(&ctl,"default",0)>=0){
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
        if(e>=0&&direct&&forward_mode)e=configure_software_parameters();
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
            playback_rate=rate;playback_period=period;playback_buffer=buffer;
            std::fprintf(stderr,"Audio: %u Hz, period %u frames, buffer %u frames, %u periods\n",
                rate,period,buffer,periods);
        }
        snd_pcm_hw_params_free(hp);
        if(forward_mode&&direct){
            if(!playback_start||!playback_buffer||playback_start>playback_buffer||!playback_period||!playback_rate){
                std::fprintf(stderr,"PCM forward: invalid negotiated start/buffer geometry\n");
                snd_pcm_close(pcm);
                pcm=nullptr;
                return false;
            }
            recovery_silence.assign(playback_start*2,0);
        }
        if(!direct)writer=std::thread([this]{drain();});
        return true;
    }
    void set_direct(bool d){direct=d;}
    unsigned rate()const{return playback_rate;}
    snd_pcm_uframes_t period()const{return playback_period;}
    snd_pcm_uframes_t buffer()const{return playback_buffer;}

    snd_pcm_state_t playback_state() const {return pcm?snd_pcm_state(pcm):SND_PCM_STATE_DISCONNECTED;}
    uint64_t recovery_epoch=0;
    snd_pcm_sframes_t queued_frames()const{
        snd_pcm_sframes_t delay=0;
        if(!pcm||snd_pcm_state(pcm)!=SND_PCM_STATE_RUNNING||snd_pcm_delay(pcm,&delay)<0)return -1;
        last_pcm_delay=delay;
        pcm_delay_at=acm_audio_telemetry::clock::now();
        return std::max<snd_pcm_sframes_t>(0,delay);
    }
    // A synchronous write from the caller's thread: in detached mode that is
    // the sound worker, which owns the core the device is serviced on.
    void write_direct(const std::vector<int16_t> &block,unsigned queued)
    {
        if(!pcm||block.empty())return;
        size_t at=0,frames=block.size()/2;
        if(forward_mode){
            snd_pcm_sframes_t avail=-1,delay=-1;
            const int status=snd_pcm_avail_delay(pcm,&avail,&delay);
            if(!observe_pcm(status,avail,delay,pcm_clock_ns()))return;
        }
        while(at<frames){
            snd_pcm_sframes_t n=snd_pcm_writei(pcm,block.data()+at*2,frames-at);
            if(n<0){
                ++recovery_epoch;
                prior_pcm_at=0;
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
        if(gate_stats)gate_records.reserve(frames);
        if(delay_summary)delay_samples.reserve(frames);
        if(clip_only&&gate_stats){
            clip_sound.reserve(frames);
            join_reasons.reserve(frames);
            r106_clip::records.reserve(frames);
        }
    }

    ~detached_sound() { finish(false); }

    model2a &sound_board() { return machine; }

    bool start()
    {
        if (audible) {
            speaker.set_direct(true);
            if (!speaker.open()) return false;
            if(gate_requested||gate_stats){
                unsigned periods=3;
                if(const char *value=std::getenv("DAYTONA_R106_MARGIN_PERIODS")){
                    char *end=nullptr;
                    const long parsed=std::strtol(value,&end,10);
                    if(end==value||*end||parsed<1||parsed>8){
                        std::fprintf(stderr,"R106 margin must be 1 to 8 ALSA periods\n");
                        return false;
                    }
                    periods=unsigned(parsed);
                }
                margin=speaker.period()*periods;
                gate_enabled=gate_requested&&speaker.rate()&&margin&&margin<speaker.buffer();
                std::fprintf(stderr,"R106 config gate %d rate %u period %lu buffer %lu margin %lu\n",
                    int(gate_enabled),speaker.rate(),(unsigned long)speaker.period(),
                    (unsigned long)speaker.buffer(),(unsigned long)margin);
            }
        }
        if(clip_only){
            if(gate_enabled)r106_clip::phase=&clip_joins;
            r106_clip::tracing=gate_stats;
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

    class render_scope {
    public:
        explicit render_scope(detached_sound *owner):sound(owner&&owner->gate_enabled&&!owner->clip_only?owner:nullptr){
            if(sound)sound->render_phase.fetch_add(1,std::memory_order_release);
        }
        ~render_scope(){finish();}
        render_scope(const render_scope &)=delete;
        render_scope &operator=(const render_scope &)=delete;
        void finish(){
            if(!sound)return;
            sound->render_phase.fetch_add(1,std::memory_order_release);
            sound->wake_gate();
            sound=nullptr;
        }
    private:
        detached_sound *sound;
    };

    bool submit(const std::vector<model2a::timed_midi_byte> &events)
    {
        {
            std::unique_lock lock(mutex);
            if(gate_enabled&&queue.size()>=maximum_queue){
                interrupt_gate();
                space_ready.wait(lock,[&]{return failed||closing||queue.size()<maximum_queue;});
            }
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
            if(gate_enabled&&queue.size()>=2)interrupt_gate();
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
        if(gate_enabled){
            if(clip_only){
                clip_shutdown.store(true,std::memory_order_release);
                clip_joins.fetch_add(1,std::memory_order_release);
                syscall(SYS_futex,&clip_joins,FUTEX_WAKE_PRIVATE,1,nullptr,nullptr,0);
            }else interrupt_gate();
        }
        space_ready.notify_all();
        if (worker.joinable()) worker.join();
        if(clip_only){
            r106_clip::phase=nullptr;
            r106_clip::tracing=false;
        }
        return !failed;
    }

    void report() const
    {
        std::fprintf(stderr, "Detached sound: %llu ticks, %llu MIDI bytes, %llu generated frames, %llu submitted frames, %llu underruns, %llu errors, %llu dropped ticks\n",
            (unsigned long long)processed, (unsigned long long)midi_bytes, (unsigned long long)generated,
            (unsigned long long)speaker.submitted, (unsigned long long)speaker.underruns,
            (unsigned long long)speaker.errors, (unsigned long long)rejected);
        for(const auto &clip:r106_clip::records)
            std::fprintf(stderr,"R106CL %llu %lld %lld\n",(unsigned long long)clip.tick,
                (long long)clip.begin,(long long)clip.end);
        for(size_t i=0;i<clip_sound.size();++i){
            const auto &row=clip_sound[i];
            std::fprintf(stderr,"R106S %zu %lld %lld %lld\n",i+1,
                (long long)row[0],(long long)row[1],(long long)row[2]);
        }
        for(size_t i=0;i<delay_samples.size();++i)
            std::fprintf(stderr,"R106MIN %zu %ld\n",i+1,(long)delay_samples[i]);
        for(size_t i=0;i<join_reasons.size();++i)
            std::fprintf(stderr,"R106JOIN %zu %u\n",i+1,unsigned(join_reasons[i]));
        for(size_t i=0;i<gate_records.size();++i){
            const auto &r=gate_records[i];
            std::fprintf(stderr,"R106 tick %zu %lld %ld %ld\n",i+1,
                (long long)r.wait_ns,(long)r.before,(long)r.after);
        }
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
    struct gate_observation {int64_t wait_ns; snd_pcm_sframes_t before,after;};
    static_assert(std::atomic<uint32_t>::is_always_lock_free&&sizeof(std::atomic<uint32_t>)==4);
    alignas(4) std::atomic<uint32_t> render_phase{0};
    const bool gate_requested=std::getenv("DAYTONA_R106_GATE")!=nullptr;
    const bool gate_stats=std::getenv("DAYTONA_R106_STATS")!=nullptr;
    const bool clip_only=std::getenv("DAYTONA_R106_CLIP_ONLY")!=nullptr;
    std::vector<std::array<int64_t,3>> clip_sound;
    alignas(4) std::atomic<uint32_t> clip_joins{0};
    std::atomic<bool> clip_shutdown{false};
    enum class join_reason : unsigned {control,joined,below_margin,unavailable,shutdown,time_cap};
    std::vector<join_reason> join_reasons;
    const bool delay_summary=std::getenv("DAYTONA_R106_DELAY_SUMMARY")!=nullptr;
    std::vector<snd_pcm_sframes_t> delay_samples;


    const bool robust_clip_gate=std::getenv("DAYTONA_R137_ROBUST_GATE")!=nullptr;
    struct pcm_delay_anchor {
        int64_t ns=0,nanoframes=0;
        uint64_t written=0,epoch=0;
        bool running=false;
    } delay_anchor;

    int64_t conservative_delay(snd_pcm_sframes_t driver,std::chrono::steady_clock::time_point at){
        if(driver<0){delay_anchor={};return driver;}
        constexpr int64_t unit=1000000000;
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(at.time_since_epoch()).count();
        const bool running=speaker.playback_state()==SND_PCM_STATE_RUNNING;
        const int64_t reported=int64_t(driver)*unit;
        int64_t estimate=reported;
        if(delay_anchor.ns&&delay_anchor.epoch==speaker.recovery_epoch&&delay_anchor.running&&running){
            const int64_t elapsed=std::max<int64_t>(0,ns-delay_anchor.ns);
            const int64_t written=int64_t(speaker.submitted-delay_anchor.written)*unit;
            const int64_t drained=elapsed*speaker.rate();
            estimate=std::clamp<int64_t>(delay_anchor.nanoframes+written-drained,0,
                                          int64_t(speaker.buffer())*unit);
        }
        const auto conservative=std::min(reported,estimate);
        // Carry fractional frames from one delay sample to the next.
        delay_anchor={ns,conservative,speaker.submitted,speaker.recovery_epoch,running};
        return conservative/unit;
    }

    void wait_for_clip_join(){
        using clock=std::chrono::steady_clock;
        using ns=std::chrono::nanoseconds;
        const auto started=clock::now();
        const uint32_t observed=clip_joins.load(std::memory_order_acquire);
        const auto before=speaker.queued_frames();
        auto after=before;
        int64_t effective=robust_clip_gate?conservative_delay(before,clock::now()):before;
        auto reason=join_reason::control;
        const auto cap=started+ns(17384000);
        if(gate_enabled){
            for(;;){
                if(clip_shutdown.load(std::memory_order_acquire)){
                    reason=join_reason::shutdown;
                    break;
                }
                if(after<0){
                    reason=join_reason::unavailable;
                    break;
                }
                if(snd_pcm_uframes_t(effective)<=margin){
                    reason=join_reason::below_margin;
                    break;
                }
                // Only accept a join that arrives while this tick is eligible.
                // A tick already synthesizing cannot claim another join.
                if(clip_joins.load(std::memory_order_acquire)!=observed){
                    reason=join_reason::joined;
                    break;
                }

                auto budget=(std::min<int64_t>(effective,speaker.buffer())-int64_t(margin))
                    *1000000000/speaker.rate();
                if(robust_clip_gate){
                    const auto remaining=std::chrono::duration_cast<ns>(cap-clock::now()).count();
                    if(remaining<=0){reason=join_reason::time_cap;break;}
                    budget=std::min(budget,remaining);
                }
                const timespec timeout{time_t(budget/1000000000),long(budget%1000000000)};
                syscall(SYS_futex,&clip_joins,FUTEX_WAIT_PRIVATE,observed,&timeout,nullptr,0);
                after=speaker.queued_frames();
                effective=robust_clip_gate?conservative_delay(after,clock::now()):after;
            }
        }
        if(delay_summary){
            const auto low=before<0?after:(after<0?before:std::min(before,after));
            delay_samples.push_back(low);
        }
        if(gate_stats){
            const auto waited=gate_enabled?std::chrono::duration_cast<ns>(clock::now()-started).count():0;
            gate_records.push_back({waited,before,after});
            join_reasons.push_back(reason);
        }
    }
    static int64_t sound_cpu(){
        timespec t{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
        return int64_t(t.tv_sec)*1000000000+t.tv_nsec;
    }
    bool gate_enabled=false;
    snd_pcm_uframes_t margin=0;
    std::vector<gate_observation> gate_records;
    std::condition_variable space_ready;

    void wake_gate(){
        syscall(SYS_futex,&render_phase,FUTEX_WAKE_PRIVATE,1,nullptr,nullptr,0);
    }
    void interrupt_gate(){
        // Bump the generation without changing the render-active parity.
        if(render_phase.fetch_add(2,std::memory_order_release)&1)wake_gate();
    }
    void wait_for_render(bool backlog){
        if(!audible||(!gate_enabled&&!gate_stats))return;
        using clock=std::chrono::steady_clock;
        using ns=std::chrono::nanoseconds;
        const uint32_t observed=render_phase.load(std::memory_order_acquire);
        if(!gate_stats&&(!(observed&1)||backlog))return;
        const auto start=clock::now();
        const auto before=speaker.queued_frames();
        gate_observation observation{0,before,before};
        if(gate_enabled&&(observed&1)&&!backlog&&before>0&&snd_pcm_uframes_t(before)>margin){
            const auto budget=ns((std::min<int64_t>(before,speaker.buffer())-int64_t(margin))*1000000000/speaker.rate());
            const auto deadline=start+budget;
            const auto wait_start=clock::now();
            bool waited=false;
            while(render_phase.load(std::memory_order_acquire)==observed){
                const auto remaining=std::chrono::duration_cast<ns>(deadline-clock::now()).count();
                if(remaining<=0)break;
                const timespec timeout{time_t(remaining/1000000000),long(remaining%1000000000)};
                const long result=syscall(SYS_futex,&render_phase,FUTEX_WAIT_PRIVATE,observed,&timeout,nullptr,0);
                if(result==0||errno==ETIMEDOUT||errno==EINTR)waited=true;
                if(result<0&&errno!=EINTR)break;
            }
            if(waited){
                observation.wait_ns=std::chrono::duration_cast<ns>(clock::now()-wait_start).count();
                if(gate_stats)observation.after=speaker.queued_frames();
            }
        }
        if(gate_stats)gate_records.push_back(observation);
    }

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
            task next;
            bool backlog=false;
            unsigned queued=0;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [&] { return closing || failed || pause_requested || !queue.empty(); });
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
                backlog=!queue.empty();
            }
            if(gate_enabled)space_ready.notify_one();
            if(clip_only)wait_for_clip_join();
            else wait_for_render(backlog);
            const bool starve = throttle_mod && (processed % throttle_mod) < throttle_skip;
            if (starve) ++starved;
            machine.set_throttle_68k(starve);
            const int64_t cpu_start=clip_only&&gate_stats?sound_cpu():0;
            const auto begin = clock::now();
            if (!machine.run_sound_frame(next.events)) {
                std::lock_guard lock(mutex);
                failed = true;
                ready.notify_all();
                space_ready.notify_all();
                std::fprintf(stderr, "Detached sound rejected MIDI at tick %llu\n", (unsigned long long)processed+1);
                return;
            }
            const auto synthesized = clock::now();
            if(clip_only&&gate_stats)
                clip_sound.push_back({r106_clip::ns(begin),r106_clip::ns(synthesized),sound_cpu()-cpu_start});
            const uint64_t samples = machine.m_audio_out.size()/2;
            const uint64_t underruns_before = speaker.underruns;
            if (audible) speaker.write_direct(machine.m_audio_out,queued);
            if (trace_underruns && speaker.underruns != underruns_before)
                std::fprintf(stderr, "UNDERRUN tick %llu game %llu\n",
                    (unsigned long long)(processed+1), (unsigned long long)machine.frame_number());
            const auto written = clock::now();
            machine.m_audio_out.clear();
            ++processed;
            midi_bytes += next.events.size();
            generated += samples;
            if (trace) {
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
    // Per-underrun trace (VF2_TRACE_UNDERRUNS): print the sound tick and the game
    // frame each time the device write runs dry, so an acceptance run can name
    // the frames instead of only counting them.
    const bool trace_underruns=std::getenv("VF2_TRACE_UNDERRUNS")!=nullptr;
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<task> queue;
    bool failed = false, closing = false, pause_requested=false, parked=false;
    uint64_t processed = 0, midi_bytes = 0, generated = 0, cycles_at_start = 0, pc_total = 0, rejected = 0, starved = 0;
    size_t throttle_skip = 0, throttle_mod = 0;
    std::vector<uint64_t> pc_hits;
    std::thread worker;
};
#else
#include "acm_vf2_audio.h"
#endif
}
#ifndef MODEL2_ORIGINAL
// The stock menu sets the panel up before launching a game; record what it
// gave us. Read-only: this frontend never writes the framebuffer or disp sysfs.
static void log_fb_mode(){
    auto slurp=[](const char *path){
        std::string text;
        int fd=open(path,O_RDONLY);
        if(fd>=0){
            char buf[256];
            const ssize_t n=read(fd,buf,sizeof buf-1);
            close(fd);
            if(n>0){
                buf[n]=0;
                for(ssize_t i=0;i<n;i++)if(buf[i]=='\n')buf[i]=' ';
                text.assign(buf,size_t(n));
            }
        }
        return text;
    };
    std::fprintf(stderr,"fb0: virtual_size=%s stride=%s mode=%s modes=%s\n",
        slurp("/sys/class/graphics/fb0/virtual_size").c_str(),
        slurp("/sys/class/graphics/fb0/stride").c_str(),
        slurp("/sys/class/graphics/fb0/mode").c_str(),
        slurp("/sys/class/graphics/fb0/modes").c_str());
}
// The stock menu and the game talk over the -d socket one byte at a time:
// low nibble = command (0 pause, 1 reset, 2 save, 3 load, 8 display,
// 15 none), high nibble = argument or reply status. 0x00 is the pause /
// menu request from either side. Phase 1 only records what the menu sends,
// so the pause overlay can be implemented without guessing at the wire
// format; nothing is written back yet.
static int stock_pause_fd=-1;
static void poll_stock_menu(){
    if(stock_pause_fd<0)return;
    unsigned char cmd=0;
    ssize_t n=read(stock_pause_fd,&cmd,1);
    if(n==1)std::fprintf(stderr,"stock: menu command 0x%02x\n",cmd);
    else if(n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)
        std::fprintf(stderr,"stock: menu command read errno=%d\n",errno);
}
#endif

#ifndef MODEL2_ORIGINAL
extern "C" int vf2_display_pace_period_ns() __attribute__((weak));
extern "C" void vf2_mark_simulation_thread_creation(int) __attribute__((weak));
#endif

int main(int argc,char **argv){
    if(const char *receipt=std::getenv("ACM_EXIT_RECEIPT")){
        static const char *const path=receipt;
        std::atexit([]{
            const char *cause=stop_signal?"signal":
                stop_cause==game_stop::chord?"quit-chord":
                stop_cause==game_stop::escape?"escape":
                stop_cause==game_stop::power?"power-switch":"normal-exit";
            std::fprintf(stderr,"ACM_GAME_EXIT cause=%s signal=%d\n",cause,int(stop_signal));
            if(FILE *file=std::fopen(path,"w")){
                std::fprintf(file,"%s %d\n",cause,int(stop_signal));
                std::fclose(file);
            }
        });
    }
    arm_cpu_samples cpu_samples;
    std::string rom,capture,scriptpath,load_state_path,save_state_path,detached_audio;bool slot_resume=false,slot_record=false;bool headless=false,mute=false,probe=false,uncapped=false,release_rom=false,release_state=false,no_sound_board=false,simulation_only=false,graphics_only=false;uint64_t frames=0,report_every=300;int rotate=0;unsigned draw_count=1,draw_period=1;
    std::vector<unsigned long long> capture_frames;
#ifdef MODEL2_ORIGINAL
    std::string nvram_path;
    std::string coverage_path;
    std::string audio_capture_path;
    bool adaptive_draw=false;
#endif
    for(int i=1;i<argc;i++){
        std::string a=argv[i];auto next=[&](){if(i+1>=argc){std::fprintf(stderr,"Missing value after %s\n",a.c_str());std::exit(2);}return argv[++i];};
#ifdef MODEL2_ORIGINAL
        if(a=="--nvram"){nvram_path=next();continue;}
        if(a=="--i960-coverage"){coverage_path=next();continue;}
        if(a=="--audio-capture"){audio_capture_path=next();continue;}
        if(a=="--adaptive-draw"){adaptive_draw=true;continue;}
#endif
        if(a=="--headless")headless=true;else if(a=="--mute")mute=true;else if(a=="--probe")probe=true;else if(a=="--uncapped")uncapped=true;
        else if(a=="--detached-audio")detached_audio=next();
        else if(a=="--release-rom")release_rom=true;
        else if(a=="--release-state")release_state=true;
        else if(a=="--no-sound-board"){no_sound_board=true;mute=true;}
        else if(a=="--load-state")load_state_path=next();else if(a=="--save-state")save_state_path=next();
        else if(a=="--resume-slot"){load_state_path=next();slot_resume=true;}
        else if(a=="--record-slot"){save_state_path=next();slot_record=true;}
        else if(a=="--draw-cadence"){
            const std::string value=next();
            if(value.size()!=3||value[1]!='/'||value[0]<'1'||value[2]>'8'||value[0]>=value[2]){
                std::fprintf(stderr,"--draw-cadence expects D/N, with 1 <= D < N <= 8\n");return 2;
            }
            draw_count=unsigned(value[0]-'0');draw_period=unsigned(value[2]-'0');
        }
        else if(a=="--report-every")report_every=std::max(1ull,std::strtoull(next(),nullptr,10));
        else if(a=="--simulation-only"){simulation_only=true;mute=true;uncapped=true;}
        else if(a=="--graphics-only"){graphics_only=true;mute=true;uncapped=true;}
        else if(a=="--frames")frames=strtoull(next(),nullptr,10);else if(a=="--capture")capture=next();else if(a=="--capture-frames"){std::string v=next();size_t p=0;for(;;){size_t c=v.find(',',p);std::string tok=v.substr(p,c==std::string::npos?std::string::npos:c-p);if(!tok.empty())capture_frames.push_back(std::strtoull(tok.c_str(),nullptr,10));if(c==std::string::npos)break;p=c+1;}}else if(a=="--script")scriptpath=next();else if(a=="--rotate")rotate=atoi(next());
#ifdef MODEL2_ORIGINAL
        else if(rom.empty()&&a[0]!='-')rom=a;else{std::fprintf(stderr,"Unknown argument %s\n",a.c_str());return 2;}
#else
        else if(a=="-b"||a=="--rom-name"){next();}
        else if(a=="-o"||a=="--display"){const std::string v=next();
            // The stock menu passes either the lcd_para word or its value.
            if(v=="lcd"||v=="0")rotate=270;else if(v=="hdmi"||v=="1")rotate=0;}
        else if(a=="-d"||a=="--socket-fd"){stock_pause_fd=std::atoi(next());}
        else if(a=="-e"||a=="--effect"||a=="-w"||a=="--wallpaper"||a=="-s"||a=="--state"){next();}
        else if(a=="-a"||a=="--angle"){rotate=std::atoi(next());}
        else if(a=="-z"||a=="--freeze"||a=="-v"||a=="-h"||a=="--help"){}
        // Any other stock option is ignored rather than fatal: the menu owns
        // the command line and a new option must not stop the game from
        // starting. Drop a following value too, so it is not mistaken for the
        // ROM path.
        else if(rom.empty()&&a[0]!='-')rom=a;
        else{
            std::fprintf(stderr,"vf2: ignoring stock argument %s\n",a.c_str());
            if(i+1<argc&&argv[i+1][0]!='-')std::fprintf(stderr,"vf2: ignoring its value %s\n",argv[++i]);
        }
#endif
    }
#ifndef MODEL2_ORIGINAL
    log_fb_mode();
    if(stock_pause_fd>=0){
        int fl=fcntl(stock_pause_fd,F_GETFL,0);
        if(fl>=0)fcntl(stock_pause_fd,F_SETFL,fl|O_NONBLOCK);
        std::fprintf(stderr,"stock: menu command fd %d left open (non-blocking read)\n",stock_pause_fd);
    }
#endif
#ifdef MODEL2_ORIGINAL
    if((rom.empty()&&!probe)||(rotate!=0&&rotate!=90&&rotate!=180&&rotate!=270)){
        std::fprintf(stderr,"usage: daytona-acm daytona.zip [--nvram FILE] [--frames N] [--capture FILE] [--script FILE] [--rotate 0|90|180|270] [--adaptive-draw] [--uncapped] [--headless]\n       daytona-acm --probe [--headless]\n");return 2;
    }
    if((slot_resume||slot_record)&&(detached_audio.empty()||!no_sound_board||release_state||std::getenv("VF2_SOUND_THROTTLE")||
            (slot_resume&&load_state_path.empty())||(slot_record&&save_state_path.empty()))){
        std::fprintf(stderr,"Slots require detached audio and a persistent checkpoint path\n");
        return slot_resume?acm_checkpoint::rejected_slot:2;
    }
    if(!load_state_path.empty()&&!save_state_path.empty()){
        std::fprintf(stderr,"Choose one checkpoint direction\n");return 2;
    }
    if(!audio_capture_path.empty()&&(no_sound_board||!detached_audio.empty())){
        std::fprintf(stderr,"Audio capture requires the inline sound board\n");return 2;
    }
    if(!coverage_path.empty()&&std::getenv("VF2_GUEST_COUNTS")){
        std::fprintf(stderr,"Choose interpreter coverage or native guest counts\n");return 2;
    }
#else
    if((rom.empty()&&!probe)||(rotate!=0&&rotate!=90&&rotate!=180&&rotate!=270)){std::fprintf(stderr,"usage: vf2-acm vf2.zip [--frames N] [--capture FILE] [--script FILE] [--rotate 0|90|180|270] [--mute] [--uncapped] [--headless]\n       vf2-acm --probe [--headless]\n");return 2;}
#endif
    if(simulation_only&&graphics_only){std::fprintf(stderr,"Choose one isolation mode\n");return 2;}
    const bool reduced_cadence=draw_count<draw_period;
#ifdef MODEL2_ORIGINAL
    const bool can_adapt=!uncapped&&!headless&&!reduced_cadence&&!graphics_only&&!simulation_only&&!probe;
    if(adaptive_draw&&!can_adapt){
        std::fprintf(stderr,"--adaptive-draw requires paced gameplay without a fixed draw cadence\n");return 2;
    }
    adaptive_draw=adaptive_draw||(can_adapt&&std::getenv("DAYTONA_ADAPTIVE_DRAW"));
    if(adaptive_draw)std::fprintf(stderr,"Adaptive drawing enabled\n");
#endif
    if(reduced_cadence&&(graphics_only||simulation_only||probe)){
        std::fprintf(stderr,"--draw-cadence requires normal gameplay\n");return 2;
    }
    // A checkpoint resumes at its saved frame, so --frames is an absolute end:
    // allow a bounded in-race window after a load, not just a cold boot.
    if(std::getenv("VF2_GUEST_COUNTS")&&(!frames||(frames>1200&&load_state_path.empty()))){std::fprintf(stderr,"Guest counting requires 1..1200 frames\n");return 2;}
    // Experiment only: the pipeline and the checkpoint loader were written with the
    // sound board held. The board's 68000/SCSP run on the simulation side and the host
    // only reads m_audio_out after the simulation job is joined, so enabling both is
    // safe for a timing measurement; a checkpoint does not carry the board's state, so
    // the sound will not be phase-accurate after a load.
    const bool audio_experiment=std::getenv("VF2_AUDIO_EXPERIMENT")!=nullptr;
    const bool pipeline=(std::getenv("VF2_PIPELINE")||std::getenv("VF2_PIPELINE_RENDER"))&&!simulation_only&&!graphics_only;
    const bool snapshot_render=pipeline&&std::getenv("VF2_PIPELINE_RENDER");
    const bool camera_packets=std::getenv("VF2_CAMERA_PACKETS")!=nullptr;
    if(camera_packets&&!snapshot_render&&!simulation_only){std::fprintf(stderr,"Camera packets require snapshot rendering\n");return 2;}
    const bool canvas=(std::getenv("VF2_GPU_CANVAS")||vf2_render_target_size().w!=496||
        vf2_render_target_size().h!=384)&&!simulation_only;
    if(pipeline&&!no_sound_board&&!audio_experiment){std::fprintf(stderr,"Experimental pipeline requires --no-sound-board\n");return 2;}
    const bool slot_fixture=(slot_record||slot_resume)&&simulation_only&&headless&&detached_audio=="muted";
    if(!detached_audio.empty()&&((!slot_fixture&&(!pipeline||!snapshot_render||headless))||!no_sound_board||
            (!save_state_path.empty()&&!slot_record)||
            (detached_audio!="muted"&&detached_audio!="speaker"))){
        std::fprintf(stderr,"Detached audio requires snapshot pipelining with the main sound board held\n");
        return 2;
    }
    // A checkpoint carries no sound state, so the worker's board starts from
    // power-on while the loaded game is mid-fight: the sound phase is not
    // continuous with the game. Timing comparisons are still valid (that is
    // what the qualification runs measure); waveform identity against an
    // integrated board is not.
    if(!detached_audio.empty()&&!load_state_path.empty()&&!slot_resume)
        std::fprintf(stderr,"Detached audio: worker board starts from power-on; the checkpoint carries no sound state\n");
    std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
    vf2_egl_context egl;if(!vf2_mali::initialize([&]{return egl.open(headless);})){std::fprintf(stderr,"EGL initialization failed: %x\n",eglGetError());return 1;}
    const bool queued_gpu=std::getenv("VF2_GPU_QUEUE")&&!simulation_only;
    const bool post_swap_fence=queued_gpu&&!headless&&
        !std::getenv("VF2_DE_ACTIVE")&&std::getenv("VF2_POST_SWAP_FENCE");
    const int simulation_core=std::getenv("VF2_SIM_CPU")?std::atoi(std::getenv("VF2_SIM_CPU")):-1;
    // Pinning the simulation to a core the render threads cannot use isolates it
    // (sim p95 17.18 vs 17.65) but costs the render pipeline a core, which is
    // worse for the frame interval. VF2_SIM_CPU_SHARE keeps the core in the
    // render set and relies on VF2_SIM_PRIO instead: the simulation runs FIFO
    // and always wins on its core, while the render threads use whatever the
    // simulation leaves idle.
    const bool simulation_share=std::getenv("VF2_SIM_CPU_SHARE")!=nullptr;
    const int simulation_prio=std::getenv("VF2_SIM_PRIO")?std::atoi(std::getenv("VF2_SIM_PRIO")):-1;
    if(simulation_core>=0){
        cpu_set_t render_set;
        if(!pipeline||simulation_core>=CPU_SETSIZE||sched_getaffinity(0,sizeof(render_set),&render_set)||!CPU_ISSET(simulation_core,&render_set))return 2;
        if(!simulation_share)CPU_CLR(simulation_core,&render_set);
        if(!CPU_COUNT(&render_set)||sched_setaffinity(0,sizeof(render_set),&render_set)){std::perror("render CPU affinity");return 1;}
    }
    if(!detached_audio.empty()&&std::getenv("VF2_SOUND_CPU")){
        // The board is a whole-core job: give it the core outright. The main
        // process (simulation, render threads, ALSA writer) stays off it so a
        // heavy combat frame cannot preempt the 68000 into a late tick.
        // VF2_SOUND_CPU_SHARE=1 skips that exclusion: the worker keeps the core
        // pinned at FIFO priority, and the main process may use whatever the
        // worker leaves idle (notably the blocking ALSA write).
        const bool share=std::getenv("VF2_SOUND_CPU_SHARE")!=nullptr;
        cpu_set_t main_set;
        const int sound_core=std::atoi(std::getenv("VF2_SOUND_CPU"));
        if(!sched_getaffinity(0,sizeof(main_set),&main_set)){
            if(!share)CPU_CLR(sound_core,&main_set);
            if(!CPU_COUNT(&main_set)||sched_setaffinity(0,sizeof(main_set),&main_set))std::perror("main CPU affinity");
            std::fprintf(stderr,"Main process cores: %d%s\n",CPU_COUNT(&main_set),share?" (shared with sound)":" (sound core excluded)");
        }
    }
    if(queued_gpu&&(!snapshot_render||!canvas)){std::fprintf(stderr,"Bounded GPU queue requires snapshot render pipeline and canvas\n");return 2;}
    std::vector<atlas_state_recipe> state_prewarm;
    std::vector<atlas_preload_progress> preload_progress;
    std::vector<uint64_t> state_keys;
    if(const char *plan=std::getenv("VF2_ATLAS_STATE_PLAN")){
        if(!queued_gpu||!read_atlas_state_plan(plan,state_prewarm)){
            std::fprintf(stderr,"Invalid atlas state plan or renderer mode\n");return 2;
        }
        preload_progress.resize(state_prewarm.size());
        std::fprintf(stderr,"Atlas preload plan ready: %zu selections\n",state_prewarm.size());
    }
    std::array<std::vector<uint64_t>,3> daytona_atlas_bank;
#ifdef MODEL2_ORIGINAL
    const char *daytona_preload=std::getenv("DAYTONA_ATLAS_PRELOAD");
    bool r165_enabled=daytona_preload&&std::strcmp(daytona_preload,"1")==0;
    if(daytona_preload&&!r165_enabled&&std::strcmp(daytona_preload,"0")){
        std::fprintf(stderr,"DAYTONA_ATLAS_PRELOAD expects 0 or 1\n");return 2;
    }
    if(r165_enabled&&(!queued_gpu||!daytona_read_atlas_bank(std::getenv("DAYTONA_ATLAS_BANK"),daytona_atlas_bank))){
        std::fprintf(stderr,"Daytona ordered atlas preload disabled: queued renderer and valid bank required\n");
        r165_enabled=false;
    }
    if(r165_enabled)std::fprintf(stderr,"Daytona ordered atlas preload enabled\n");
#else
    constexpr bool r165_enabled=false;
#endif
    const bool r165_trace=std::getenv("DAYTONA_R165_LIVE_TRACE")!=nullptr;
    int r165_last_gate=-1, r165_last_course=-1;
    size_t r165_cursor=0, r165_total_warmed=0;
    bool r165_suspend=false;
    render_timing timing;
    if(timing.serialized&&!timing.enabled){std::fprintf(stderr,"Serialized GPU passes require render-stage timing\n");return 2;}
    gpu_frame_queue gpu_queue;
    if(queued_gpu&&!gpu_queue.open()){std::fprintf(stderr,"Bounded GPU queue requires EGL/GL fence extensions\n");return 1;}
    std::fprintf(stderr,"EGL surface %dx%d; GPU %s; %s\n",egl.width,egl.height,glGetString(GL_RENDERER),glGetString(GL_VERSION));
    auto gpu=gpu3d_create_gles2();if(!gpu){std::fprintf(stderr,"GLES2 renderer initialization failed\n");return 1;}
    if(probe){
        GLint range[2]={},precision=0,units=0,texture_size=0;
        glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER,GL_HIGH_FLOAT,range,&precision);
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&units);glGetIntegerv(GL_MAX_TEXTURE_SIZE,&texture_size);
        std::fprintf(stderr,"Fragment highp: %d bits, range %d..%d; texture units %d, max size %d\n",precision,range[0],range[1],units,texture_size);
        std::fprintf(stderr,"Extensions: %s\n%s ready\n",glGetString(GL_EXTENSIONS),gpu->name());return 0;
    }
    if(!gpu->make_targets(vf2_render_target_size().w,vf2_render_target_size().h,1))return 1;
    std::unique_ptr<gpu2d> tile_gpu;
    if(std::getenv("VF2_GPU2D")||canvas){tile_gpu=gpu2d_create_gles2();if(!tile_gpu){std::fprintf(stderr,"GPU tile renderer initialization failed\n");return 1;}}
    compositor display;if(!display.init())return 1;
#ifdef MODEL2_ORIGINAL
    auto roms=romset::load_daytona(rom);
#else
    auto roms=romset::load(rom);
#endif
    if(!roms.ok){std::fprintf(stderr,"%s\n",roms.error.c_str());return 1;}
    if(release_rom){
        // The uploaded ZIP occupies unreclaimable initramfs memory in addition
        // to the decoded regions. Release only an explicitly temporary copy.
        if((rom.rfind("/run/",0)!=0&&rom.rfind("/tmp/",0)!=0)||rom.find("..")!=std::string::npos){std::fprintf(stderr,"--release-rom requires a /run/ or /tmp/ path\n");return 2;}
        if(unlink(rom.c_str())){std::perror("release RAM ROM");return 1;}
        std::fprintf(stderr,"Released temporary ROM archive after decoding\n");
    }
    const char *frame_trace_path=std::getenv("VF2_FRAME_TRACE");
    const bool trace_sim_waits=frame_trace_path&&std::getenv("VF2_TRACE_SIM_WAITS");
    const bool tgp_state_probe=std::getenv("VF2_TGP_STATE_PROBE")!=nullptr;
    // Probe only: a sampler window per frame instead of one per report block.
    const bool sample_each_frame=std::getenv("VF2_CPU_SAMPLE_EACH_FRAME")!=nullptr;
    acm_audio_telemetry audio_telemetry(std::getenv("ACM_AUDIO_RECEIPT"));
    std::unique_ptr<detached_sound> detached;
#ifdef MODEL2_ORIGINAL
    model2a machine(std::move(roms),coverage_path.empty());
    machine.configure_standalone_cabinet();
    if(!nvram_path.empty()&&!cabinet_nvram(machine,nvram_path,false))return 1;
    if(!std::getenv("DAYTONA_RAW_COLORS")&&machine.configure_twin_display_curve())
        std::fprintf(stderr,"Daytona Twin CRT color ramp correction enabled\n");
    std::set<std::pair<u32,u32>> coverage;
    u32 last_pc=0;
    if(!coverage_path.empty())machine.on_instruction=[&](u32 pc){
        if(last_pc!=pc&&last_pc+4!=pc&&pc<i960rec::runtime::LIMIT){
            const auto op=i960rec::decode(last_pc,[&](u32 addr){return machine.peek32(addr);});
            if(op.k!=i960rec::kind::ret&&pc!=last_pc+u32(op.len)&&(!op.has_target||pc!=op.target))
                coverage.emplace(last_pc,pc);
        }
        last_pc=pc;
    };
#else
    const char *rom_dedup=std::getenv("VF2_ROM_DEDUP");
    model2a machine(std::move(roms),true,!rom_dedup||std::strcmp(rom_dedup,"0")!=0);
#endif
    if(!detached_audio.empty()){
        // The sound board is the only reader of these two regions (snd_bus and
        // sound_reset), and the main machine runs with its board held. Move
        // them out after the constructor has hashed the full set (checkpoint
        // headers validate that hash) rather than copying them: a second copy
        // is 8.5 MB, which on a 245 MB device is the difference between
        // running and the OOM killer.
        romset::result sound_roms=machine.take_sound_regions();
        detached=std::make_unique<detached_sound>(std::move(sound_roms),detached_audio=="speaker",frame_trace_path,frames);
        if(!slot_resume&&!detached->start())return 1;
    }
    machine.release_unused_roms();machine.set_sound(!no_sound_board);
    // Match the desktop frontend: schedule UART byte arrivals rather than a
    // million idle clock events per emulated second. The bit-level mode is
    // retained by vf2run for exact reference validation.
#ifdef MODEL2_ORIGINAL
    machine.set_byte_link(!std::getenv("DAYTONA_BIT_UART"));
#else
    machine.set_byte_link(true);
#endif
    machine.reset();machine.defer_3d(true);
    if(camera_packets&&!machine.video().camera_packets(true)){std::fprintf(stderr,"Camera packets require the normal arcade camera\n");return 2;}
    if(std::getenv("VF2_GEOMETRY_WORKER")&&!machine.video().geometry_jobs(geometry_execution::worker)){std::fprintf(stderr,"Geometry worker requires camera packets\n");return 2;}
    const bool sample_geometry=std::getenv("VF2_CPU_SAMPLES_GEOMETRY")!=nullptr;
    if(sample_geometry&&!machine.video().observe_geometry_worker([&]{
        if(!cpu_samples.start_thread())std::abort();
    })){
        std::fprintf(stderr,"Geometry profiling requires the geometry worker\n");return 2;
    }
#ifdef MODEL2_ORIGINAL
    if(coverage_path.empty()&&!machine.recompiled()){
#else
    if(!machine.recompiled()){
#endif
        std::fprintf(stderr,"Native i960 compilation failed\n");return 1;
    }
    if((!load_state_path.empty()||!save_state_path.empty())&&!no_sound_board&&!audio_experiment){std::fprintf(stderr,"Checkpoint tests require --no-sound-board\n");return 2;}
    if(!load_state_path.empty()){
        std::string error;
        const bool loaded=slot_resume?
            acm_slot_checkpoint::load(machine,detached->sound_board(),load_state_path,error):
            acm_checkpoint::load(machine,load_state_path,error);
        if(!loaded){
            std::fprintf(stderr,"%s\n",error.c_str());
            return slot_resume?acm_checkpoint::rejected_slot:1;
        }
        if(slot_resume&&!detached->start())return 1;
        std::fprintf(stderr,"Sound board at load: 68000 %llu cycles\n",(unsigned long long)machine.sound_68k_cycles());
        if(std::getenv("VF2_CHECK_LOADHASH")){
            // Re-serialize the in-memory state: if this equals the checkpoint's
            // own core hash, the load landed every byte and any divergence is in
            // runtime state the format never carried.
            std::vector<uint8_t> st;machine.save_state(st);
            std::fprintf(stderr,"LOADHASH core %016llx work %016llx\n",
                (unsigned long long)m2::state_hash(st.data()+model2a::STATE_HEADER,st.size()-model2a::STATE_HEADER),
                (unsigned long long)m2::state_hash(machine.workram().data(),machine.workram().size()));
        }
        if(release_state){
            if((load_state_path.rfind("/run/",0)!=0&&load_state_path.rfind("/tmp/",0)!=0)||load_state_path.find("..")!=std::string::npos){std::fprintf(stderr,"--release-state requires a temporary path\n");return 2;}
            if(unlink(load_state_path.c_str())){std::perror("release checkpoint");return 1;}
        }
        // Frames run here before the render pipeline is attached are simulated but
        // not drawn, which lets deferred pictures and RAM-change handling differ
        // from a continuous run. Zero warm-up starts the loop on the frame after
        // the save so every frame goes through the normal drawn path.
        int warm_up=0;
        if(!slot_resume){
            const char *value=std::getenv("VF2_CHECK_WARMUP");
            warm_up=value?std::atoi(value):3;
        }
        for(int i=0;i<warm_up;i++)machine.run_frame();
        std::fprintf(stderr,"Resumed checkpoint at game frame %llu (warm-up %d)\n",(unsigned long long)machine.frame_number(),warm_up);
    }
    const auto &native=machine.native_stats();std::fprintf(stderr,"i960 native: %zu functions, %zu instructions, %zu bytes\n",native.functions,native.instructions,native.code_bytes);
    std::fprintf(stderr,"TGP: %s\n",machine.tgp().precompiled()?"precompiled instruction handlers":"interpreter");
    controls input;audio sound;if(!mute&&!headless)sound.open();
    input.pause_enabled=std::getenv("ACM_PAUSE_MENU")&&detached&&!headless&&!simulation_only&&!graphics_only;
    const char *pause_directory=std::getenv("ACM_PAUSE_SAVEDIR");
    const std::string save_dir=pause_directory?pause_directory:"";
    int pause_exit=0;
    auto pause_receipt=[](const char *phase,uint64_t frame){
        long mapped=0,resident=0;
        if(auto *status=std::fopen("/proc/self/statm","r")){
            if(std::fscanf(status,"%ld %ld",&mapped,&resident)!=2)resident=0;
            std::fclose(status);
        }
        rusage usage{};
        getrusage(RUSAGE_SELF,&usage);
        std::fprintf(stderr,"ACM_PAUSE %s frame=%llu rss_kib=%ld peak_kib=%ld\n",phase,
            (unsigned long long)frame,resident*sysconf(_SC_PAGESIZE)/1024,usage.ru_maxrss);
    };
    input_script script;std::string error;if(!scriptpath.empty()&&!script.load(scriptpath,error)){std::fprintf(stderr,"%s\n",error.c_str());return 1;}
    using clock=std::chrono::steady_clock;
    auto milliseconds=[](clock::time_point start){return std::chrono::duration<double,std::milli>(clock::now()-start).count();};
    double tile_prepare_ms=0,scene_capture_ms=0,parts_ms=0,packet_prepare_ms=0,submit_ms=0;
    std::vector<gpu3d_poly> polygons;gpu3d_rams rams{};
    gpu3d_projected_stream projected;
    uint64_t projected_frames=0,projected_fallbacks=0,projected_bytes=0,full_projected_bytes=0;
    gpu3d_snapshot snapshot;bool snapshot_pending=false;
    const bool share_camera_colors=snapshot_render&&std::getenv("VF2_SHARED_CAMERA_COLORS");
    uint64_t shared_color_frames=0;
    gpu3d_geometry_frame camera_scene;bool camera_pending=false;double camera_prepare_ms=0;
    const bool draw_mesh=std::getenv("VF2_MESH_RENDER")!=nullptr;
    const bool check_mesh_handoff=std::getenv("VF2_MESH_HANDOFF")!=nullptr;
    const bool use_projected_stream=std::getenv("VF2_PROJECTED_STREAM")&&queued_gpu&&camera_packets&&!draw_mesh&&!check_mesh_handoff;
    uint64_t mesh_frames=0,mesh_vertices=0,mesh_polygons=0,mesh_fallbacks=0,mesh_projected=0;
    auto verify_mesh_handoff=[&](){
        if(!camera_scene.compact||camera_scene.mesh_polygons.size()!=camera_scene.compact_polygons.size())
            return false;
        for(size_t i=0;i<camera_scene.mesh_polygons.size();++i){
            const auto &mesh=camera_scene.mesh_polygons[i];
            if(mesh.object==gpu3d_mesh_polygon::invalid){++mesh_fallbacks;continue;}
            if(mesh.object>=camera_scene.mesh_objects.size())return false;
            const auto &object=camera_scene.mesh_objects[mesh.object];
            const auto &camera=camera_scene.compact_polygons[i];
            const geometry_math::matrix3x4 transform(object.matrix.data(),false);
            for(unsigned v=0;v<camera.n;++v){
                auto vertex=mesh.position[v];
                transform.apply(vertex[0],vertex[1],vertex[2],true);
                vertex[0]*=object.focus[0];
                vertex[1]*=object.focus[1];
                for(unsigned axis=0;axis<3;++axis){
                    if((std::bit_cast<uint32_t>(vertex[axis])&0xffffff00u)!=
                        std::bit_cast<uint32_t>(camera.position[v][axis])){
                        std::fprintf(stderr,"Mesh handoff mismatch object %x polygon %u vertex %u axis %u\n",
                            object.address,mesh.ordinal,v,axis);
                        return false;
                    }
                }
                ++mesh_vertices;
            }
            ++mesh_polygons;
        }
        ++mesh_frames;
        return true;
    };
    bool canvas_ready=false,canvas_drawn=false;
    // R15: the slot whose 3D target holds the canvas being presented. A repeat
    // frame keeps the previous drawn slot instead of its own.
    int canvas_slot=0;
    // Render-skip (VF2_SKIP_REPEAT_FRAMES): when every render input counter is
    // unchanged from the last presented frame, present its canvas again instead
    // of preparing and submitting the same scene. The counters are read after
    // the simulation joins and before the next one launches.
    model2a::render_inputs presented_inputs{};
    bool have_presented_inputs=false,presented_canvas=false,presented_separate=false;
    uint64_t repeated_frames=0;
#ifndef MODEL2_ORIGINAL
    const bool compact_canvas_pass=std::getenv("VF2_COMPACT_CANVAS_PASS")!=nullptr;
#else
    constexpr bool compact_canvas_pass=false;
#endif
    auto layers=[&](gpu3d_frame &frame){
        if(!canvas_ready)return;
        frame.layers=tile_gpu.get();
        frame.underlay=[](void *p,bool clear_depth){auto *tiles=static_cast<gpu2d*>(p);return tiles->paint(0,0,true,true,clear_depth)&&tiles->paint(1,0,true,false);};
        frame.overlay=[](void *p){return static_cast<gpu2d*>(p)->paint(2,0,true,false);};
    };
    // Probe only (VF2_SIM_GAP): the serial window between the end of the
    // simulation job and the launch of the next one, per frame, in ns since
    // gap_origin (a fixed point; only differences are used). ss/se are written
    // by the simulation thread, the rest by the main thread; one line per
    // drawn frame is printed at the end of the tick.
    const bool sim_gap_trace=std::getenv("VF2_SIM_GAP")!=nullptr;
    const auto gap_origin=clock::now();
    auto gap_since=[&](clock::time_point t){return std::chrono::duration_cast<std::chrono::nanoseconds>(t-gap_origin).count();};
    int64_t gap_ss=0,gap_se=0,gap_ss_tick=-1;
    struct sim_gap_row{long long tick=0,fs=0,ss=0,se=0,jn=0,ps=0,pe=0,cs=0,ce=0,nx=0,sw=0;};
    sim_gap_row gap_row;
    model2a::gpu3d_hook hook=[&](model2_video &video,int picture){
        const auto start=clock::now();
        if(sim_gap_trace)gap_row.cs=gap_since(start);
        video.gpu_rams(rams);
        if(share_camera_colors)snapshot.capture(rams);
        camera_pending=video.capture_camera_picture(picture,camera_scene,
            share_camera_colors?&snapshot.rams():nullptr);
        if(!camera_pending)video.export_picture(picture,polygons);
        if(snapshot_render){
            if(share_camera_colors)shared_color_frames+=camera_pending&&camera_scene.has_shared_compact();
            else snapshot.capture(rams);
            if(sim_gap_trace)gap_row.ce=gap_since(clock::now());
            snapshot_pending=true;scene_capture_ms+=milliseconds(start);return true;
        }
        gpu->set_rams(rams);
        gpu3d_frame frame;frame.w=vf2_render_target_size().w;frame.h=vf2_render_target_size().h;layers(frame);
        bool ok=gpu->submit(polygons.data(),polygons.size(),frame,0);if(ok&&canvas_ready)canvas_drawn=true;return ok;
    };
    model2a::gpu2d_hook tile_hook=[&](const gpu2d_frame &frame){
        const auto start=clock::now();bool ok;
        if(canvas){canvas_ready=queued_gpu?tile_gpu->stage(frame):tile_gpu->prepare(frame);ok=canvas_ready;}
        else ok=tile_gpu->submit(frame);
        tile_prepare_ms+=milliseconds(start);return ok;
    };
#ifndef MODEL2_ORIGINAL
    const bool stock_paced=std::getenv("VF2_STOCK_HOST")&&!headless&&!uncapped&&
        !simulation_only&&!graphics_only;
    const char *skip_setting=std::getenv("VF2_FRAMESKIP");
    const bool auto_skip=stock_paced&&(!skip_setting||std::strcmp(skip_setting,"0")!=0);
    const bool stock_fixed_pacing=auto_skip;
    acm_frame_deadline frame_deadline;
    if(stock_paced)std::fprintf(stderr,"VF2 pacing: %s\n",
        auto_skip?"fixed 57.52 Hz with backlog-only frame skip":"legacy clock and draw cadence");
#else
    constexpr bool auto_skip=false;
#endif
    const bool early_tiles=std::getenv("VF2_EARLY_TILE_STAGING")&&queued_gpu&&pipeline&&
                           camera_packets&&!graphics_only&&!reduced_cadence&&!auto_skip;
    std::atomic<bool> tile_renderer_idle{false};
    auto tile_capture=model2a::vblank_tiles::unavailable;
    gpu2d_frame pending_tiles;
    uint64_t tile_descriptors=0,early_tile_frames=0,joined_tile_frames=0;
    uint64_t tile_ownership_misses=0,tile_stage_declines=0,tile_ineligible=0;
    const std::function<void()> vblank_tiles=[&]{
        if(!machine.prepare_vblank_tiles(pending_tiles)){
            ++tile_ineligible;
            return;
        }
        ++tile_descriptors;
        tile_capture=model2a::vblank_tiles::decoded;
        if(!tile_renderer_idle.load(std::memory_order_acquire)){
            ++tile_ownership_misses;
            return;
        }
        if(tile_gpu->stage(pending_tiles)){
            tile_capture=model2a::vblank_tiles::staged;
            ++early_tile_frames;
        }else ++tile_stage_declines;
    };
    if(early_tiles)machine.set_vblank_tile_hook(&vblank_tiles);
    if(simulation_only){
        if(!camera_packets)machine.video().draw_deferred();machine.set_draw_3d(false);
        std::fprintf(stderr,"Diagnostic: simulation and geometry, no rasterization or display\n");
    }
    if(graphics_only)std::fprintf(stderr,"Diagnostic: graphics only, game simulation frozen\n");
    guest_pc_profile guest_counts;guest_counts.start(machine);
    cpu_samples.reset();machine.reset_scheduler_stats();machine.video().reset_geometry_job_stats();
    if(!pipeline&&!sample_geometry&&!cpu_samples.start_thread())return 1;
    constexpr auto tick_period=std::chrono::nanoseconds(17384000);
    // Opt-in: present on the tick grid instead of at tick + work. The frame is
    // already complete when the pacing sleep starts, so moving the swap after
    // the sleep makes the interval tick_period + swap jitter instead of
    // tick_period + frame work jitter.
    const bool present_at_tick=std::getenv("VF2_PRESENT_AT_TICK")!=nullptr;
    const bool repeat_enabled=std::getenv("VF2_SKIP_REPEAT_FRAMES")!=nullptr;
    const bool repeat_trace=std::getenv("VF2_TRACE_REPEAT")!=nullptr;
    const bool trace_input_time=std::getenv("VF2_TRACE_INPUT_TIME")!=nullptr;
    const bool trace_panel_ports=std::getenv("VF2_TRACE_PANEL_PORTS")!=nullptr;
    const bool z80_slice_stats=std::getenv("VF2_Z80_SLICE_STATS")!=nullptr;
#if defined(VF2_SCHED_DIAGNOSTICS)
    const bool sched_tick_stats=std::getenv("VF2_SCHED_PER_TICK")!=nullptr;
    // A whole run of per-tick lines costs an fprintf per frame on the render
    // thread, which distorts exactly the stage timings these runs measure.
    // VF2_SCHED_PER_TICK_FRAMES=lo-hi keeps the diagnostics to that window.
    uint64_t sched_tick_first=0,sched_tick_last=~uint64_t(0);
    if(const char *window=std::getenv("VF2_SCHED_PER_TICK_FRAMES")){
        const char *dash=std::strchr(window,'-');
        sched_tick_first=std::strtoull(window,nullptr,10);
        sched_tick_last=dash?std::strtoull(dash+1,nullptr,10):sched_tick_first;
    }
#endif
    // Wake-up latency from sleep_until is the remaining cadence jitter once the
    // swap is on the grid (build/acm/present-times). Sleeping short of the
    // deadline and spinning the last margin makes the present start on the tick.
    const int64_t pace_spin_ns=[](){const char *p=std::getenv("VF2_PACE_SPIN_US");return p?int64_t(std::atoll(p))*1000:0;}();
    // The present itself costs ~240 us at the median and ~390 us at p99 (EGL
    // swap to submission complete), so waking on the tick always submits after
    // it. The lead aims the *submission* at the tick by starting the present
    // that much earlier; the cadence (next_tick) is unchanged. 500 us covers
    // the present p99 plus wake jitter, so a frame whose work fits inside
    // tick - 500 us (i.e. work p99 < 16.88 ms) submits on its tick. Set
    // VF2_PRESENT_LEAD_US=0 to restore wake-on-tick behaviour.
    const int64_t present_lead_ns=[](){const char *p=std::getenv("VF2_PRESENT_LEAD_US");return p?int64_t(std::atoll(p))*1000:500000;}();
    struct frame_observation {
        int64_t wait_ns,simulation_ns,swap_ns,deadline_ns,swap_start_ns,sleep_end_ns;
        bool resynced;
        double stage[render_timing::count];
        double stage_cpu[render_timing::count];
        int64_t simulation_pool_wait_ns,simulation_cpu_ns;
        uint64_t geometry_job_wait_ns;
    };
    std::vector<frame_observation> frame_trace;
    if(frame_trace_path)frame_trace.reserve(frames);
    // A loaded checkpoint already has the machine at its saved frame. Start the
    // host frame counter there so scripted inputs resume at the right tick
    // instead of replaying the coin/start/menu presses mid-race.
    auto began=clock::now();auto next_tick=began;uint64_t f=load_state_path.empty()?0:machine.frame_number(),presented=0;bool captured=false;
    // A checkpoint starts the counter at its saved frame; the sound worker's
    // records and the trace rows still count the ticks this process ran.
    const uint64_t first_frame=f;
    auto since=[](auto end,auto start){return std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();};
    double phase_ms[6]={};auto window_began=began;std::vector<uint32_t> capture_pixels;
#ifndef MODEL2_ORIGINAL
    auto stock_clock_began=began;
#endif
#ifdef MODEL2_ORIGINAL
    const bool verify_midi=std::getenv("DAYTONA_VERIFY_MIDI")!=nullptr;
    uint64_t midi_fingerprint=14695981039346656037ull;
    const auto hash_midi_value=[&](uint64_t value,unsigned bytes){
        for(unsigned i=0;i<bytes;++i){
            midi_fingerprint=(midi_fingerprint^(value&255))*1099511628211ull;
            value>>=8;
        }
    };
#endif
    double simulation_job_ms=0,simulation_task_ms=0;uint64_t simulation_tasks=0;
    std::vector<model2a::timed_midi_byte> midi;
    if(detached)midi.reserve(64);
    bool audio_queued=true;
#ifdef MODEL2_ORIGINAL
    std::unique_ptr<FILE,decltype(&std::fclose)> audio_capture(nullptr,&std::fclose);
    if(!audio_capture_path.empty()){
        audio_capture.reset(std::fopen(audio_capture_path.c_str(),"wb"));
        if(!audio_capture){std::perror(audio_capture_path.c_str());return 1;}
    }
    bool audio_capture_ok=true;
    int steering=0x80, accelerator=0x20, brake=0x20;
    const bool cabinet_steering=std::getenv("DAYTONA_STOCK_OVERLAY")&&scriptpath.empty();
    daytona_panel_steering panel_steering;
    const unsigned selector_task_count=machine.peek32(0x02802444);
    daytona_panel_pedals panel_pedals(std::chrono::duration<float>(tick_period).count());
    const char *steering_receipt=std::getenv("ACM_STEER_RECEIPT");
    std::unique_ptr<FILE,decltype(&std::fclose)> steering_log(
        cabinet_steering&&steering_receipt?std::fopen(steering_receipt,"w"):nullptr,&std::fclose);
    int last_logged_selection_mode=0;
    unsigned last_logged_gear=0;
    if(steering_log)std::setvbuf(steering_log.get(),nullptr,_IOLBF,0);
    if(!load_state_path.empty()){
        // The host filters the analog pedals and steering itself; the machine
        // now carries the filtered latch, so continue the filter from it rather
        // than from the defaults a fresh process starts with.
        steering=machine.m_driving_analog[0];
        accelerator=machine.m_driving_analog[1];
        brake=machine.m_driving_analog[2];
        // Old checkpoints (and experiments) can still override.
        if(const char *v=std::getenv("VF2_LOAD_STEER"))steering=std::atoi(v);
        if(const char *v=std::getenv("VF2_LOAD_ACCEL"))accelerator=std::atoi(v);
        if(const char *v=std::getenv("VF2_LOAD_BRAKE"))brake=std::atoi(v);
        machine.m_driving_analog={uint8_t(steering),uint8_t(accelerator),uint8_t(brake)};
    }
    std::chrono::nanoseconds draw_estimate{};
    bool drew_previous=false;
#endif
    int64_t simulation_pool_wait_ns=0;
    int64_t simulation_cpu_ns=0;
    uint64_t geometry_job_wait_ns=0;
    const auto *trace_video=trace_sim_waits?&machine.video():nullptr;
    const auto thread_cpu_ns=[]() -> int64_t {
        timespec now{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID,&now);
        return int64_t(now.tv_sec)*1000000000+now.tv_nsec;
    };
    auto simulate=[&] {
        simulation_pool_wait_ns=0;
        row_pool::lock_wait_sample pool_wait(trace_sim_waits?&simulation_pool_wait_ns:nullptr);
        const auto geometry_before=trace_video?trace_video->geometry_job_wait_ns():0;
        const auto cpu_before=trace_sim_waits?thread_cpu_ns():0;
        if(detached){
            machine.run_frame_capturing_midi(midi);
#ifdef MODEL2_ORIGINAL
            if(verify_midi){
                hash_midi_value(midi.size(),8);
                for(const auto &event:midi){
                    hash_midi_value(event.offset_attoseconds,8);
                    hash_midi_value(event.value,1);
                }
            }
#endif
            audio_queued=detached->submit(midi);
        }else machine.run_frame();
        if(trace_video){
            simulation_cpu_ns=thread_cpu_ns()-cpu_before;
            geometry_job_wait_ns=trace_video->geometry_job_wait_ns()-geometry_before;
        }
    };
    background_job simulation_job;bool simulation_pending=false;
#ifndef MODEL2_ORIGINAL
    bool simulation_thread_started=false;
#endif
    // R15 latency probe: the input sample that the simulation producing frame
    // N consumed, paired with N's fence signal and swap in the queue.
    int64_t last_input_ns=0;uint64_t last_input_frame=~0ull;
    auto inputs=[&](uint64_t frame){
#ifdef MODEL2_ORIGINAL
        const auto &samples=machine.m_audio_out;
        if(audio_capture&&std::fwrite(samples.data(),sizeof(int16_t),samples.size(),audio_capture.get())!=samples.size())
            audio_capture_ok=false;
#endif
        if(!mute&&!headless&&!detached)sound.write(machine.m_audio_out);machine.m_audio_out.clear();
        uint8_t held[4],scripted[4];
#ifdef MODEL2_ORIGINAL
        const auto &ram=machine.workram();
        // Mode 22 is the player race after the load and countdown states.
        const bool racing=ram[0x10a0]==22;
        const bool manual=ram[0x1464]==1;
        input.poll(held,racing,manual);
#else
        input.poll(held);
#endif
        script.apply(frame,scripted);
        machine.m_in0=held[0]&scripted[0];machine.m_in1=held[1]&scripted[1];machine.m_in2=held[2]&scripted[2];machine.m_sw=held[3]&scripted[3];
        if(trace_panel_ports)std::fprintf(stderr,"ACM_PANEL frame=%llu ports=%02x,%02x,%02x,%02x\n",
            (unsigned long long)frame,machine.m_in0,machine.m_in1,machine.m_in2,machine.m_sw);
#ifdef MODEL2_ORIGINAL
        const int direction=bool(machine.m_in2&1)-bool(machine.m_in2&2);
        if(cabinet_steering){
            const unsigned mode=ram[0x10a0], screen=ram[0x3002], cursor=ram[0x1468];
            const int steering_menu=mode==18?daytona_panel_steering::live_selector(
                ram,selector_task_count,[&](uint32_t address){return machine.peek32(address);}):0;
            const unsigned panel=unsigned(~machine.m_in2)&3;
            const int input_adc=steering;
            // Keep the course wheel position through the pre-transmission animation.
            // The transmission screen then starts from its own guest cursor.
            if(mode!=18||steering_menu)
                steering=panel_steering.apply(steering,direction,steering_menu,panel==3,cursor);
            if(steering_log&&(mode==18||last_logged_selection_mode)){
                const auto state=panel_steering.debounce();
                std::fprintf(steering_log.get(),
                    "ACM_STEER tick=%llu panel=%u dir=%d adc_in=%d adc_out=%d guest=%u,%u screen=%u selected=%u cursor=%u mode=%u phase=%u choice=%d held=%d repeat=%d centered=%d opposite=%d live=%d tx=%u\n",
                    (unsigned long long)(frame+1),panel,direction,input_adc,steering,
                    unsigned(ram[0x1000]),unsigned(ram[0x1020]),screen,
                    unsigned(ram[0x1460]),cursor,mode,unsigned(ram[0x10a9]),
                    state.choice,state.held,state.repeat,state.centered,state.opposite,steering_menu,unsigned(ram[0x1464]));
            }
            last_logged_selection_mode=mode==18;
        }else steering=daytona_panel_steering::legacy(steering,direction);
        panel_pedals.update(accelerator,brake,!(machine.m_in2&4),!(machine.m_in2&8),
                            cabinet_steering&&racing);
        machine.m_driving_analog={uint8_t(steering),uint8_t(accelerator),uint8_t(brake)};
        if(cabinet_steering&&racing&&!manual)machine.m_driving_gear=0;
        for(unsigned gear=0;gear<=4;++gear)if(!(machine.m_sw&(1<<gear)))machine.m_driving_gear=gear;
        if(cabinet_steering&&!racing)machine.m_driving_gear=0;
        if(steering_log&&machine.m_driving_gear!=last_logged_gear){
            std::fprintf(steering_log.get(),"ACM_GEAR tick=%llu mode=%u manual=%u gear=%u sw=%02x\n",
                (unsigned long long)(frame+1),unsigned(ram[0x10a0]),unsigned(manual),
                unsigned(machine.m_driving_gear),unsigned(machine.m_sw));
            last_logged_gear=machine.m_driving_gear;
        }
#endif
        last_input_frame=frame+1;
        last_input_ns=std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now().time_since_epoch()).count();
    };
    if(pipeline)std::fprintf(stderr,"Pipeline: next simulation overlaps current %s; CPU phase reports remaining wait\n",snapshot_render?"render preparation and presentation":"presentation");
    if(std::getenv("VF2_CPU_SAMPLES_RENDER")&&!cpu_samples.start_thread())return 1;
    for(;!stopping&&(!frames||f<frames);f++){
#ifndef MODEL2_ORIGINAL
        poll_stock_menu();
#endif
        timing.begin();
        const int gpu_slot=0;
        const int64_t probe_cpu_start=r15_probe?thread_cpu_ns():0;
        const int64_t frame_input_ns=(last_input_frame==f)?last_input_ns:0;
        auto phase=clock::now();
        const auto frame_start=phase;
        audio_telemetry.begin(unsigned(f+1),frame_start);
        unsigned audio_activity=0;
        if(sim_gap_trace){gap_row=sim_gap_row{};gap_row.tick=(long long)f+1;gap_row.fs=since(frame_start,gap_origin);}
        bool waited_for_worker=false;
        auto mark=[&](int i){auto now=clock::now();phase_ms[i]+=std::chrono::duration<double,std::milli>(now-phase).count();phase=now;};
        if(!graphics_only){
            if(simulation_pending){simulation_job.wait();simulation_pending=false;simulation_task_ms+=simulation_job_ms;++simulation_tasks;waited_for_worker=true;
                if(sim_gap_trace){gap_row.jn=since(clock::now(),gap_origin);gap_row.ss=gap_ss;gap_row.se=gap_se;}}
            else simulate();
            if(!audio_queued)return 1;
        }
        machine.report_tgp_service_frame(stderr);
        if(tgp_state_probe&&machine.frame_number()==4400)machine.report_tgp_service_state(stderr);
        mark(0);timing.mark(render_timing::simulation);
#if defined(VF2_SCHED_DIAGNOSTICS)
        if(sched_tick_stats){
            const auto st=machine.take_scheduler_stats();
            if(f+1>=sched_tick_first&&f+1<=sched_tick_last){
                std::fprintf(stderr,"SCHEDTICK tick %llu game %llu slices %llu passes %llu scans %llu sync %llu single %llu batch %llu",
                    (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),
                    (unsigned long long)st.slices,(unsigned long long)st.passes,(unsigned long long)st.head_scans,
                    (unsigned long long)st.sync_calls,(unsigned long long)st.single_line,(unsigned long long)st.batched_line);
                for(size_t i=0;i<model2a::scheduler_tick_stats::MAX_CPUS;i++)
                    std::fprintf(stderr," c%zu %llu/%llu/%llu/%llu/%llu/%u",
                        i,(unsigned long long)st.visits[i],(unsigned long long)st.dispatches[i],
                        (unsigned long long)st.budget[i],(unsigned long long)st.advanced[i],
                        (unsigned long long)st.early[i],unsigned(st.p50[i]));
                for(size_t i=0;i<model2a::scheduler_tick_stats::MAX_TIMERS;i++)
                    if(st.adjusted[i]||st.fired[i])
                        std::fprintf(stderr," t%zu %llu/%llu",i,(unsigned long long)st.adjusted[i],(unsigned long long)st.fired[i]);
                std::fputc('\n',stderr);
            }
        }
#endif
        if(z80_slice_stats){
            const auto st=machine.take_z80_slice_stats();
            std::fprintf(stderr,"Z80SLICE tick %llu game %llu slices %llu budget %llu p50 %u fastcalls %llu fastticks %llu fallback %llu\n",
                (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),
                (unsigned long long)st.slices,(unsigned long long)st.budget,unsigned(st.p50),
                (unsigned long long)st.fast_calls,(unsigned long long)st.fast_ticks,
                (unsigned long long)(st.budget-st.fast_ticks));
        }
#ifdef MODEL2_ORIGINAL
        if(g_check_trace){
            // Before anything is drawn: what the simulation alone made of the RAM.
            const auto &w=machine.workram();
            std::fprintf(stderr,"CHECKPRE tick %llu game %llu ip %08x tgppc %04x gear %u ana %u,%u,%u work %016llx\n",
                (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),machine.cpu().ip(),machine.tgp().pc(),
                unsigned(machine.m_driving_gear),unsigned(machine.m_driving_analog[0]),unsigned(machine.m_driving_analog[1]),unsigned(machine.m_driving_analog[2]),
                (unsigned long long)m2::state_hash(w.data(),w.size()));
            if(g_check_regions){
                std::fprintf(stderr,"REG");
                const size_t n=16,per=(w.size()+n-1)/n;
                for(size_t i=0;i<n;i++){
                    const size_t a=i*per,b=std::min(w.size(),a+per);
                    std::fprintf(stderr," %016llx",(unsigned long long)m2::state_hash(w.data()+a,b-a));
                }
                std::fputc('\n',stderr);
            }
        }
#endif
        if(g_check_trace_geometry&&model2a::check_frame_window(f+1)){
            // Probe only: the geometry state the renderer would use for this
            // frame, so we can tell whether a light simulation tick changed the
            // displayed image at all.
            std::vector<uint8_t> geometry;machine.video().save_geometry(geometry);
            std::fprintf(stderr,"CHECKGEO tick %llu game %llu geo %016llx",
                (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),
                (unsigned long long)m2::state_hash(geometry.data(),geometry.size()));
            if(g_render_input_hash){
                // Probe only: a hash per render input group, so a light frame can
                // be shown to have the same inputs as the frame before it.
                const auto in=machine.render_input_hashes();
                for(size_t i=0;i<in.size();i++)std::fprintf(stderr," ri%zu %016llx",i,(unsigned long long)in[i]);
            }
            std::fputc('\n',stderr);
        }
        const auto wait_ns=since(phase,frame_start);
        const auto simulation_ns=waited_for_worker?int64_t(simulation_job_ms*1000000):wait_ns;
        const auto frame_pool_wait_ns=simulation_pool_wait_ns;
        const auto frame_simulation_cpu_ns=simulation_cpu_ns;
        const auto frame_geometry_wait_ns=geometry_job_wait_ns;
        auto swapped=clock::time_point{};
        int64_t swap_start_ns=0,sleep_end_ns=0;
        bool next_launched=false;
        auto next_simulation=[&](){
            if(!pipeline||next_launched)return;
            next_launched=true;
            inputs(f);
            const long long gap_tick=(long long)f;
            if(trace_input_time)std::fprintf(stderr,"INPUTCALL tick %llu game %llu ns %lld\n",
                (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),
                (long long)since(clock::now(),began));
            if(!stopping&&!input.pause_request&&(!frames||f+1<frames)){
                if(early_tiles){
                    tile_capture=model2a::vblank_tiles::unavailable;
                    tile_renderer_idle.store(false,std::memory_order_relaxed);
                }
                if(sim_gap_trace){gap_row.nx=since(clock::now(),gap_origin);}
#ifndef MODEL2_ORIGINAL
                if(!simulation_thread_started&&vf2_mark_simulation_thread_creation)
                    vf2_mark_simulation_thread_creation(1);
#endif
                simulation_job.start([&]{
                    static thread_local bool pinned=false;
                    if(simulation_core>=0&&!pinned){
                        cpu_set_t set;CPU_ZERO(&set);CPU_SET(simulation_core,&set);
                        if(sched_setaffinity(0,sizeof(set),&set)){std::perror("simulation CPU affinity");std::abort();}
                        pinned=true;
                    }
                    static thread_local bool prioritized=false;
                    if(simulation_prio>=0&&!prioritized){
                        // The real-time simulation thread outranks the render
                        // threads that share its core; it still blocks between
                        // frames, so they run in the gap.
                        sched_param param{};param.sched_priority=simulation_prio;
                        if(pthread_setschedparam(pthread_self(),SCHED_FIFO,&param))std::perror("simulation priority");
#ifdef MODEL2_ORIGINAL
                        else acm_register_simulation_thread();
#endif
                        prioritized=true;
                    }
                    if(!sample_geometry&&!cpu_samples.start_thread())std::abort();
                    if(sim_gap_trace){gap_ss=since(clock::now(),gap_origin);gap_ss_tick=(long long)gap_tick;}
                    auto start=clock::now();simulate();simulation_job_ms=std::chrono::duration<double,std::milli>(clock::now()-start).count();
                });
#ifndef MODEL2_ORIGINAL
                if(!simulation_thread_started&&vf2_mark_simulation_thread_creation)
                    vf2_mark_simulation_thread_creation(0);
                simulation_thread_started=true;
#endif
                simulation_pending=true;
            }
        };
        // The board and inputs run on each tick. The last tick of a finite
        // capture is always drawn so its PNG corresponds to the state hashes.
        const bool capture_tick=!capture.empty()&&frames&&f+1==frames;
        // Reversible diagnostic: --capture-frames N,M,... forces a draw and writes
        // capture_path.NNNNNN.png at each listed frame, for exact-pixel A/B at
        // specific busy frames. Only active when the flag is passed.
        const bool frame_capture=!capture.empty()&&!capture_frames.empty()&&
            std::find(capture_frames.begin(),capture_frames.end(),(unsigned long long)(f+1))!=capture_frames.end();
#ifdef MODEL2_ORIGINAL
        const auto draw_start=phase;
        // Give a late draw one tick to catch up. The next tick always gets
        // a picture after a skip, and every tick still takes inputs.
        const bool skip_for_deadline=adaptive_draw&&drew_previous&&
            draw_start+draw_estimate+std::chrono::microseconds(500)>next_tick+tick_period;
        const bool skip_draw=!(capture_tick||frame_capture||input.pause_request)&&(skip_for_deadline||
            (reduced_cadence&&(f%draw_period)*draw_count%draw_period>=draw_count));
#else
        const auto draw_start=clock::now();
        // The stock LCD helper reports the measured panel period plus its
        // scanout phase correction. Sample it once for this tick.
        const auto stock_period=stock_fixed_pacing&&vf2_display_pace_period_ns?
            std::chrono::nanoseconds(vf2_display_pace_period_ns()):acm_frame_deadline::period;
        const auto deadline=next_tick+stock_period;
        const bool can_skip=auto_skip&&have_presented_inputs&&!capture_tick&&!frame_capture&&!input.pause_request;
        const bool deadline_skip=frame_deadline.skip(draw_start,deadline,can_skip,stock_period);
        const bool skip_draw=deadline_skip||
            (!input.pause_request&&reduced_cadence&&(f%draw_period)*draw_count%draw_period>=draw_count&&!(capture_tick||frame_capture));
        if(stock_fixed_pacing)
            frame_deadline.simulated(std::chrono::nanoseconds(simulation_ns),draw_start-deadline);
#endif
        int r165_gate=-1,r165_course=-1,r165_mode=-1;
        std::chrono::nanoseconds r165_self{};
        if(r165_enabled||r165_trace){
            // Simulation has handed off this tick and has not been launched
            // for the next one. Read the board's published course and mode.
            const auto &ram=machine.workram();
            const auto mode=ram[0x10a0], course=ram[0x1460];
            r165_mode=mode;
            if(course<daytona_atlas_bank.size()){
                const bool beginner_rolling=course==0&&mode>=19&&mode<=22&&ram[0x1854]==1;
                if(mode==19||mode==20||beginner_rolling)r165_gate=0;
                else if(mode==5&&ram[0x1092]==0)r165_gate=1;
                if(r165_gate>=0)r165_course=course;
            }
            if(r165_gate!=r165_last_gate||r165_course!=r165_last_course){
                if(r165_trace)std::fprintf(stderr,"R165GATE %llu %d %d %u %u cursor %zu\n",
                    (unsigned long long)(f+1),r165_gate,r165_course,unsigned(mode),unsigned(ram[0x1854]),r165_cursor);
                if(r165_gate>=0){r165_cursor=0;r165_suspend=false;}
                r165_last_gate=r165_gate;
                r165_last_course=r165_course;
            }
        }
        if(r165_trace&&r165_gate>=0)
            std::fprintf(stderr,"R165PHASE %llu %d %d\n",(unsigned long long)(f+1),r165_mode,r165_course);
        const bool r165_need_bank=r165_enabled&&r165_gate>=0&&!r165_suspend&&gpu_queue.depth()==1&&
            r165_cursor<daytona_atlas_bank[r165_course].size();
        bool r165_snapshot_ready=false;
        // Use the available render snapshot, or take one before the
        // next simulation starts when there are no 3D packets.
        auto capture_atlas_inputs=[&](){
            if(!snapshot_pending){
                gpu3d_rams live{};
                machine.video().gpu_rams(live);
                snapshot.capture(live);
            }
            r165_snapshot_ready=true;
        };
        const auto frame_inputs=machine.current_render_inputs();
        const bool render_repeat=repeat_enabled&&!skip_draw&&!capture_tick&&
            have_presented_inputs&&presented_canvas&&frame_inputs==presented_inputs;
        if(repeat_trace)std::fprintf(stderr,"REPEAT tick %llu rep %d\n",(unsigned long long)(f+1),render_repeat?1:0);
        if(!simulation_only&&!skip_draw){
        model2a::picture_parts parts;
        canvas_drawn=false;
        snapshot_pending=false;
        const auto parts_start=clock::now();
        if(sim_gap_trace)gap_row.ps=since(parts_start,gap_origin);
        if(tile_capture==model2a::vblank_tiles::decoded){
            // The prior frame and the simulation job have both joined.
            // Preserve the descriptor when retrying an early validation decline.
            if(tile_gpu->stage(pending_tiles)){
                tile_capture=model2a::vblank_tiles::staged;
                ++joined_tile_frames;
            }
        }
        canvas_ready=tile_capture==model2a::vblank_tiles::staged;
        const auto *capture_tiles=tile_gpu&&tile_capture!=model2a::vblank_tiles::decoded?&tile_hook:nullptr;
        // A repeat does no render preparation: its inputs are the previous
        // frame's, whose canvas is still the target. Start the next simulation
        // now, so the whole tick overlaps a present that has no work to do.
        if(render_repeat&&r165_need_bank)capture_atlas_inputs();
        if(render_repeat)next_simulation();
        bool separate=presented_separate;
        if(!render_repeat){
        separate=machine.render_parts(-1,nullptr,0,false,parts,&hook,true,false,capture_tiles,tile_capture);
        if(g_check_trace){
            const auto &w=machine.workram();
            std::fprintf(stderr,"CHECK tick %llu game %llu shown %d polys %d separate %d has3d %d gpu3d %d cam %d mode %u gws %08x grs %08x work %016llx\n",
                (unsigned long long)(f+1),(unsigned long long)machine.frame_number(),machine.video().shown_index(),
                machine.video().polygons_shown(),separate?1:0,parts.has3d?1:0,parts.gpu3d?1:0,camera_pending?1:0,machine.game_mode(),
                machine.geo_write_start(),machine.geo_read_start(),
                (unsigned long long)m2::state_hash(w.data(),w.size()));
        }
        }
        if(!render_repeat&&r165_need_bank)capture_atlas_inputs();
        if(sim_gap_trace)gap_row.pe=since(clock::now(),gap_origin);
        parts_ms+=milliseconds(parts_start);timing.mark(render_timing::capture);
        if(!render_repeat&&!state_prewarm.empty()){
            const uint64_t tick=f+1;
            const auto &work=machine.workram();
            const std::array<unsigned,5> identity{machine.game_mode(),work[vf2net::STAGE],
                work[vf2net::VERSUS],atlas_fighter_id(work,0),atlas_fighter_id(work,1)};
            for(size_t i=0;i<state_prewarm.size();++i){
                const auto &recipe=state_prewarm[i];
                auto &progress=preload_progress[i];
                if(progress.batch>=recipe.batches.size())continue;
                if(identity!=recipe.identity||
                   ((recipe.lock_mask&1)&&!atlas_selection_locked(work,0))||
                   ((recipe.lock_mask&2)&&!atlas_selection_locked(work,1))){
                    progress.changed=0;
                    if(progress.batch)progress.batch=recipe.batches.size();
                    continue;
                }
                gpu3d_rams live{};
                machine.video().gpu_rams(live);
                const auto &source=snapshot_pending?snapshot.rams():live;
                const std::array<uint32_t,2> revisions{source.gen[0],source.gen[1]};
                if(!progress.changed||revisions!=progress.revisions){
                    progress.changed=tick;
                    progress.revisions=revisions;
                    progress.wait_for_revision=false;
                }
                // A write on either sheet delays the next batch. Individual
                // source signatures still determine which tiles are ready.
                if(progress.wait_for_revision||tick-progress.changed<recipe.stable_ticks)continue;
                const auto start=clock::now();
                const auto &batch=recipe.batches[progress.batch];
                if(!progress.batch&&!gles2_check_atlas_sources(source,&recipe.sentinel,1)){
                    progress.wait_for_revision=true;
                    continue;
                }
                state_keys.clear();
                if(!gles2_check_atlas_sources(source,batch.data(),batch.size())){
                    progress.wait_for_revision=true;
                    if(progress.batch)
                        std::fprintf(stderr,"Atlas state waiting for source at tick %llu\n",(unsigned long long)tick);
                    continue;
                }
                for(const auto &tile:batch)state_keys.push_back(tile.key);
                if(!snapshot_pending)snapshot.capture(live);
                for(int s=0;s<gpu_queue.depth();++s)if(!gpu_queue.drain(s,0,f))return 1;
                if(!gles2_prewarm_atlas(*gpu,snapshot.rams(),state_keys.data(),state_keys.size())){
                    std::fprintf(stderr,"Atlas state preload stopped at tick %llu\n",(unsigned long long)tick);
                    progress.batch=recipe.batches.size();
                }else{
                    if(!progress.batch)
                        std::fprintf(stderr,"Atlas state recipe: %zu %u %u\n",i,identity[3],identity[4]);
                    ++progress.batch;
                    std::fprintf(stderr,"Atlas state batch: %llu %zu %.4f ms\n",
                        (unsigned long long)tick,state_keys.size(),milliseconds(start));
                }
                break;
            }
        }
        if(timing.enabled&&queued_gpu)timing.fence(0,gpu_queue.pending_status());
        if(separate&&parts.has3d&&!parts.gpu3d)separate=false;
        if(separate&&snapshot_pending&&!render_repeat){
            next_simulation();
            if(check_mesh_handoff&&(!camera_pending||!verify_mesh_handoff())){
                std::fprintf(stderr,"Invalid native mesh handoff\n");
                return 1;
            }
#ifdef MODEL2_ORIGINAL
            detached_sound::render_scope sound_scope(queued_gpu?detached.get():nullptr);
#endif
            static const bool fuse_projection=std::getenv("DAYTONA_R96_FUSED")!=nullptr;
            bool fused=false;
            bool packed_projection=false;
            if(camera_pending){
                const auto start=clock::now();
                const bool direct=g_direct_projection;
                fused=fuse_projection&&queued_gpu&&!draw_mesh&&!check_mesh_handoff&&use_projected_stream&&direct&&
                    camera_scene.begin_projected();
                packed_projection=!fused&&use_projected_stream&&direct&&camera_scene.prepare_projected(projected);
                if(!fused&&!packed_projection)camera_scene.prepare(polygons,direct);
                camera_prepare_ms+=milliseconds(start);
            }
            timing.mark(render_timing::camera);
            if(timing.enabled&&queued_gpu)timing.fence(1,gpu_queue.pending_status());
            if(check_mesh_handoff){
                if(camera_scene.mesh_projected_sources.size()!=polygons.size())return 1;
                for(size_t i=0;i<polygons.size();++i){
                    const uint32_t source=camera_scene.mesh_projected_sources[i];
                    if(source==gpu3d_mesh_polygon::invalid)continue;
                    if(source>=camera_scene.compact_polygons.size())return 1;
                    const auto &r=camera_scene.compact_polygons[source];
                    const auto &p=polygons[i];
                    if(p.n!=r.n)return 1;
                    for(unsigned v=0;v<p.n;++v){
                        const float z=r.position[v][2]+std::numeric_limits<float>::min();
                        if(p.x[v]!=r.center[0]+r.position[v][0]/z||p.y[v]!=r.center[1]-r.position[v][1]/z){
                            std::fprintf(stderr,"Mesh provenance did not survive projection and sorting\n");
                            return 1;
                        }
                    }
                    ++mesh_projected;
                }
            }
            gpu3d_frame frame;frame.w=vf2_render_target_size().w;frame.h=vf2_render_target_size().h;layers(frame);
            frame.resident_tick=f+1;
            if(draw_mesh&&camera_pending)frame.mesh_scene=&camera_scene;
            if(queued_gpu){
                const auto packet_start=clock::now();
                if(fused&&!gles2_prepare_fused(*gpu,camera_scene,frame,snapshot.rams())){
                    fused=false;
                    packed_projection=camera_scene.prepare_projected(projected);
                    if(!packed_projection)camera_scene.prepare(polygons,g_direct_projection);
                }
                if(fused)++projected_frames;
                if(packed_projection){
                    ++projected_frames;
                    full_projected_bytes+=projected.polygons.size()*sizeof(gpu3d_poly);
                    projected_bytes+=projected.polygons.size()*sizeof(gpu3d_projected_poly);
                    for(const auto &lane:projected.lanes)projected_bytes+=lane.size()*sizeof(gpu3d_projected_point);
                    if(!gles2_prepare_projected(*gpu,projected,frame,snapshot.rams())){
                        ++projected_fallbacks;
                        projected.expand(polygons);
                        packed_projection=false;
                    }
                }
                if(!fused&&!packed_projection&&!gpu->prepare_frame_cpu(polygons.data(),polygons.size(),frame,snapshot.rams()))return 1;
    #ifdef MODEL2_ORIGINAL
            sound_scope.finish();
#endif
                packet_prepare_ms+=milliseconds(packet_start);timing.mark(render_timing::packets);
                if(timing.enabled)timing.fence(2,gpu_queue.pending_status());
                if(!gpu_queue.drain(gpu_slot,1,f)){std::fprintf(stderr,"Queued renderer drain failed\n");return 1;}
                timing.mark(render_timing::prior_gpu);
                audio_activity|=acm_audio_telemetry::upload;
                if(canvas_ready&&!tile_gpu->upload()){std::fprintf(stderr,"Queued renderer upload failed\n");return 1;}
                timing.mark(render_timing::tile_upload);
            }
            const auto submit_start=clock::now();
            gpu->set_rams(snapshot.rams());
            const bool submitted=fused?gles2_submit_fused(*gpu,camera_scene,frame,gpu_slot):
                packed_projection?gles2_submit_projected(*gpu,projected,frame,gpu_slot):
                gpu->submit(polygons.data(),polygons.size(),frame,gpu_slot);
            if(!submitted){std::fprintf(stderr,"Snapshot renderer submission failed\n");return 1;}
            submit_ms+=milliseconds(submit_start);timing.mark(render_timing::submit);
            if(timing.serialized)glFinish();
            timing.mark(render_timing::gpu_3d);
            if(canvas_ready)canvas_drawn=true;
            canvas_slot=gpu_slot;
        }
        // A repeat keeps the canvas painted for the previous frame; its inputs
        // are unchanged, so the target still holds exactly this picture. The
        // staged tiles are still uploaded: the staging ring is one frame deep,
        // and paint() is what draws them, not upload().
        if(render_repeat&&canvas_ready&&queued_gpu){
            audio_activity|=acm_audio_telemetry::upload;
            if(!gpu_queue.drain(gpu_slot,2,f)||!tile_gpu->upload())return 1;
        }
        if(render_repeat)canvas_drawn=true;
        if(separate&&canvas_ready&&!canvas_drawn){
            audio_activity|=acm_audio_telemetry::upload;
            if(queued_gpu&&(!gpu_queue.drain(gpu_slot,3,f)||!tile_gpu->upload()))return 1;
            next_simulation();uintptr_t target=reinterpret_cast<uintptr_t>(gpu->target_handle(gpu_slot));
            const bool painted=compact_canvas_pass?tile_gpu->paint_canvas(target):
                (tile_gpu->paint(0,target,true,true)&&tile_gpu->paint(1,target,true,false)&&tile_gpu->paint(2,target,true,false));
            if(!painted){std::fprintf(stderr,"Tile canvas failed\n");return 1;}
            canvas_drawn=true;canvas_slot=gpu_slot;
        }
        mark(1);
        const int present_slot=canvas_drawn?canvas_slot:gpu_slot;
        if(separate){
            next_simulation();
            gpu->settle();mark(2);display.begin(egl.width,egl.height,rotate);
            constexpr int pad=model2a::picture_parts::PAD;
            if(canvas_drawn)display.canvas(GLuint(reinterpret_cast<uintptr_t>(gpu->target_handle(present_slot))),true);
            else {
            if(parts.gpu2d){
                display.image(GLuint(tile_gpu->target_handle(0)),0,0,496,384,false,true);
                display.image(GLuint(tile_gpu->target_handle(1)),0,0,496,384,false,true);
            }
            if(parts.backdrop)display.image(display.upload(gpu_slot,0,parts.backdrop,parts.w+2*pad,384+2*pad),-parts.bdx-pad,-parts.bdy-pad,parts.w+2*pad,384+2*pad,true);
            if(parts.mid)display.image(display.upload(gpu_slot,1,parts.mid,parts.w,384),0,0,496,384,true);
            if(parts.gpu3d&&parts.has3d)display.image(GLuint(reinterpret_cast<uintptr_t>(gpu->target_handle(gpu_slot))),0,0,496,384,false);
            if(parts.top)display.image(display.upload(gpu_slot,2,parts.top,parts.w,384),0,0,496,384,true);
            if(parts.gpu2d)display.image(GLuint(tile_gpu->target_handle(2)),0,0,496,384,false,true);
            }
        }else{
            if(camera_packets){std::fprintf(stderr,"Camera packet composition unavailable\n");return 1;}
            if(queued_gpu&&!gpu_queue.drain(present_slot,4,f))return 1;
            const auto &picture=machine.render();display.begin(egl.width,egl.height,rotate);display.image(display.upload(present_slot,3,picture.data(),picture.width(),picture.height()),0,0,496,384,true);
            next_simulation();
        }
        display.end();
        // The previous upload and all tile paint calls have consumed their CPU data.
        if(early_tiles)tile_renderer_idle.store(true,std::memory_order_release);
        timing.mark(render_timing::composite);
        if(timing.serialized)glFinish();
        timing.mark(render_timing::gpu_composite);
        if(queued_gpu){
            if(post_swap_fence){
                // Leave the window commands pending for EGL's next flip page.
                if(!gpu_queue.drain(gpu_slot,5,f))return 1;
            }else if(!gpu_queue.end_frame(gpu_slot,f,frame_input_ns))return 1;
        }else if(g_sync_gpu)glFinish();
        timing.mark(render_timing::flush);
        if(input.pause_request&&!stopping){
            // Capture the frame which is about to be presented, before the
            // overlay paints. Read back only on the pause edge.
            pause_receipt("before",machine.frame_number());
            constexpr int thumb_w=160, thumb_h=120;
            std::array<uint32_t,thumb_w*thumb_h> thumbnail{};
            const int logical_w=rotate%180?egl.height:egl.width;
            const int logical_h=rotate%180?egl.width:egl.height;
            const int view_w=std::min(logical_w,logical_h*4/3);
            const int view_h=std::min(logical_h,logical_w*3/4);
            {
                std::vector<uint8_t> rgba(size_t(egl.width)*egl.height*4);
                glReadPixels(0,0,egl.width,egl.height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
                for(int y=0;y<thumb_h;++y){
                    const int ly=(logical_h-view_h)/2+y*view_h/thumb_h;
                    for(int x=0;x<thumb_w;++x){
                        const int lx=(logical_w-view_w)/2+x*view_w/thumb_w;
                        const int px=rotate==90?ly:rotate==270?egl.width-1-ly:rotate==180?egl.width-1-lx:lx;
                        const int py=rotate==90?lx:rotate==270?egl.height-1-lx:rotate==180?ly:egl.height-1-ly;
                        const auto *rgb=&rgba[(size_t(py)*egl.width+px)*4];
                        thumbnail[size_t(y)*thumb_w+x]=0xff000000u|(uint32_t(rgb[0])<<16)|(uint32_t(rgb[1])<<8)|rgb[2];
                    }
                }
            }
            if(queued_gpu&&!gpu_queue.drain(gpu_slot,4,f))return 1;
            const auto pause_swap_start=clock::now();
            if(!egl.swap())return 1;
            ++presented;
            const auto pause_swapped=clock::now();
            audio_telemetry.end(pause_swapped,simulation_ns,audio_activity|acm_audio_telemetry::readback);
            if(frame_trace_path){
                auto elapsed=[&](auto time){return since(time,began);};
                frame_trace.push_back({wait_ns,simulation_ns,elapsed(pause_swapped),
                    elapsed(next_tick),elapsed(pause_swap_start),0,true,{}});
            }
            if(detached->pause()){
                acm_pause_screen menu;
                auto stem=[&](unsigned n){return save_dir+"/000"+char('0'+n);};
                for(unsigned n=0;n<2&&!save_dir.empty();++n)
                    menu.slots[n]=acm_save_pair::recover(save_dir,stem(n))&&
                        acm_save_pair::exists(stem(n)+".bin");
                input.menu_poll=true;
                bool first_menu_frame=true;
                {
                    compositor pause_display;
                    if(!pause_display.init())return 1;
                    std::array<uint32_t,acm_pause_screen::width*acm_pause_screen::height> pixels;
                    // Cabinet-styled screens from the installed menu art; the
                    // plain screen stays as the fallback (ACM_PAUSE_STYLE=plain).
                    acm_pause_native native;
                    const bool sideways=rotate==90||rotate==270;
                    const int native_w=sideways?egl.height:egl.width,native_h=sideways?egl.width:egl.height;
                    const char *style=std::getenv("ACM_PAUSE_STYLE"),*lang=std::getenv("ACM_PAUSE_LANG");
#ifdef MODEL2_ORIGINAL
                    const char *title_id="051";
#else
                    const char *title_id="050";
#endif
                    const bool use_native=!(style&&!std::strcmp(style,"plain"))&&
                        native.open(native_w,native_h,title_id,lang&&*lang>='0'&&*lang<='3'?*lang-'0':1);
                    std::vector<uint32_t> native_frame;
                    if(use_native){
                        menu.selected=1; // Stock opens on Save.
                        for(unsigned n=0;n<2;++n)if(menu.slots[n])native.slot_thumbnail(n,stem(n)+".png");
                    }
                    unsigned prior_buttons=~0u;
                    bool repaint=true;
                    while(!stopping){
                        uint8_t unused[4];
                        input.poll(unused);
                        const auto action=menu.update(input.menu_buttons);
                        if(action==acm_pause_screen::action::resume)break;
                        if(action==acm_pause_screen::action::save){
                            const bool saved=!save_dir.empty()&&!stopping&&acm_usb_save::publish(save_dir,[&]{
                                return acm_save_pair::publish(save_dir,stem(menu.slot),
                                    [&](const std::string &path){return write_png(path.c_str(),thumbnail.data(),thumb_w,thumb_h);},
                                    [&](const std::string &path){
                                        std::string error;
                                        const bool ok=acm_slot_checkpoint::save(machine,detached->sound_board(),path,error);
                                        if(!ok)std::fprintf(stderr,"Pause slot save: %s\n",error.c_str());
                                        return ok;
                                    });
                            });
                            if(acm_usb_save::on_stick(save_dir)&&!acm_usb_save::write_window::read_only()){
                                std::fputs("Pause slot save: USB read-only verification failed\n",stderr);
                                return 1;
                            }
                            if(saved)menu.slots[menu.slot]=true;
                            menu.message=saved?"GAME SAVED":"SAVE FAILED";
                            if(!saved)std::fprintf(stderr,"Pause slot save failed: dir='%s' slot=%u\n",
                                save_dir.c_str(),menu.slot);
                            if(saved&&use_native){
                                // Show that it worked: back to the System Menu.
                                native.slot_thumbnail(menu.slot,stem(menu.slot)+".png");
                                menu.mode=acm_pause_screen::action::none;
                                menu.message={};
                            }
                        }
                        if(action==acm_pause_screen::action::load)
                            pause_exit=74+int(menu.slot);
                        if(action==acm_pause_screen::action::reset)pause_exit=76;
                        if(action==acm_pause_screen::action::exit||pause_exit){stopping=1;break;}
                        repaint|=prior_buttons!=input.menu_buttons;
                        prior_buttons=input.menu_buttons;
                        if(!repaint){
                            std::this_thread::sleep_for(std::chrono::milliseconds(15));
                            continue;
                        }
                        repaint=false;
                        if(use_native){
                            // Full panel, not the 4:3 game viewport.
                            native.draw(menu,native_frame);
                            pause_display.begin(egl.width,egl.height,rotate);
                            glViewport(0,0,egl.width,egl.height);glDisable(GL_SCISSOR_TEST);
                            pause_display.image(pause_display.upload(0,0,native_frame.data(),native_w,native_h),
                                0,0,496,384,true,false,true);
                            pause_display.end();
                        }else{
#ifdef MODEL2_ORIGINAL
                            menu.draw(pixels,"DAYTONA USA");
#else
                            menu.draw(pixels,"VIRTUA FIGHTER 2");
#endif
                            pause_display.begin(egl.width,egl.height,rotate);
                            pause_display.image(pause_display.upload(0,0,pixels.data(),menu.width,menu.height),
                                0,0,496,384,true);
                            pause_display.end();
                        }
                        if(!egl.swap())return 1;
                        if(first_menu_frame){
                            pause_receipt("open",machine.frame_number());
                            first_menu_frame=false;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(15));
                    }
                }
                pause_receipt("closed",machine.frame_number());
                input.menu_poll=false;
                if(!stopping&&!detached->resume())return 1;
            }else {
                std::fprintf(stderr,"Pause: detached sound could not park\n");
            }
            input.pause_request=false;
            const auto now=clock::now();
            next_tick=now;
#ifndef MODEL2_ORIGINAL
            stock_clock_began+=now-frame_start;
            window_began=now;
            frame_deadline={};
#endif
            have_presented_inputs=false;
            continue;
        }
        if(capture_tick||frame_capture){
            std::vector<uint32_t> px(size_t(egl.width)*egl.height);std::vector<uint8_t> bytes(px.size()*4);
            audio_activity|=acm_audio_telemetry::readback;
            glReadPixels(0,0,egl.width,egl.height,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
            for(int y=0;y<egl.height;y++)for(int x=0;x<egl.width;x++){auto p=&bytes[(size_t(egl.height-1-y)*egl.width+x)*4];px[size_t(y)*egl.width+x]=0xff000000u|(uint32_t(p[0])<<16)|(uint32_t(p[1])<<8)|p[2];}
            if(capture_tick)capture_pixels=px;
            if(frame_capture){char name[512];std::snprintf(name,sizeof name,"%s.%06llu.png",capture.c_str(),(unsigned long long)(f+1));if(!write_png(name,px.data(),egl.width,egl.height))std::fprintf(stderr,"Capture failed: %s\n",name);}
        }
        mark(3);
        if(!present_at_tick){
            if(frame_trace_path)swap_start_ns=since(clock::now(),began);
            if(!egl.swap()){std::fprintf(stderr,"EGL swap failed: %x\n",eglGetError());return 1;}
            if(post_swap_fence&&!gpu_queue.end_frame(gpu_slot,f,frame_input_ns))return 1;
            ++presented;
            mark(4);swapped=phase;timing.mark(render_timing::swap);
            if(sim_gap_trace)gap_row.sw=since(swapped,gap_origin);
        }
        presented_inputs=frame_inputs;
        have_presented_inputs=true;
        presented_canvas=canvas_drawn;
        presented_separate=separate;
        if(render_repeat)++repeated_frames;
        }else if(skip_draw){
            if(r165_need_bank)capture_atlas_inputs();
            next_simulation();
        }
        if(r165_snapshot_ready){
            const auto &keys=daytona_atlas_bank[r165_course];
            const bool static_load=r165_mode==19;
            const auto next_present=next_tick+tick_period-std::chrono::nanoseconds(present_lead_ns);
            const auto limit=uncapped||headless?frame_start+std::chrono::milliseconds(15):
                next_present-std::chrono::microseconds(900);
            const auto now=clock::now();
            if(r165_cursor<keys.size()&&(static_load||limit-now>=std::chrono::microseconds(900))){
                // Draw packets have been submitted. Retire their fence before
                // reusing the atlas during the remaining pacing interval.
                if(!gpu_queue.drain(gpu_slot,1,f))return 1;
                const auto warm_start=clock::now();
                const auto budget=static_load?std::chrono::microseconds(4000):std::chrono::microseconds(1800);
                const auto end_time=static_load?warm_start+budget:std::min(warm_start+budget,limit);
                const size_t end=std::min(keys.size(),r165_cursor+(static_load?24u:8u));
                const size_t first=r165_cursor;
                while(r165_cursor<end&&clock::now()+std::chrono::microseconds(250)<end_time){
                    const size_t group=end_time-clock::now()<std::chrono::milliseconds(3)?1:2;
                    const size_t count=std::min(group,end-r165_cursor);
                    if(!gles2_prewarm_atlas(*gpu,snapshot.rams(),keys.data()+r165_cursor,count)){
                        r165_suspend=true;
                        std::fprintf(stderr,"Daytona atlas preload stopped at tick %llu\n",(unsigned long long)(f+1));
                        break;
                    }
                    r165_cursor+=count;
                }
                r165_self=clock::now()-now;
                r165_total_warmed+=r165_cursor-first;
                if(r165_cursor>first)audio_activity|=acm_audio_telemetry::preload;
                if(r165_trace&&r165_cursor>first)
                    std::fprintf(stderr,"R165WARM %llu %zu %.6f\n",(unsigned long long)(f+1),
                                 r165_cursor-first,double(r165_self.count())/1e6);
            }
        }
        if(!pipeline)inputs(f);
#ifdef MODEL2_ORIGINAL
        if(adaptive_draw){
            drew_previous=!skip_draw;
            if(drew_previous){
                const auto work=std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now()-draw_start)-r165_self;
                // React to a heavier scene immediately and relax as it gets cheaper.
                draw_estimate=std::max(work,draw_estimate+(work-draw_estimate)/4);
            }
        }
#endif
        int64_t deadline_ns=0;
        bool resynced=false;
        if(!uncapped&&!headless){
#ifndef MODEL2_ORIGINAL
            const auto pace_period=stock_fixed_pacing?stock_period:
                (vf2_display_pace_period_ns?std::chrono::nanoseconds(vf2_display_pace_period_ns()):tick_period);
            next_tick+=pace_period;
#else
            next_tick+=tick_period;
#endif
            if(frame_trace_path)deadline_ns=since(next_tick,began);
            const auto present_target=next_tick-std::chrono::nanoseconds(present_lead_ns);
            if(pace_spin_ns>0){
                std::this_thread::sleep_until(present_target-std::chrono::nanoseconds(pace_spin_ns));
                while(clock::now()<present_target){}
            }else std::this_thread::sleep_until(present_target);
            const auto now=clock::now();            if(frame_trace_path)sleep_end_ns=since(now,began);
#ifndef MODEL2_ORIGINAL
            if(!stock_fixed_pacing)
#endif
            if(now-next_tick>std::chrono::milliseconds(100)){next_tick=now;resynced=true;}
        }
        if(present_at_tick&&!headless&&!simulation_only&&!skip_draw){
            // The sleep is charged to the pace stage by the mark(5) below.
            if(frame_trace_path)swap_start_ns=since(clock::now(),began);
            if(!egl.swap()){std::fprintf(stderr,"EGL swap failed: %x\n",eglGetError());return 1;}
            if(post_swap_fence&&!gpu_queue.end_frame(gpu_slot,f,frame_input_ns))return 1;
            ++presented;swapped=clock::now();timing.mark(render_timing::swap);
            if(sim_gap_trace)gap_row.sw=since(swapped,gap_origin);
        }
#ifndef MODEL2_ORIGINAL
        if(stock_fixed_pacing&&f==first_frame){
            // Shader/atlas startup belongs to the launch, before the first
            // picture. Anchor once and preserve the clock during gameplay.
            next_tick=clock::now();
            stock_clock_began=next_tick-acm_frame_deadline::period;
            window_began=stock_clock_began;
            frame_deadline.reset_window();
        }
#endif
#ifndef MODEL2_ORIGINAL
        if(stock_fixed_pacing&&frame_deadline.stalled()){
            next_tick=clock::now();
            resynced=true;
        }
#endif
        audio_telemetry.end(swapped,simulation_ns,audio_activity);
        if(r15_probe&&swapped!=clock::time_point{}){
            gpu_queue.note_swap(f,std::chrono::duration_cast<std::chrono::nanoseconds>(swapped.time_since_epoch()).count());
            std::fprintf(stderr,"R15 frame f=%llu cpu_us=%.1f\n",(unsigned long long)f,double(thread_cpu_ns()-probe_cpu_start)/1000.0);
        }
        if(frame_trace_path){
            frame_observation row{wait_ns,simulation_ns,swapped==clock::time_point{}?0:since(swapped,began),deadline_ns,swap_start_ns,sleep_end_ns,resynced,{}};
            std::copy(std::begin(timing.frame),std::end(timing.frame),row.stage);
            std::copy(std::begin(timing.frame_cpu),std::end(timing.frame_cpu),row.stage_cpu);
            row.simulation_pool_wait_ns=frame_pool_wait_ns;
            row.simulation_cpu_ns=frame_simulation_cpu_ns;
            row.geometry_job_wait_ns=frame_geometry_wait_ns;
            frame_trace.push_back(row);
        }
        mark(5);timing.mark(render_timing::input);
        if(sim_gap_trace)
            std::fprintf(stderr,"SIMGAP %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld %lld\n",
                gap_row.tick,gap_row.fs,gap_row.ss,gap_row.se,gap_row.jn,gap_row.ps,gap_row.pe,gap_row.cs,gap_row.ce,gap_row.nx,gap_row.sw);
        if(sample_each_frame)cpu_samples.dump_window(f+1);
#ifndef MODEL2_ORIGINAL
        const auto report_frame=stock_fixed_pacing?f-first_frame:f;
#else
        const auto report_frame=f;
#endif
        if(report_frame%report_every==report_every-1){
            auto now=clock::now();rusage usage{};getrusage(RUSAGE_SELF,&usage);
#ifndef MODEL2_ORIGINAL
            const auto report_start=stock_fixed_pacing?stock_clock_began:began;
#else
            const auto report_start=began;
#endif
            double elapsed=std::chrono::duration<double>(now-report_start).count(),window=std::chrono::duration<double>(now-window_began).count();
            std::fprintf(stderr,"Frame %llu; %.2f fps average, %.2f recent; peak RSS %ld KiB; ms/frame CPU %.2f render %.2f sync %.2f composite %.2f swap %.2f audio/input/pace %.2f",(unsigned long long)(f+1),(f-first_frame+1)/elapsed,report_every/window,usage.ru_maxrss,phase_ms[0]/report_every,phase_ms[1]/report_every,phase_ms[2]/report_every,phase_ms[3]/report_every,phase_ms[4]/report_every,phase_ms[5]/report_every);
#ifndef MODEL2_ORIGINAL
            if(stock_fixed_pacing){
                const auto ms=[](auto t){return std::chrono::duration<double,std::milli>(t).count();};
                std::fprintf(stderr,"; lag_ms %.2f worst_lag_ms %.2f skipped %u max_consecutive %u rebases %u worst_sim_ms %.2f target %dx%d",
                    std::max(0.0,ms(now-next_tick)),ms(frame_deadline.worst_lag),frame_deadline.skipped,
                    frame_deadline.max_consecutive,frame_deadline.rebases,ms(frame_deadline.worst_sim),
                    vf2_render_target_size().w,vf2_render_target_size().h);
                frame_deadline.reset_window();
            }
#endif
            std::fputc('\n',stderr);
            std::fill(phase_ms,phase_ms+6,0);window_began=now;
            cpu_samples.dump(f+1);
            if(g_rom_residency)machine.rom_residency_report();
        }
    }
    if(simulation_pending){simulation_job.wait();simulation_pending=false;simulation_task_ms+=simulation_job_ms;++simulation_tasks;}
    if(queued_gpu)gpu_queue.finish();
    auto measured_end=clock::now();cpu_samples.stop(f);
#ifdef MODEL2_ORIGINAL
    if(!nvram_path.empty()&&!cabinet_nvram(machine,nvram_path,true))return 1;
    if(audio_capture&&std::fclose(audio_capture.release())!=0)audio_capture_ok=false;
    if(!audio_capture_ok){std::fprintf(stderr,"Could not write audio capture %s\n",audio_capture_path.c_str());return 1;}
    if(!no_sound_board)std::fprintf(stderr,"Model 1 sound peak: %d\n",machine.sound_peak());
    if(!coverage_path.empty()){
        FILE *file=std::fopen(coverage_path.c_str(),"w");
        if(!file){std::perror(coverage_path.c_str());return 1;}
        for(const auto &[from,to]:coverage)std::fprintf(file,"edge %06x %06x\n",from,to);
        const bool written=!std::ferror(file);
        if(std::fclose(file)!=0||!written)return 1;
    }
#endif
    if(detached){
        const bool finished=detached->finish(true);
        detached->report();
        // A resumed checkpoint runs a few warm-up ticks that the sound worker
        // starts before, so allow that many fewer records; anything shorter is a
        // truncated run and still fails.
        const uint64_t traced=f-first_frame;
        const size_t records=detached->records.size();
        if(!finished||!audio_queued||(frame_trace_path&&(records+8<traced||records>traced)))return 1;
    }
    if(frame_trace_path){
        FILE *trace=std::fopen(frame_trace_path,"w");
        if(!trace){std::perror("frame trace");return 1;}
        std::fputs("frame,sim_wait_ns,sim_task_ns,swap_end_ns,pace_deadline_ns,pace_resynced,swap_start_ns,sleep_end_ns",trace);
        static const char *stage_names[]={"sim","capture","camera","packets","prior_gpu","tile_upload",
            "submit","gpu_3d","composite","gpu_composite","flush","swap","pace"};
        if(timing.enabled)for(const char *name:stage_names)std::fprintf(trace,",%s_ms",name);
        // Composite wall vs thread CPU: a long composite that used little CPU is
        // the thread waiting or preempted, not the driver copying pixels.
        if(timing.enabled)std::fputs(",composite_cpu_ms",trace);
        // The same thread-CPU split for every other stage, so the main thread's
        // frame cost can be attributed exactly instead of from wall times.
        if(timing.enabled)for(size_t s=0;s<size_t(render_timing::count);++s){
            if(s==size_t(render_timing::composite))continue;
            std::fprintf(trace,",%s_cpu_ms",stage_names[s]);
        }
        if(trace_sim_waits)std::fputs(",sim_pool_wait_ns,geometry_job_wait_ns,sim_task_cpu_ns",trace);
        std::fputc('\n',trace);
        for(size_t i=0;i<frame_trace.size();++i){
            const auto &row=frame_trace[i];
            // Absolute tick, so a checkpoint run's rows line up with a cold boot
            // and with --capture-frames (cold boots start at first_frame 0).
            std::fprintf(trace,"%llu,%lld,%lld,%lld,%lld,%d,%lld,%lld",(unsigned long long)(first_frame+i+1),(long long)row.wait_ns,
                (long long)row.simulation_ns,(long long)row.swap_ns,(long long)row.deadline_ns,row.resynced,
                (long long)row.swap_start_ns,(long long)row.sleep_end_ns);
            if(timing.enabled)for(double v:row.stage)std::fprintf(trace,",%.4f",v);
            if(timing.enabled)std::fprintf(trace,",%.4f",row.stage_cpu[render_timing::composite]);
            if(timing.enabled)for(size_t s=0;s<size_t(render_timing::count);++s){
                if(s==size_t(render_timing::composite))continue;
                std::fprintf(trace,",%.4f",row.stage_cpu[s]);
            }
            if(trace_sim_waits)std::fprintf(trace,",%lld,%llu,%lld",(long long)row.simulation_pool_wait_ns,
                (unsigned long long)row.geometry_job_wait_ns,(long long)row.simulation_cpu_ns);
            std::fputc('\n',trace);
        }
        if(std::ferror(trace)){std::fclose(trace);std::perror("frame trace write");return 1;}
        if(std::fclose(trace)){std::perror("frame trace close");return 1;}
    }
    if(!guest_counts.finish(machine)){std::perror("guest count output");return 1;}
    if(check_mesh_handoff)std::fprintf(stderr,"Mesh handoff: %llu frames, %llu polygons, %llu exact vertices, %llu fallback polygons, %llu unclipped render entries\n",
        (unsigned long long)mesh_frames,(unsigned long long)mesh_polygons,
        (unsigned long long)mesh_vertices,(unsigned long long)mesh_fallbacks,(unsigned long long)mesh_projected);
    if(queued_gpu)gpu_queue.report();
    if(use_projected_stream)
        std::fprintf(stderr,"Projected stream: %llu frames, %llu plan fallbacks, %llu packed bytes, %llu full bytes\n",
            (unsigned long long)projected_frames,(unsigned long long)projected_fallbacks,
            (unsigned long long)projected_bytes,(unsigned long long)full_projected_bytes);
    timing.report();
    if(camera_packets)std::fprintf(stderr,"Camera-space geometry preparation: %.2f ms/frame\n",camera_prepare_ms/(f?f:1));
    if(snapshot_render&&std::getenv("VF2_GLES_STATS"))std::fprintf(stderr,"Texture snapshot bytes copied: %llu\n",(unsigned long long)snapshot.copied_texture_bytes());
    if(snapshot_render&&std::getenv("VF2_GLES_STATS"))std::fprintf(stderr,"Render preparation ms/frame: tiles %.2f, scene capture %.2f, other board %.2f, CPU packets %.2f, GPU submit %.2f\n",tile_prepare_ms/(f?f:1),scene_capture_ms/(f?f:1),(parts_ms-tile_prepare_ms-scene_capture_ms)/(f?f:1),packet_prepare_ms/(f?f:1),submit_ms/(f?f:1));
    machine.video().report_geometry_jobs(stderr);
    if(share_camera_colors)std::fprintf(stderr,"Shared camera colors: %llu frames\n",(unsigned long long)shared_color_frames);
    machine.report_scheduler_stats(stderr);
    machine.report_cooperative_fifo(stderr);
    if(pipeline&&simulation_tasks)std::fprintf(stderr,"Pipeline simulation tasks: %llu, %.2f ms/task\n",(unsigned long long)simulation_tasks,simulation_task_ms/simulation_tasks);
    if(machine.video().direct_geometry_polygons())std::fprintf(stderr,"Native geometry polygon submissions: %llu\n",(unsigned long long)machine.video().direct_geometry_polygons());
    if(repeated_frames)std::fprintf(stderr,"Repeated frames presented: %llu\n",(unsigned long long)repeated_frames);
    if(frames&&machine.z80_defer_calls())std::fprintf(stderr,"Cabinet Z80 deferred: %llu slices, %llu T-states\n",(unsigned long long)machine.z80_defer_calls(),(unsigned long long)machine.z80_defer_cycles());
    if(frames)std::fprintf(stderr,"State signature: game frame %llu, IP %08x, TGP %llu, work %016llx\n",(unsigned long long)machine.frame_number(),machine.cpu().ip(),(unsigned long long)machine.m_tgp_instructions,(unsigned long long)m2::state_hash(machine.workram().data(),machine.workram().size()));
    if(frames)std::fprintf(stderr,"TGP execution: %llu precompiled, %llu interpreted instructions\n",(unsigned long long)machine.tgp().compiled_instructions(),(unsigned long long)machine.tgp().interpreted_instructions());
    if(machine.modular_scheduler_frames())std::fprintf(stderr,"Modular scheduler frames: %llu\n",(unsigned long long)machine.modular_scheduler_frames());
    if(machine.tgp().native_instructions())std::fprintf(stderr,"Native DSP translation: %llu instructions, %llu regions, %llu helper calls\n",(unsigned long long)machine.tgp().native_instructions(),(unsigned long long)machine.tgp().native_entries(),(unsigned long long)machine.tgp().native_helpers());
    if(machine.tgp().native_translations())
        std::fprintf(stderr,"Native DSP translations: %llu (%llu resumable)\n",
                     (unsigned long long)machine.tgp().native_translations(),
                     (unsigned long long)machine.tgp().resumed_translations());
    if(machine.tgp().native_rotations())std::fprintf(stderr,"Native DSP rotations: %llu\n",(unsigned long long)machine.tgp().native_rotations());
    if(machine.tgp().resumed_rotations())std::fprintf(stderr,"Resumable DSP rotations: %llu\n",(unsigned long long)machine.tgp().resumed_rotations());
    if(machine.tgp().resumed_matrices())std::fprintf(stderr,"Resumable DSP matrix compositions: %llu\n",(unsigned long long)machine.tgp().resumed_matrices());
    if(machine.tgp().native_matrices())std::fprintf(stderr,"Native DSP matrix compositions: %llu (extended %llu)\n",(unsigned long long)machine.tgp().native_matrices(),(unsigned long long)machine.tgp().extended_matrices());
    if(machine.tgp().private_4a_resumes())std::fprintf(stderr,"DSP 4a resumes: %llu\n",(unsigned long long)machine.tgp().private_4a_resumes());
    if(machine.tgp().command32_regions())std::fprintf(stderr,"DSP command32 regions: %llu\n",(unsigned long long)machine.tgp().command32_regions());
    if(machine.tgp().native_command37s())std::fprintf(stderr,"DSP native command37: %llu\n",(unsigned long long)machine.tgp().native_command37s());
    if(machine.tgp().fused_intakes())std::fprintf(stderr,"DSP fused command intakes: %llu\n",(unsigned long long)machine.tgp().fused_intakes());
    if(machine.tgp().resume_dispatches())std::fprintf(stderr,"DSP resumed dispatches: %llu\n",(unsigned long long)machine.tgp().resume_dispatches());
    if(machine.tgp().packed_slices())std::fprintf(stderr,"DSP packed-handler slices: %llu\n",(unsigned long long)machine.tgp().packed_slices());
    if(machine.tgp().stable_program_runs())std::fprintf(stderr,"DSP stable-program slices: %llu\n",(unsigned long long)machine.tgp().stable_program_runs());
    if(machine.tgp().read_window_slices())std::fprintf(stderr,"DSP read-window slices: %llu\n",(unsigned long long)machine.tgp().read_window_slices());
    if(frames)std::fprintf(stderr,"Polygon count register reads: %llu\n",(unsigned long long)machine.polygon_count_reads());
    if(frames&&machine.tgp().compiled_blocks_run())std::fprintf(stderr,"TGP blocks: %llu runs, %llu instructions, %.2f instructions/run\n",(unsigned long long)machine.tgp().compiled_blocks_run(),(unsigned long long)machine.tgp().block_instructions(),double(machine.tgp().block_instructions())/machine.tgp().compiled_blocks_run());
if(frames&&machine.sound_scsp_updates())std::fprintf(stderr,"Sound board: 68000 %.3f ms/frame (%llu cycles, %.0f/frame; real time is 196258), SCSP+convert %.3f ms/frame (%llu updates, %.3f ms/update), peak %d\n",
    double(machine.sound_68k_ns())/f/1e6,(unsigned long long)machine.sound_68k_cycles(),
    double(machine.sound_68k_cycles())/f,
    double(machine.sound_scsp_ns())/f/1e6,
    (unsigned long long)machine.sound_scsp_updates(),double(machine.sound_scsp_ns())/machine.sound_scsp_updates()/1e6,machine.sound_peak());
    if(frames||!save_state_path.empty()){
        // The render queue is drained and any capture pixels are on the CPU.
        // Release renderer caches before hashing or serializing the final state.
        gpu.reset();
        tile_gpu.reset();
    }
    if(frames){
        std::vector<uint8_t> state;machine.save_state(state);
        if(tgp_state_probe)machine.report_tgp_service_state(stderr);
#ifdef MODEL2_ORIGINAL
        if(verify_midi)std::fprintf(stderr,"Daytona MIDI hash: %016llx\n",(unsigned long long)midi_fingerprint);
#endif
        std::fprintf(stderr,"Core state hash: %016llx\n",(unsigned long long)m2::state_hash(state.data()+model2a::STATE_HEADER,state.size()-model2a::STATE_HEADER));
        std::vector<uint8_t> geometry;machine.video().save_geometry(geometry);
        std::fprintf(stderr,"Geometry state hash: %016llx\n",(unsigned long long)m2::state_hash(geometry.data(),geometry.size()));
    }
    if(!save_state_path.empty()){
        // The checkpoint lands on RAM-backed /run. Release the captured pixels
        // first to keep the peak allocation down.
        if(!capture_pixels.empty()){
            captured=write_png(capture.c_str(),capture_pixels.data(),egl.width,egl.height);
            if(!captured)std::fprintf(stderr,"Capture failed: %s\n",capture.c_str());
            std::vector<uint32_t>().swap(capture_pixels);
        }
        std::string error;
        std::string output=save_state_path;
        if(slot_record){
            output+=".tmp.XXXXXX";
            const int fd=mkstemp(output.data());
            if(fd<0){std::perror("Create temporary slot checkpoint");return 1;}
            close(fd);
        }
        const bool saved=slot_record?
            acm_slot_checkpoint::save(machine,detached->sound_board(),output,error):
            acm_checkpoint::save(machine,output,error);
        if(!saved||
                (slot_record&&std::rename(output.c_str(),save_state_path.c_str())!=0)){
            if(slot_record)std::remove(output.c_str());
            std::fprintf(stderr,"%s\n",error.empty()?"Checkpoint publish failed":error.c_str());
            return 1;
        }
        std::fprintf(stderr,"Checkpoint saved: %s (game frame %llu)\n",save_state_path.c_str(),(unsigned long long)machine.frame_number());
    }
    if(!capture_pixels.empty()){captured=write_png(capture.c_str(),capture_pixels.data(),egl.width,egl.height);if(!captured)std::fprintf(stderr,"Capture failed: %s\n",capture.c_str());}
    if(r165_enabled)
        std::fprintf(stderr,"Daytona ordered atlas preload warmed %zu keys\n",r165_total_warmed);
    double elapsed=std::chrono::duration<double>(measured_end-began).count();rusage usage{};getrusage(RUSAGE_SELF,&usage);
    if(early_tiles)std::fprintf(stderr,"VBLANK tiles: %llu prepared, %llu staged early, %llu staged after join, %llu ownership misses, %llu declines, %llu ineligible\n",
        (unsigned long long)tile_descriptors,(unsigned long long)early_tile_frames,(unsigned long long)joined_tile_frames,
        (unsigned long long)tile_ownership_misses,(unsigned long long)tile_stage_declines,(unsigned long long)tile_ineligible);
#ifdef MODEL2_ORIGINAL
    if(reduced_cadence||adaptive_draw)
#else
    if(reduced_cadence)
#endif
        std::fprintf(stderr,"Draw cadence: %llu presented, %llu skipped; %.2f presented fps\n",
        (unsigned long long)presented,(unsigned long long)(f-presented),presented/elapsed);
    std::fprintf(stderr,"%llu frames, %.3fs, %.2f fps, peak RSS %ld KiB, capture %s\n",(unsigned long long)f,elapsed,f/elapsed,usage.ru_maxrss,captured?"saved":"none");
    return pause_exit;
}
