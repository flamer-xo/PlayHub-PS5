// Host unit test proving tiered native arena fallback and 4K-safe pool scaling.
#include "../native/image_budget.hpp"
#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    using namespace trofy;
    constexpr std::size_t mib = kBudgetMiB;
    constexpr std::size_t max_capture_bytes = 8388608u * 4u; // 32 MiB max valid photo input

    // Tier order must be largest-first down to 192 MiB.
    static_assert(kArenaTiersMiB[0] == 320u);
    static_assert(kArenaTiersMiB[1] == 256u);
    static_assert(kArenaTiersMiB[2] == 224u);
    static_assert(kArenaTiersMiB[3] == 192u);

    // 1. Plenty of flexible memory -> maps top 320 MiB tier.
    {
        std::vector<std::size_t> tried;
        const std::size_t got = select_arena_bytes(448u * mib, true, kArenaReserveBytes, [&](std::size_t sz) {
            tried.push_back(sz);
            return true;
        });
        assert(got == 320u * mib);
        assert(tried.size() == 1 && tried[0] == 320u * mib);
    }

    // 2. Typical PS5 post-GL flexible memory (~380 MiB) -> skips 320 (needs 416), picks 256.
    {
        std::vector<std::size_t> tried;
        const std::size_t got = select_arena_bytes(380u * mib, true, kArenaReserveBytes, [&](std::size_t sz) {
            tried.push_back(sz);
            return true;
        });
        assert(got == 256u * mib);
        assert(tried.size() == 1 && tried[0] == 256u * mib);
    }

    // 3. Tight flexible memory (~330 MiB) -> picks 224 MiB.
    {
        const std::size_t got = select_arena_bytes(330u * mib, true, kArenaReserveBytes, [](std::size_t) { return true; });
        assert(got == 224u * mib);
    }

    // 4. Very tight flexible memory (~250 MiB) -> always attempts 192 MiB floor instead of failing.
    {
        std::vector<std::size_t> tried;
        const std::size_t got = select_arena_bytes(250u * mib, true, kArenaReserveBytes, [&](std::size_t sz) {
            tried.push_back(sz);
            return true;
        });
        assert(got == 192u * mib);
        assert(tried.size() == 1 && tried[0] == 192u * mib);
    }

    // 5. Larger reservations fail due to fragmentation -> gracefully falls back 320->256->224->192.
    {
        std::vector<std::size_t> tried;
        const std::size_t got = select_arena_bytes(448u * mib, true, kArenaReserveBytes, [&](std::size_t sz) {
            tried.push_back(sz);
            return sz <= 192u * mib;
        });
        assert(got == 192u * mib);
        assert((tried == std::vector<std::size_t>{320u * mib, 256u * mib, 224u * mib, 192u * mib}));
    }

    // 6. Unknown flexible memory size -> still cascades down cleanly when large map fails.
    {
        std::vector<std::size_t> tried;
        const std::size_t got = select_arena_bytes(0, false, kArenaReserveBytes, [&](std::size_t sz) {
            tried.push_back(sz);
            return sz == 224u * mib;
        });
        assert(got == 224u * mib);
        assert((tried == std::vector<std::size_t>{320u * mib, 256u * mib, 224u * mib}));
    }

    // 7. Pool scaling preserves >=60 MiB runtime headroom and a guaranteed 4K photo slot at every tier.
    std::size_t prev_gallery = 0;
    std::size_t prev_icons = 0;
    for (std::size_t tier_mib : {192u, 224u, 256u, 320u, 384u}) {
        const auto b = pool_budget_for_arena(tier_mib * mib);
        assert(b.photo_slots == (tier_mib>=320 ? 3u : tier_mib>=256 ? 2u : 1u));
        assert(b.photo_bytes >= b.photo_slots * max_capture_bytes);
        assert(b.photo_bytes >= kFull4kPhotoBytes);
        assert(b.photo_bytes >= max_capture_bytes);
        assert(b.covers_slots+b.gallery_slots+b.icons_slots+b.photo_slots+3<=256);
        assert(b.total_bytes() + 60u * mib <= tier_mib * mib);
        assert(b.gallery_bytes >= prev_gallery);
        assert(b.icons_bytes >= prev_icons);
        // Gallery must always hold multiple 640x360 cards (0.88 MiB each).
        assert(b.gallery_bytes >= 32u * 640u * 360u * 4u);
        assert(b.gallery_slots >= 32u);
        prev_gallery = b.gallery_bytes;
        prev_icons = b.icons_bytes;
    }

    // Even when arena capacity is 0/unknown, the conservative fallback fits a 4K photo cleanly.
    const auto unknown_b = pool_budget_for_arena(0);
    assert(unknown_b.photo_bytes >= kFull4kPhotoBytes);
    assert(unknown_b.photo_bytes >= max_capture_bytes);
    assert(unknown_b.gallery_bytes == 32u * mib);

    std::puts("PASS: arena fallback (320->256->224->192 MiB) and 4K-safe pool scaling verified");
    return 0;
}
