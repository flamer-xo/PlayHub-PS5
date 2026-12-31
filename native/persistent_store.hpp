// Trofy-owned persistence only. Never accepts a filesystem path from JavaScript.
#pragma once
#include <cstddef>
#include <string>
#include <vector>
#include "artwork.hpp"
namespace trofy {
const char* store_mode();
bool initialize_store(unsigned profile);
bool store_ready();
int preferences_state(); // 0 memory/unavailable, 1 pending, 2 saved
void store_startup_failed();
void store_tick();
void store_stop();
std::string cached_catalog(unsigned profile);
std::string public_catalog(const std::string&);
std::string update_catalog(unsigned profile,const std::string& fresh);
void update_recent_memories(unsigned profile,const std::string& media_index_or_page);
std::string cached_preferences(unsigned profile);
bool save_preferences(unsigned profile,const std::string& value);
std::string load_custom_games_json();
std::string custom_games_revision();
std::string load_playtime_overrides_json();
std::string playtime_overrides_revision();
std::string load_ps4_progress_json();
std::string ps4_progress_revision();
int set_playtime_override(const std::string& id,std::int64_t minutes,bool reset,std::int64_t& out_minutes);
bool read_custom_media(const std::string& filename,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev);
std::string load_portable_catalog_json();
std::string portable_catalog_revision();
std::string read_portable_trophies_json(const std::string& safe_key);
bool read_portable_cover(const std::string& title_id,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev);
#ifdef TROFY_WEB_HELPER
int web_profile_lease(unsigned profile);
std::string cached_catalog_revision(unsigned profile);
int rename_game_title(unsigned profile,const std::string& id,const std::string& title,std::string& out_title);
int create_custom_game(const std::string& body_json,std::string& out_game_json);
int update_custom_game(const std::string& id,const std::string& body_json,std::string& out_game_json);
int delete_custom_game(const std::string& id);
int reorder_custom_games(const std::string& body_json,std::string& out_list_json);
int save_custom_media(const std::string& id,const std::string& kind,const unsigned char* bytes,std::size_t size,std::string& out_filename);
int save_custom_gallery_image(const std::string& id,const unsigned char* bytes,std::size_t size,std::string& out_filename);
int save_ps4_progress_set(const std::string& npwr,const std::string& body_json,std::string& out_json);
int write_ps4_import_temp(const unsigned char* bytes,std::size_t size,std::string& out_path);
void remove_ps4_import_temp();
std::string load_global_preferences_json();
int save_global_preferences(unsigned profile,const std::string& body_json,std::string& out_json);
std::string load_wrapped_profile_json();
int save_wrapped_profile(const std::string& body_json,std::string& out_json);
int save_wrapped_avatar(const unsigned char* bytes,std::size_t size,std::string& out_filename);
bool read_wrapped_avatar(std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev);
struct BackupFileEntry { std::string path; std::vector<unsigned char> bytes; };
bool collect_backup_files(unsigned profile,std::vector<BackupFileEntry>& out_files);
int apply_backup_files(unsigned profile,const std::vector<BackupFileEntry>& files,bool replace_mode,std::string& out_summary_json);
#endif
std::string profile_avatar_key(unsigned profile);
bool valid_profile_key(const std::string& key);
#if defined(TROFY_WEB_HELPER) || defined(TROFY_DISK_HELPER)
int save_profile_avatar(const std::string& profile_key,const unsigned char* bytes,std::size_t size,std::string& out_filename,std::string& out_rev);
bool read_profile_avatar(const std::string& profile_key,std::vector<unsigned char>& out_bytes,std::string& out_format,std::string& out_rev);
int delete_profile_avatar(const std::string& profile_key);
std::string profile_avatar_revision(const std::string& profile_key);
#endif
bool cached_artwork(unsigned profile,const std::string& kind,const std::string& title,OriginalImage& image,std::size_t budget);
bool save_artwork(unsigned profile,const std::string& kind,const std::string& title,const OriginalImage& image);
bool cached_thumb(const std::string& key_hex,OriginalImage& image,std::size_t budget);
bool save_gallery_jpeg(const std::string&,const OriginalImage&);
bool save_thumb(const std::string& key_hex,const OriginalImage& image);
bool cached_cover_fast(const std::string& title_id,const std::string& source_rev_hex,OriginalImage& image,std::size_t budget);
bool save_cover_fast(const std::string& title_id,const std::string& source_rev_hex,const OriginalImage& image);
}

