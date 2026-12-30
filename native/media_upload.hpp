// GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace trofy {
// GlPresenter leaves its 1600-pixel framebuffer pitch in the shared context.
// All media pointers address the first pixel of tightly packed rows.
inline void upload_rows(int w, int h, GLenum format, const void* pixels,
                        GLenum storage = 0, int y = 0) {
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, format == GL_RGBA ? 4 : 1);
    if (storage)
        glTexImage2D(GL_TEXTURE_2D, 0, storage, w, h, 0, format, GL_UNSIGNED_BYTE, pixels);
    else
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, h, format, GL_UNSIGNED_BYTE, pixels);
    if (format != GL_RGBA) glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

// The software registry still owns ARGB words. Convert bounded strips for GL
// without mutating that image or allocating a second full-size photo.
inline void upload_photo(const std::uint32_t* argb, int w, int h) {
    constexpr int rows = 64;
    std::vector<std::uint32_t> rgba(std::size_t(w) * std::min(h, rows));
    upload_rows(w, h, GL_RGBA, nullptr, GL_RGBA8);
    for (int y = 0; y < h; y += rows) {
        const int n = std::min(rows, h - y);
        for (int i = 0; i < w * n; ++i) {
            const auto p = argb[i];
            rgba[i] = (p & 0xff00ff00u) | ((p & 255u) << 16) | ((p >> 16) & 255u);
        }
        upload_rows(w, n, GL_RGBA, rgba.data(), 0, y);
        argb += w * n;
    }
}
}
