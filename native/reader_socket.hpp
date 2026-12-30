// Single upload path for metadata, artwork and long-lived video sessions.
#pragma once
#include "artwork.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace trofy {
using ReaderClock=std::chrono::steady_clock;
struct ReaderSocket {
    int pool=-1,fd=-1,error=0;
    ReaderSocket()=default;
    ReaderSocket(const ReaderSocket&)=delete;
    ~ReaderSocket(){close();}
    void close();
    bool start(const std::atomic<bool>& cancel,ReaderClock::time_point until,
               std::unique_lock<std::mutex>& gate,std::string& stage);
    bool transfer(void* data,std::size_t size,bool sending,const std::atomic<bool>& cancel,ReaderClock::time_point until);
};
// Only the startup reader produces pixels here. The UI takes ownership on the next tick.
inline std::mutex avatar_mutex;
inline OriginalImage startup_avatar;
inline unsigned avatar_profile=0;
inline std::atomic<int> avatar_change{0}; // 2 startup pixels, 1 Web upload, -1 removed
inline bool avatar_updated=false; // Only accessed by the UI thread after image registration.
void receive_web_events();
void close_web_session();
bool web_range(unsigned profile,const std::string& key,const std::atomic<bool>& cancel,
               std::uint64_t first,std::uint64_t last,std::uint64_t& total,int& status,std::string& body);
}
