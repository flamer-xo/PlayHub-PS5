// Trofy foreground read-only collector. GPL-3.0-or-later.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace trofy {
struct Roots { std::string metadata, states, definitions, activity; std::string artwork{},media{},cache{}; };
struct ArtRequest {std::string kind,key;};
struct ArtSource {std::string format;std::vector<unsigned char> bytes;std::string cache_id{};};
std::string read_original_cache_id(const Roots&,unsigned,const ArtRequest&,std::atomic<bool>&,int);
ArtSource read_original_source(const Roots&,unsigned,const ArtRequest&,std::atomic<bool>&,int);
int open_video_stream(const Roots&,unsigned,const std::string& key,std::uint64_t& out_size,int& out_open_errno,int& out_raw_errno,std::string& out_resolved_path);
#ifdef TROFY_WEB_HELPER
int open_web_capture(const Roots&,unsigned,const std::string&,std::uint64_t&);
std::string web_capture_page(const Roots&,unsigned,const std::string&,const std::string&,
                             const std::string&,const std::string&);
std::string web_recent_captures(const Roots&,unsigned,const std::vector<std::string>&,
                                const std::map<std::string,std::string>&,
                                const std::string&,std::size_t limit=36);
std::string web_unlinked_captures(const Roots&,unsigned,const std::set<std::string>&,
                                  const std::string&,std::size_t limit=36);
std::string web_trophy_sets(const Roots&,unsigned);
std::string web_linked_trophies(const Roots&,unsigned,const std::string& npwr,const std::string& game_id);
std::string web_console_titles(const Roots&,unsigned);
std::string web_custom_gallery(const Roots&,unsigned,const std::string& cust_id,std::size_t limit=36);
std::string web_linked_capture_page(const Roots&,unsigned,const std::string& cust_id,
                                    const std::string& linked_title_id,const std::string& cursor,
                                    const std::string& binding,const std::string& trophies,
                                    const std::string& game_title="");
std::string web_trophy_state_stamp(const Roots&,unsigned,const std::vector<std::string>& npwrs);
std::string web_parse_uploaded_ps4_db(const Roots&,unsigned,const std::string& npwr,const std::string& db_path);
#endif
struct PageRequest {std::string game,kind,cursor;};
std::string collect(const Roots&, unsigned profile, std::atomic<bool>& cancel, int budget_ms, const PageRequest& = {});
void start_collection(unsigned profile);
bool collection_ready();
std::string take_collection();
void stop_collection();
void cancel_collection();
}
