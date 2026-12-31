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
// Bounded multi-block LRU RAM read cache (<= 4.0 MiB exact, 2.0 MiB fallback).
// Only the producer thread calls the underlying reader. Seeks NEVER discard
// cached blocks, so non-interleaved MP4 video/audio chunk switches hit RAM.
template<class Reader> class VideoReadAhead {
    static constexpr size_t block_size = 128 * 1024;
    static constexpr size_t max_blocks = 31;      // 31 cached + 1 fetch scratch = 4.0 MiB exact
    static constexpr size_t fallback_blocks = 15; // 15 cached + 1 fetch scratch = 2.0 MiB fallback
    static constexpr int64_t max_prefetch_ahead = 8; // 1 MiB sequential read-ahead

    struct Block {
        unsigned char* data = nullptr;
        int64_t index = -1;
        size_t len = 0;
        uint64_t touched = 0;
        bool valid = false;
    };

    Reader& reader;
    std::atomic<bool>& cancel;
    std::mutex mutex;
    std::condition_variable changed;
    pthread_t thread{};
    bool thread_started = false;
    unsigned char* pool = nullptr;
    unsigned char* fetch_buf = nullptr;
    size_t num_blocks = 0;
    Block blocks[max_blocks]{};

    int64_t cursor = 0;
    int64_t length = 0;
    int64_t demand_block = -1;
    int64_t demand_failed_block = -1;
    int demand_error = 0;
    int64_t last_demand_block = -1;
    int64_t last_read_end = 0;
    unsigned seq_run = 0;
    uint64_t tick = 0;
    bool stopping = false;

    // Owned exclusively by the producer thread.
    int64_t reader_pos = -1;

    std::atomic<uint64_t> cache_hits_{0};
    std::atomic<uint64_t> cache_misses_{0};
    std::atomic<uint64_t> reader_seeks_{0};

    int find_block_locked(int64_t idx) const {
        for (size_t i = 0; i < num_blocks; ++i) {
            if (blocks[i].valid && blocks[i].index == idx) return static_cast<int>(i);
        }
        return -1;
    }

    int64_t choose_next_fetch_locked() {
        if (demand_block >= 0) {
            if (find_block_locked(demand_block) >= 0) {
                demand_block = -1;
            } else if (demand_block * static_cast<int64_t>(block_size) < length) {
                return demand_block;
            } else {
                demand_block = -1;
            }
        }
        if (length <= 0 || cursor >= length) return -1;
        const int64_t cur_block = cursor / static_cast<int64_t>(block_size);
        // Only prefetch sequentially once the stream shows sequential motion
        // (or at stream start) so random MP4 audio chunk jumps fetch just 1 block.
        const int64_t ahead = (seq_run > 0 || cur_block == 0) ? max_prefetch_ahead : 0;
        for (int64_t step = 0; step <= ahead; ++step) {
            const int64_t idx = cur_block + step;
            if (idx * static_cast<int64_t>(block_size) >= length) break;
            if (find_block_locked(idx) < 0) return idx;
        }
        return -1;
    }

    void produce() {
        std::unique_lock lock(mutex);
        while (true) {
            int64_t target = -1;
            changed.wait(lock, [&] {
                if (stopping || cancel.load()) return true;
                target = choose_next_fetch_locked();
                return target >= 0;
            });
            if (stopping || cancel.load()) return;
            const int64_t offset = target * static_cast<int64_t>(block_size);
            const size_t want = static_cast<size_t>(std::min<int64_t>(
                static_cast<int64_t>(block_size), length - offset));
            const bool need_seek = (reader_pos != offset);
            unsigned char* buf = fetch_buf;
            lock.unlock();

            int got = 0;
            if (want > 0) {
                bool seek_ok = true;
                if (need_seek) {
                    reader_seeks_.fetch_add(1, std::memory_order_relaxed);
                    seek_ok = (reader.seek(offset, 0) == offset);
                }
                if (seek_ok) {
                    size_t total = 0;
                    while (total < want && !cancel.load()) {
                        const int n = reader.read(buf + total, static_cast<int>(want - total), cancel);
                        if (n <= 0) {
                            if (total == 0) got = n;
                            break;
                        }
                        total += static_cast<size_t>(n);
                    }
                    if (total > 0) got = static_cast<int>(total);
                    reader_pos = (got >= 0) ? offset + got : -1;
                } else {
                    got = -1;
                    reader_pos = -1;
                }
            }

            lock.lock();
            if (stopping) return;
            if (got > 0) {
                int slot = find_block_locked(target);
                if (slot < 0) {
                    slot = 0;
                    for (size_t i = 0; i < num_blocks; ++i) {
                        if (!blocks[i].valid) { slot = static_cast<int>(i); break; }
                        if (blocks[i].touched < blocks[slot].touched) slot = static_cast<int>(i);
                    }
                }
                std::swap(fetch_buf, blocks[slot].data);
                blocks[slot].index = target;
                blocks[slot].len = static_cast<size_t>(got);
                blocks[slot].touched = ++tick;
                blocks[slot].valid = true;
                if (target == demand_block) {
                    demand_block = -1;
                    demand_failed_block = -1;
                    demand_error = 0;
                }
            } else {
                if (target == demand_block) {
                    demand_block = -1;
                    demand_failed_block = target;
                    demand_error = got;
                } else if (got < 0) {
                    seq_run = 0;
                }
            }
            changed.notify_all();
        }
    }

public:
    VideoReadAhead(Reader& source, std::atomic<bool>& flag) : reader(source), cancel(flag) {}

    bool start() {
        stop();
        length = reader.size();
        cursor = 0;
        demand_block = -1;
        demand_failed_block = -1;
        demand_error = 0;
        last_demand_block = -1;
        last_read_end = 0;
        seq_run = 0;
        tick = 0;
        stopping = false;
        reader_pos = -1;
        cache_hits_.store(0, std::memory_order_relaxed);
        cache_misses_.store(0, std::memory_order_relaxed);
        reader_seeks_.store(0, std::memory_order_relaxed);

        num_blocks = max_blocks;
        pool = static_cast<unsigned char*>(std::malloc((num_blocks + 1) * block_size));
        if (!pool) {
            num_blocks = fallback_blocks;
            pool = static_cast<unsigned char*>(std::malloc((num_blocks + 1) * block_size));
        }
        if (!pool) { num_blocks = 0; return false; }

        for (size_t i = 0; i < num_blocks; ++i) {
            blocks[i] = {pool + i * block_size, -1, 0, 0, false};
        }
        fetch_buf = pool + num_blocks * block_size;

        if (pthread_create(&thread, nullptr, [](void* p) -> void* {
            static_cast<VideoReadAhead*>(p)->produce();
            return nullptr;
        }, this)) {
            std::free(pool);
            pool = nullptr;
            fetch_buf = nullptr;
            num_blocks = 0;
            for (auto& b : blocks) b = {};
            return false;
        }
        thread_started = true;
        return true;
    }

    void stop() {
        if (thread_started) {
            { std::lock_guard lock(mutex); stopping = true; }
            changed.notify_all();
            pthread_join(thread, nullptr);
            thread_started = false;
        }
        if (pool) {
            std::free(pool);
            pool = nullptr;
        }
        fetch_buf = nullptr;
        num_blocks = 0;
        for (auto& b : blocks) b = {};
    }

    ~VideoReadAhead() { stop(); }

    uint64_t cache_hits() const { return cache_hits_.load(std::memory_order_relaxed); }
    uint64_t cache_misses() const { return cache_misses_.load(std::memory_order_relaxed); }
    uint64_t reader_seeks() const { return reader_seeks_.load(std::memory_order_relaxed); }

    int read(unsigned char* dst, int size) {
        if (size <= 0) return 0;
        if (!pool || !thread_started) return reader.read(dst, size, cancel);
        std::unique_lock lock(mutex);
        if (cancel.load()) return -2;
        if (cursor >= length) return 0;
        int copied = 0;
        while (copied < size && cursor < length) {
            const int64_t idx = cursor / static_cast<int64_t>(block_size);
            const size_t off = static_cast<size_t>(cursor % static_cast<int64_t>(block_size));
            const int slot = find_block_locked(idx);
            if (slot >= 0) {
                auto& blk = blocks[slot];
                blk.touched = ++tick;
                if (off >= blk.len) {
                    return copied > 0 ? copied : 0;
                }
                const size_t take = std::min(static_cast<size_t>(size - copied), blk.len - off);
                std::memcpy(dst + copied, blk.data + off, take);
                const int64_t before = cursor;
                copied += static_cast<int>(take);
                cursor += static_cast<int64_t>(take);
                if (idx != last_demand_block) {
                    seq_run = (last_read_end == before) ? std::min(seq_run + 1, 16u) : 0u;
                    last_demand_block = idx;
                }
                last_read_end = cursor;
                cache_hits_.fetch_add(1, std::memory_order_relaxed);
                changed.notify_one();
                continue;
            }
            if (copied > 0) {
                if (demand_block < 0) demand_block = idx;
                changed.notify_one();
                return copied;
            }
            cache_misses_.fetch_add(1, std::memory_order_relaxed);
            seq_run = (last_read_end == cursor) ? std::min(seq_run + 1, 16u) : 0u;
            demand_block = idx;
            demand_failed_block = -1;
            changed.notify_all();
            changed.wait(lock, [&] {
                return cancel.load() || stopping || find_block_locked(idx) >= 0 || demand_failed_block == idx;
            });
            if (cancel.load()) return -2;
            if (stopping) return -1;
            if (find_block_locked(idx) < 0 && demand_failed_block == idx) {
                demand_failed_block = -1;
                return demand_error;
            }
        }
        return copied;
    }

    int64_t seek(int64_t offset, int whence) {
        if (!pool || !thread_started) return reader.seek(offset, whence);
        whence &= ~0x20000;
        if (whence == 0x10000) return length;
        if (whence < 0 || whence > 2) return -1;
        std::lock_guard lock(mutex);
        const auto base = whence == 2 ? length : whence == 1 ? cursor : 0;
        const auto next = base + std::clamp(offset, -base, length - base);
        if (next != cursor) {
            cursor = next;
            const int64_t idx = (length > 0 && cursor < length) ? (cursor / static_cast<int64_t>(block_size)) : -1;
            if (idx >= 0 && find_block_locked(idx) < 0) {
                demand_block = idx;
                demand_failed_block = -1;
            }
            changed.notify_one();
        }
        return cursor;
    }
};
}
