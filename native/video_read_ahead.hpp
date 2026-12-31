// GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <pthread.h>

namespace trofy {
// Only the producer touches the underlying reader. A seek invalidates any
// outstanding transfer without holding a mutex across socket I/O.
template<class Reader> class VideoReadAhead {
    static constexpr size_t capacity = 4 * 1024 * 1024;
    Reader& reader;
    std::atomic<bool>& cancel;
    std::mutex mutex;
    std::condition_variable changed;
    pthread_t thread{};
    unsigned char* ring = nullptr;
    size_t head = 0, used = 0;
    int64_t cursor = 0, length = 0;
    unsigned generation = 0;
    int status = 1;
    bool stopping = false;

    void produce() {
        std::unique_lock lock(mutex);
        while (true) {
            changed.wait(lock,[&]{return stopping || (status > 0 && used < capacity);});
            if (stopping) return;
            const auto version = generation;
            const auto pos = cursor + static_cast<int64_t>(used);
            const auto tail = (head + used) % capacity;
            const auto count = std::min({capacity-used, capacity-tail, size_t(512*1024)});
            lock.unlock();
            int n = reader.seek(pos,0)==pos ? reader.read(ring+tail,count,cancel) : -1;
            lock.lock();
            if (version != generation) continue;
            if (n > 0) used += n;
            else status = n;
            changed.notify_one();
        }
    }
public:
    VideoReadAhead(Reader& source, std::atomic<bool>& flag):reader(source),cancel(flag){}
    bool start() {
        length = reader.size();
        cursor = head = used = generation = 0;
        stopping = false;
        status = 1;
        ring = static_cast<unsigned char*>(std::malloc(capacity));
        if (!ring) return false;
        if (pthread_create(&thread,nullptr,[](void* p)->void*{
            static_cast<VideoReadAhead*>(p)->produce();
            return nullptr;
        },this)) { std::free(ring); ring=nullptr; return false; }
        return true;
    }
    void stop() {
        if (!ring) return;
        { std::lock_guard lock(mutex); stopping = true; }
        changed.notify_all();
        pthread_join(thread,nullptr);
        std::free(ring);
        ring = nullptr;
    }
    ~VideoReadAhead() { stop(); }
    int read(unsigned char* dst, int size) {
        if (!ring) return reader.read(dst,size,cancel);
        std::unique_lock lock(mutex);
        changed.wait(lock,[&]{return used || status<=0 || cancel.load();});
        if (cancel) return -2;
        if (!used) return status;
        const auto n = std::min({used,capacity-head,size_t(size)});
        std::memcpy(dst,ring+head,n);
        head = (head+n)%capacity;
        cursor += n;
        used -= n;
        changed.notify_one();
        return static_cast<int>(n);
    }
    int64_t seek(int64_t offset, int whence) {
        if (!ring) return reader.seek(offset,whence);
        whence &= ~0x20000;
        if (whence==0x10000) return length;
        if (whence<0 || whence>2) return -1;
        std::lock_guard lock(mutex);
        const auto base = whence==2 ? length : whence==1 ? cursor : 0;
        const auto next = base + std::clamp(offset,-base,length-base);
        if (next!=cursor) {
            if (next > cursor && static_cast<size_t>(next - cursor) <= used) {
                const auto skip = static_cast<size_t>(next - cursor);
                head = (head + skip) % capacity;
                cursor = next;
                used -= skip;
                changed.notify_one();
                return cursor;
            }
            ++generation;
            cursor=next;
            used=head=0;
            status=1;
            changed.notify_one();
        }
        return cursor;
    }
};
}
