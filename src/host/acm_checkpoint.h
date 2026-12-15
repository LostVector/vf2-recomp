// Cabinet checkpoints store numeric core and geometry state. Version 2 adds
// the detached sound board in a bounded zstd frame.
#pragma once
#include "../machine/model2a.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <zlib.h>
namespace acm_checkpoint {
using payload_stream = FILE *(*)(FILE *, bool writing);
constexpr int rejected_slot = 72;
constexpr size_t max_sound_payload = 2 * 1024 * 1024;
struct header {
    char magic[8]={'V','F','2','A','C','M','1',0};
    uint32_t version=1,bits=sizeof(void*)*8;
    uint64_t rom=0;
    uint32_t core_size=0,geometry_size=0,crc=0,sound_size=0;
};
static_assert(sizeof(header)==40);
inline uint32_t checksum(const std::vector<uint8_t>&a,const std::vector<uint8_t>&b){
    return crc32(crc32(0,a.data(),a.size()),b.data(),b.size());
}
// Cabinet slots carry a separate detached sound board. Hold the main
// machine's own board. The legacy timing experiment can lift that guard.
inline bool sound_guard(model2a &m,std::string &error){
    if(m.sound()&&!std::getenv("VF2_AUDIO_EXPERIMENT")){error="Checkpoints require --no-sound-board";return false;}
    return true;
}
inline bool save(model2a &m,const std::string &path,std::string &error,std::span<const uint8_t> audio={},payload_stream stream=nullptr){
    if(!sound_guard(m,error))return false;
    if(audio.size()>max_sound_payload){error="Checkpoint sound payload too large";return false;}
    // The core is streamed straight to the file: building its 7 MB buffer
    // exhausts the Mini's RAM beside the render caches (the kernel kills the
    // process). The geometry part is small (a few hundred KB) and stays a vector.
    FILE *f=std::fopen(path.c_str(),"wb");if(!f){error="Cannot create checkpoint "+path;return false;}
    header h;
    bool ok=std::fwrite(&h,1,sizeof h,f)==sizeof h;
    size_t core_size=0;
    // The CRC is accumulated as the bytes are written, so nothing is read back.
    if(stream&&audio.empty()){std::fclose(f);error="Compressed slots require sound state";return false;}
    FILE *payload=ok&&stream?stream(f,true):f;
    if(!payload){std::fclose(f);error="Cannot open compressed checkpoint stream";return false;}
    m2::FileStateWriter w(payload);
    if(ok)ok=m.save_state_file(w,core_size);
    std::vector<uint8_t> geometry;
    if(ok){m.video().save_geometry(geometry);if(!geometry.empty())w.bytes(geometry.data(),geometry.size());}
    ok=ok&&!w.failed;
    if(ok&&!audio.empty()){
        w.bytes(audio.data(),audio.size());
        h.version=stream?3:2;h.sound_size=audio.size();ok=!w.failed;
    }
    if(payload!=f&&std::fclose(payload))ok=false;
    if(ok)ok=std::fflush(f)==0;
    h.rom=m.rom_hash();h.core_size=core_size;h.geometry_size=geometry.size();h.crc=w.crc;
    if(ok)ok=std::fseek(f,0,SEEK_SET)==0&&std::fwrite(&h,1,sizeof h,f)==sizeof h;
    if(std::fclose(f))ok=false;
    if(!ok)error="Checkpoint write failed";return ok;
}
inline bool load(model2a &m,const std::string &path,std::string &error,std::vector<uint8_t> *audio=nullptr,payload_stream stream=nullptr,uint32_t *version_out=nullptr){
    if(!sound_guard(m,error))return false;
    FILE *f=std::fopen(path.c_str(),"rb");if(!f){error="Cannot open checkpoint "+path;return false;}
    header h,expected;
    bool ok=std::fread(&h,1,sizeof h,f)==sizeof h;
    const bool compressed=h.version==3;
    const bool version=audio?(h.version==2||(compressed&&stream)):h.version==1;
    if(!ok||std::memcmp(h.magic,expected.magic,8)||!version||
       (audio&&(!h.sound_size||h.sound_size>max_sound_payload))||h.bits!=sizeof(void*)*8||h.rom!=m.rom_hash()||h.core_size<m.fixed_state_size()||h.core_size>16*1024*1024||h.geometry_size>4*1024*1024){std::fclose(f);error="Incompatible checkpoint header";return false;}
    std::vector<uint8_t> core(h.core_size),geometry(h.geometry_size);
    if(audio)audio->resize(h.sound_size);
    FILE *payload=compressed?stream(f,false):f;
    if(!payload){std::fclose(f);error="Cannot open compressed checkpoint stream";return false;}
    ok=std::fread(core.data(),1,core.size(),payload)==core.size()&&
        std::fread(geometry.data(),1,geometry.size(),payload)==geometry.size()&&
        (!audio||std::fread(audio->data(),1,audio->size(),payload)==audio->size())&&
        std::fgetc(payload)==EOF&&!std::ferror(payload);
    if(payload!=f&&std::fclose(payload))ok=false;
    std::fclose(f);
    uint32_t crc=ok?checksum(core,geometry):0;
    if(ok&&audio)crc=crc32(crc,audio->data(),audio->size());
    if(!ok||crc!=h.crc){error="Checkpoint is truncated or has a CRC mismatch";return false;}
    if(std::getenv("VF2_CHECK_HASH"))std::fprintf(stderr,"CHECK file core %016llx geometry %016llx\n",
        (unsigned long long)m2::state_hash(core.data()+model2a::STATE_HEADER,core.size()-model2a::STATE_HEADER),
        (unsigned long long)m2::state_hash(geometry.data(),geometry.size()));
    if(!m.load_state(core.data(),core.size())){error="Checkpoint core state validation failed";return false;}
    if(!m.video().load_geometry(geometry.data(),geometry.size())){error="Checkpoint geometry state validation failed";return false;}
    if(version_out)*version_out=h.version;
    return true;
}
}
