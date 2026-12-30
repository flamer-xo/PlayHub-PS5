// GPL-3.0-or-later
#pragma once
namespace trofy {
// The software texture uses 1600x900 artwork units. Project its full rectangle
// through a 1080p logical canvas in one pass, with no intermediate framebuffer.
struct UiViewport {
    static constexpr int width=1920, height=1080;
    int fb_width, fb_height;
    constexpr int x(int logical) const { return logical*fb_width/width; }
    constexpr int y(int logical) const { return logical*fb_height/height; }
    static constexpr float design_y(float y) { return y*height/900.f; }
};
}
