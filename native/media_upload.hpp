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

// A new name has no storage. Subsequent writes preserve its allocation.
template<class Bind>
inline void upload_plane(unsigned& texture,Bind bind,int w,int h,GLenum format,
                         GLenum storage,const void* pixels) {
    const bool allocate=!texture;
    bind(texture);
    upload_rows(w,h,format,pixels,allocate ? storage : 0);
}

// Little-endian ARGB words arrive as BGRA bytes. Swizzle in the shader
// so a 4K capture needs one upload and no CPU staging allocation.
inline void upload_photo(const std::uint32_t* argb, int w, int h) {
    upload_rows(w,h,GL_RGBA,argb,GL_RGBA8);
}
}
