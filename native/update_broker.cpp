// GPL-3.0-or-later. In-app updater disabled so Play Hub stays 100% offline-friendly.
#include "update_broker.hpp"
namespace trofy {
std::string read_through_updater(unsigned,std::atomic<bool>&,int,
                                 const char*,const std::string&) {
    return "{\"error\":\"UPDATER:DISABLED\"}";
}
}
