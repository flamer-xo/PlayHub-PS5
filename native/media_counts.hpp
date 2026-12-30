// GPL-3.0-or-later
#pragma once
namespace trofy {
struct MediaCounts {
    unsigned total=0,photos=0,videos=0;
    void add(bool video){
        ++total;
        if(video)++videos;
        else ++photos;
    }
};
}
