#pragma once

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <fcntl.h>
#include <mntent.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace acm_usb_save {

inline constexpr char mount_path[]="/mnt/vf2";
inline constexpr char lock_path[]="/tmp/vf2-usb-write.lock";

inline bool on_stick(const std::string &dir) {
    return dir=="/mnt/vf2/vf2/savedata/VF2" || dir=="/mnt/vf2/vf2/savedata/DAYTONA";
}

class write_window {
    using clock=std::chrono::steady_clock;
    clock::time_point started{};
    int lock=-1;
    int volume=-1;
    unsigned long mount_flags=0;
    bool opened=false;

    static bool mount_info(struct statvfs &state) {
        FILE *table=setmntent("/proc/mounts","r");
        if(!table)return false;
        struct mntent entry;
        char buffer[2048];
        bool found=false;
        while(getmntent_r(table,&entry,buffer,sizeof(buffer))){
            if(std::strcmp(entry.mnt_dir,mount_path)==0){
                found=std::strcmp(entry.mnt_type,"vfat")==0;
                break;
            }
        }
        endmntent(table);
        return found&&statvfs(mount_path,&state)==0;
    }

    bool restore() {
        bool flushed=true;
        if(volume>=0){
            flushed=syncfs(volume)==0;
            close(volume);
            volume=-1;
        }else if(opened){
            // A rejected RW remount leaves the existing RO mount intact.
            struct statvfs state{};
            if(mount_info(state)&&(state.f_flag&ST_RDONLY))return true;
            // The remount may have succeeded before opening the sync fd failed.
            ::sync();
        }
        for(int attempt=0;attempt<3;++attempt){
            struct statvfs state{};
            if(mount_info(state)&&(state.f_flag&ST_RDONLY))return flushed;
            if(mount(nullptr,mount_path,nullptr,mount_flags|MS_RDONLY,nullptr)<0)
                std::fprintf(stderr,"USB_WRITE remount ro: %s\n",std::strerror(errno));
        }
        struct statvfs state{};
        return flushed&&mount_info(state)&&(state.f_flag&ST_RDONLY);
    }

public:
    static bool read_only() {
        struct statvfs state{};
        return mount_info(state)&&(state.f_flag&ST_RDONLY);
    }

    write_window()=default;
    write_window(const write_window &)=delete;
    write_window &operator=(const write_window &)=delete;
    ~write_window(){if(opened)finish(false);if(lock>=0)close(lock);}

    bool begin() {
        lock=open(lock_path,O_WRONLY|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
        if(lock<0||flock(lock,LOCK_EX|LOCK_NB)<0){
            std::fprintf(stderr,"USB_WRITE could not lock save volume: %s\n",std::strerror(errno));
            return false;
        }
        struct statvfs state{};
        if(!mount_info(state)){
            std::fprintf(stderr,"USB_WRITE no vfat mount at %s\n",mount_path);
            return false;
        }
        mount_flags=MS_REMOUNT;
        if(state.f_flag&ST_NOSUID)mount_flags|=MS_NOSUID;
        if(state.f_flag&ST_NODEV)mount_flags|=MS_NODEV;
        if(state.f_flag&ST_NOEXEC)mount_flags|=MS_NOEXEC;
        if(state.f_flag&ST_SYNCHRONOUS)mount_flags|=MS_SYNCHRONOUS;
        if(state.f_flag&ST_NOATIME)mount_flags|=MS_NOATIME;
        if(state.f_flag&ST_NODIRATIME)mount_flags|=MS_NODIRATIME;
        if(state.f_flag&ST_RELATIME)mount_flags|=MS_RELATIME;
        started=clock::now();
        opened=true;
        if(mount(nullptr,mount_path,nullptr,mount_flags,nullptr)<0){
            std::fprintf(stderr,"USB_WRITE remount rw: %s\n",std::strerror(errno));
            finish(false);
            return false;
        }
        volume=open(mount_path,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(volume<0||!mount_info(state)||(state.f_flag&ST_RDONLY)){
            finish(false);
            return false;
        }
        return true;
    }

    bool finish(bool saved) {
        const bool restored=restore();
        opened=false;
        const double ms=std::chrono::duration<double,std::milli>(clock::now()-started).count();
        std::fprintf(stderr,"USB_WRITE operation=save duration_ms=%.1f saved=%d ro=%d\n",
            ms,int(saved),int(restored));
        return saved&&restored;
    }
};

template<class Save>
bool publish(const std::string &dir,Save save) {
    if(!on_stick(dir))return save();
    write_window window;
    if(!window.begin())return false;
    return window.finish(save());
}

}
