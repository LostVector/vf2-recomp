#pragma once
#include <cstdlib>
#include <cstring>

namespace daytona_vertical_atlas {

inline bool enabled() {
    static const bool value = std::getenv("DAYTONA_ATLAS_SPAN") != nullptr;
    return value;
}

inline bool horizontal() {
    static const bool value = std::getenv("DAYTONA_ATLAS_SPAN_HORIZONTAL") != nullptr;
    return value;
}

struct texture_key { unsigned sheet, x, y, width, height, span = 3; };
inline constexpr texture_key beginner_materials[] = {
    {1,384,384,128,128,3},
    {1,896,128,128,128,3},
    {1,864,352,32,32,1},
    {1,960,256,64,256,3},
    {0,256,256,64,256,3},
    {1,768,448,64,64,3},
    {0,576,960,64,64,3},
    {1,832,288,32,32,2},
};
inline constexpr texture_key expert_materials[] = {
    {0,256,896,128,128,3},
    {0,480,512,32,256,3},
    {1,768,448,64,64,2},
    {1,640,128,64,64,1},
    {1,704,128,64,64,3},
    {0,384,0,64,256,3},
    {1,832,288,32,32,2},
    {1,832,448,64,64,3},
};

inline unsigned course_profile() {
    static const unsigned profile = [] {
        const char *name = std::getenv("DAYTONA_ATLAS_SPAN_PROFILE");
        if (name && std::strcmp(name, "beginner") == 0) return 1u;
        if (name && std::strcmp(name, "expert") == 0) return 2u;
        return 0u;
    }();
    return profile;
}

inline unsigned repeat_u(unsigned code){return 1u<<(code&3);}
inline unsigned repeat_v(unsigned code){return 1u<<(code>>2);}
inline bool use_wide_spans(){
    static const bool enabled=std::getenv("DAYTONA_ATLAS_SPAN_WIDE")!=nullptr;
    return enabled;
}
inline constexpr texture_key beginner_wide[] = {
    {0,256,256,64,256,5},
    {0,576,960,64,64,9},
    {0,704,608,32,32,4},
    {0,736,608,32,32,8},
    {0,960,0,64,64,5},
    {1,384,384,128,128,10},
    {1,576,192,32,64,4},
    {1,640,128,64,64,1},
    {1,704,128,64,64,5},
    {1,768,448,64,64,5},
    {1,832,288,32,32,8},
    {1,832,448,64,64,9},
    {1,864,320,32,32,2},
    {1,864,352,32,32,2},
    {1,896,128,128,128,10},
    {1,960,256,64,256,5},
};
inline constexpr texture_key intermediate_wide[] = {
    {0,512,512,128,128,5},
    {0,512,640,128,128,9},
    {0,1280,192,128,64,10},
    {0,1600,384,64,64,6},
    {0,1600,448,32,64,5},
    {0,1632,448,32,64,8},
    {0,1760,384,32,64,8},
    {1,384,384,128,128,6},
    {1,576,192,32,64,4},
    {1,640,128,64,64,1},
    {1,704,128,64,64,5},
    {1,768,448,64,64,4},
    {1,832,288,32,32,9},
    {1,832,448,64,64,9},
    {1,896,128,128,128,6},
    {1,960,256,64,256,6},
};
inline constexpr texture_key expert_wide[] = {
    {0,256,896,128,128,6},
    {0,384,0,64,256,5},
    {0,480,512,32,256,5},
    {1,576,192,32,64,4},
    {1,640,128,64,64,1},
    {1,704,128,64,64,5},
    {1,768,448,64,64,4},
    {1,832,288,32,32,8},
    {1,832,448,64,64,9},
};

inline bool use_axis_ties() {
    static const bool enabled=std::getenv("DAYTONA_ATLAS_SPAN_AXIS_TIES")!=nullptr;
    return enabled;
}

template<class Material>
unsigned selected(const Material &p, int band) {
#ifndef MODEL2_ORIGINAL
    return 0;
#else
    if (!enabled() || (p.renderer & 3) != 2 || !p.wrapx || !p.wrapy ||
        (band < 0 && p.utex) || p.texh > 256) return false;
    if constexpr (requires { p.mirrorx; p.mirrory; })
        if (p.mirrorx || p.mirrory) return false;
    static constexpr texture_key materials[] = {
        {1, 960, 256, 64, 256}, {1, 832, 288, 32, 32}, {1, 896, 128, 128, 128},
        {0, 512, 512, 128, 128}, {0, 1280, 192, 128, 64}, {0, 512, 640, 128, 128},
        {1, 384, 384, 128, 128}, {1, 768, 448, 64, 64},
    };
    const auto matches = [&](const auto &selected_materials) {
        for (const auto &m : selected_materials)
            if (p.sheet == m.sheet && p.texx == m.x && p.texy == m.y &&
                p.texw == m.width && p.texh == m.height)
                {
                if(use_wide_spans())return m.span;
                const unsigned legacy=horizontal()?(use_axis_ties()?m.span:3u):2u;
                return (legacy&1)|((legacy&2)<<1);
            }
        return 0u;
    };
    if(use_wide_spans()){
        switch(course_profile()){
        case 1: return matches(beginner_wide);
        case 2: return matches(expert_wide);
        default: return matches(intermediate_wide);
        }
    }
    switch (course_profile()) {
    case 1: return matches(beginner_materials);
    case 2: return matches(expert_materials);
    default: return matches(materials);
    }
#endif
}

}
