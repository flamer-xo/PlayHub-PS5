// GPL-3.0-or-later. Resident reader of the Trofy-owned snapshot.
#pragma once
#include "collector.hpp"
#include <functional>
#include <string>

namespace trofy {
inline constexpr unsigned web_port=9111;
struct WebAsset {const char* path;const char* type;const unsigned char* bytes;std::size_t size;};
extern const WebAsset web_assets[];
extern const std::size_t web_asset_count;
void serve_web(unsigned profile,const Roots&,const std::function<bool(const std::string&)>& ack,int control=-1);
}
