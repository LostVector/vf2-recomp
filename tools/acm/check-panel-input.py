#!/usr/bin/env python3
"""Replay cabinet evdev events against the archived and current controls classes."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

PRELUDE = r'''
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <linux/input.h>
#include <thread>
#include <vector>
static int stopping, steps;
enum class game_stop { normal, chord, escape, power };
[[maybe_unused]] static game_stop stop_cause=game_stop::normal;
static std::deque<input_event> events;
static int fixture_open(const char *path,int,...){
    return std::strcmp(path,"/dev/input/event0")==0?10:-1;
}
static int fixture_close(int){return 0;}
static int fixture_ioctl(int,unsigned long,void *){return 0;}
static long fixture_read(int,void *buffer,unsigned long){
    if(events.empty()){errno=EAGAIN;return -1;}
    *static_cast<input_event*>(buffer)=events.front();
    events.pop_front();
    return sizeof(input_event);
}
static void step_panel_volume(int delta){steps+=delta;}
#define open fixture_open
#define close fixture_close
#define ioctl fixture_ioctl
#define read fixture_read
'''
HARNESS = r'''
static void send(unsigned code,int value,unsigned type=EV_KEY){
    input_event event{};
    event.type=type;event.code=code;event.value=value;
    events.push_back(event);
}
static void sample(controls &pad,const char *label,[[maybe_unused]] bool race=false,[[maybe_unused]] bool manual=false){
    uint8_t ports[4];
    steps=0;
    POLL
    std::printf("%s %02x %02x %02x %02x volume=%d\n",label,
                ports[0],ports[1],ports[2],ports[3],steps);
}
int main(){
    setenv("ACM_STICK_CONTROLS","1",1);
    setenv("DAYTONA_STOCK_OVERLAY","1",1);
    controls pad;
    const unsigned buttons[]={KEY_A,KEY_B,KEY_C,KEY_X,KEY_Y,KEY_Z,
        KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_F1,KEY_ENTER,KEY_5};
    for(unsigned key:buttons){
        send(key,1);char label[32];std::snprintf(label,sizeof(label),"key-%u",key);
        sample(pad,label);send(key,0);sample(pad,"release");
    }
    send(KEY_F2,1);sample(pad,"coin-held");
    send(KEY_F2,0);sample(pad,"coin-release");
    send(KEY_F2,1);send(KEY_Z,1);sample(pad,"volume-up");
    send(KEY_Z,2);sample(pad,"auto-repeat");
    send(KEY_Z,0);send(KEY_F2,0);sample(pad,"volume-release");
    send(KEY_F2,1);send(KEY_C,1);sample(pad,"volume-down");
    send(KEY_C,0);send(KEY_F2,0);sample(pad,"volume-release");
#ifdef MODEL2_ORIGINAL
    for(int n=0;n<4;++n){
        send(KEY_F1,1);sample(pad,"camera-held",true);
        send(KEY_F1,2);sample(pad,"camera-held",true);
        send(KEY_F1,0);sample(pad,"camera",true);
    }
    sample(pad,"manual-first",true,true);
    for(unsigned key:{KEY_C,KEY_C,KEY_C,KEY_C,KEY_Z,KEY_Z,KEY_Z,KEY_Z}){
        send(key,1);sample(pad,"shift",true,true);
        send(key,2);sample(pad,"shift-held",true,true);
        send(key,0);sample(pad,"shift-release",true,true);
    }
    send(KEY_F2,1);send(KEY_C,1);sample(pad,"manual-volume",true,true);
    send(KEY_C,0);send(KEY_F2,0);sample(pad,"manual-volume-release",true,true);
    send(KEY_C,1);sample(pad,"auto-shift",true,false);
    send(KEY_C,0);sample(pad,"auto-release",true,false);
    send(KEY_F1,1);sample(pad,"quit-start-first",true);
    send(KEY_F2,1);sample(pad,"quit-hold",true);
    std::this_thread::sleep_for(std::chrono::milliseconds(2050));
    sample(pad,"quit-fired",true);
    if(!stopping||stop_cause!=game_stop::chord)std::abort();
    send(KEY_F2,0);sample(pad,"quit-release-coin",true);
    send(KEY_F1,0);sample(pad,"quit-release-start",true);
    send(KEY_LEFT,1);sample(pad,"left-held");
    send(SYN_DROPPED,0,EV_SYN);send(SYN_REPORT,0,EV_SYN);sample(pad,"resynced");
#endif
}
'''

def run(source, chord, output, label, daytona=False):
    body = re.search(r"^class controls \{.*?^\};", source.read_text(encoding="utf-8"), re.M|re.S)
    assert body, source
    poll = "steps=pad.poll(ports);" if "int poll(" in body[0] else "pad.poll(ports);"
    if daytona and "bool racing=false" in body[0]:
        poll = "pad.poll(ports,race,manual);"
    unit = output / f"{label}.cpp"
    unit.write_text(PRELUDE + chord.read_text(encoding="utf-8").replace("#pragma once", "") + "\n" + body[0] +
                    HARNESS.replace("POLL", poll), encoding="utf-8")
    binary = output / label
    flags = ["-DMODEL2_ORIGINAL"] if daytona else []
    subprocess.run(["c++", "-std=c++20", *flags, str(unit), "-o", str(binary)], check=True)
    return subprocess.check_output([str(binary)], text=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archived_frontend",type=Path)
    parser.add_argument("archived_volume_chord",type=Path)
    parser.add_argument("current_frontend",type=Path)
    parser.add_argument("--daytona-baseline", type=Path)
    args=parser.parse_args()
    chord=args.current_frontend.with_name("acm_volume_chord.h")
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        old=run(args.archived_frontend,args.archived_volume_chord,root,"vf2-old")
        new=run(args.current_frontend,chord,root,"vf2-stick")
        print("Archived VF2:\n"+old+"R304 VF2:\n"+new,end="")
        assert old==new,"VF2 panel ports or volume steps diverged"
        daytona=run(args.current_frontend,chord,root,"daytona-stick",True)
        print("Daytona:\n"+daytona,end="")
        if args.daytona_baseline:
            baseline=run(args.daytona_baseline,chord,root,"daytona-baseline",True)
            stable={"key-30","key-48","key-45","key-21","key-105","key-106",
                    "key-103","key-108","key-59","key-28","key-6","coin-held",
                    "coin-release","volume-up","volume-down","volume-release",
                    "left-held","resynced"}
            def inputs(trace):
                return [line for line in trace.splitlines() if line.split()[0] in stable]
            assert inputs(baseline)==inputs(daytona),"unchanged Daytona controls diverged"
            print("Daytona baseline input regression passed")
        sequence=[line.split()[1:3] for line in daytona.splitlines() if line.startswith("camera ")]
        assert len({tuple(row) for row in sequence})==4,sequence
        assert "camera-held ef ff ff ff volume=0" in daytona
        shifts=[line.split()[4] for line in daytona.splitlines() if line.startswith("shift ")]
        assert shifts==["fb","f7","ef","ef","f7","fb","fd","fd"],shifts
        assert "manual-first ff ff ff fd volume=0" in daytona
        assert "manual-volume ff ff ff fd volume=-1" in daytona
        assert "auto-shift ff ff ff ff volume=0" in daytona
        assert "quit-release-start ff ff ff ff volume=0" in daytona
        assert "left-held ff ff fe ff volume=0" in daytona
        assert "resynced ff ff ff ff volume=0" in daytona
        assert "volume-up ff ff ff ff volume=1" in daytona
        assert "volume-down ff ff ff ff volume=-1" in daytona

if __name__=="__main__":
    main()
