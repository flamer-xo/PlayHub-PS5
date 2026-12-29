// GPL-3.0-or-later. Render-thread registry; one temporary reader at a time.
#pragma once
#include "artwork.hpp"
#include <vector>
const trofy::OriginalImage* trofy_active_photo(const std::string& key);
const trofy::OriginalImage* trofy_cached_photo(const std::string& key);
std::vector<std::string> trofy_take_ready_photos();
extern "C" {
#include "quickjs.h"
}
void trofy_install_artwork_api(JSContext*,JSValueConst);
void trofy_set_artwork_profile(unsigned);
void trofy_artwork_tick();
void trofy_stop_artwork();
void trofy_release_artwork();
