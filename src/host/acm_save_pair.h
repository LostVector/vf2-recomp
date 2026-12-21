#pragma once

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <string>
#include <fcntl.h>
#include <unistd.h>

namespace acm_save_pair {
inline bool exists(const std::string &path) { return access(path.c_str(),F_OK)==0; }
inline bool sync(const std::string &path) {
    int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC);
    if(fd<0)return false;
    bool ok=fsync(fd)==0;
    if(!ok && (errno==EINVAL||errno==ENOTSUP))ok=syncfs(fd)==0;
    close(fd);
    return ok;
}
inline bool remove(const std::string &path) { return unlink(path.c_str())==0||errno==ENOENT; }
inline bool rename(const std::string &from,const std::string &to) {
    return std::rename(from.c_str(),to.c_str())==0;
}

// A sole writer owns each slot while the stock menu is stopped. The pending
// BIN stays present until publication. The marker commits the recovery intent.
inline bool recover(const std::string &dir,const std::string &stem) {
    const std::string marker=stem+".transaction";
    if(exists(marker)&&exists(stem+".next.bin")){
        if(exists(stem+".prev.png")){
            if(!rename(stem+".prev.png",stem+".png"))return false;
        }else if(!exists(stem+".old-png")&&!remove(stem+".png"))return false;
        if(!sync(dir))return false;
    }
    if(!remove(marker)||!sync(dir))return false;
    return remove(stem+".next.bin")&&remove(stem+".next.png")&&
        remove(stem+".prev.png")&&remove(stem+".old-png");
}

template<class SavePng,class SaveBin>
bool publish(const std::string &dir,const std::string &stem,SavePng png,SaveBin bin) {
    if(!recover(dir,stem))return false;
    if(!png(stem+".next.png")||!bin(stem+".next.bin")||
        !sync(stem+".next.png")||!sync(stem+".next.bin"))return false;
    auto mark=[](const std::string &name){
        const int fd=open(name.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
        return fd>=0&&close(fd)==0;
    };
    if(exists(stem+".png")){
        std::error_code error;
        if(!std::filesystem::copy_file(stem+".png",stem+".prev.png",error)||
            !sync(stem+".prev.png")||!mark(stem+".old-png"))return false;
    }
    if(!sync(dir)||!mark(stem+".transaction")||!sync(dir))return false;
    if(!rename(stem+".next.png",stem+".png")||!sync(dir)||
        !rename(stem+".next.bin",stem+".bin")||!sync(dir)){
        recover(dir,stem);
        return false;
    }
    return recover(dir,stem);
}
}
