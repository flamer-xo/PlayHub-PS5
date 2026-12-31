// GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

namespace trofy {
struct StageAverage {
    double ms=0;
    bool initialized=false;
    void sample(double value) {
        ms=initialized ? ms+(value-ms)/16 : value;
        initialized=true;
    }
};

// AudioOut reports whole 1024-sample grains, slower than a 60 Hz display.
// Interpolate only the grain in flight. Starvation must freeze the clock.
constexpr int64_t audio_clock(int64_t completed, int64_t elapsed_us) {
    return completed+std::clamp<int64_t>(elapsed_us,0,1024LL*1000000/48000)/1000;
}

// Around the midpoint of two 60 Hz pictures, millisecond rounding and
// AudioOut wake jitter can alternate a drop and a repeat. Keep the current
// cadence unless the next picture is due or wins by at least 8 ms.
constexpr bool prefer_next(int64_t current,int64_t next,int64_t clock) {
    return next<=clock || (next<=clock+8 && clock-current>=next-clock+8);
}

struct HudRefresh {
    int64_t next=0;
    bool due(bool visible,bool changed,int64_t now) {
        if(!visible){ next=0; return false; }
        if(!changed && now<next)return false;
        next=now+1000000;
        return true;
    }
};

struct PlaneRotation {
    int width=0,height=0,depth=0;
    unsigned slot=0;
    int64_t pts=-1;
    bool matches(int w,int h,int bits) const {
        return width==w && height==h && depth==bits;
    }
    bool advance(int w,int h,int bits,int64_t timestamp) {
        if(!matches(w,h,bits))*this={w,h,bits};
        if(pts==timestamp)return false;
        // Cap the *additional* GPU store at 9 MiB. UHD uses the
        // original single store (a second 10-bit frame costs 24 MiB).
        if(pts>=0 && int64_t(w)*h*3*(bits>8?2:1)/2<=9*1024*1024)slot^=1;
        pts=timestamp;
        return true;
    }
};
}
