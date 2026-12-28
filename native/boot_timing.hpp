#pragma once
#include <algorithm>
#include <cstdint>

namespace trofy {
struct BootTiming {
    std::int64_t start=0,fade=-1;
    float opacity(std::int64_t now,bool ready){
        if(fade<0&&(ready||now-start>=5000000))fade=now;
        if(fade<0)return 1;
        float t=std::clamp(float(now-fade)/220000,0.f,1.f);
        return 1-t*t*(3-2*t);
    }
};
}
