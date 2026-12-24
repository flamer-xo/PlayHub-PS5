// Play Hub on-demand updater service. Reads/writes only /data/playhub/update and validated /data/homebrew targets.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "json.hpp"

namespace trofy {
#ifndef TROFY_APP_VERSION
#define TROFY_APP_VERSION "0.3.49"
#endif

constexpr const char* default_update_manifest_url=
    "https://github.com/flamer-xo/PlayHub-PS5/releases/latest/download/PlayHub-update.json";

struct SemVer {
    unsigned major=0,minor=0,patch=0;
    bool valid=false;
};

struct UpdateManifest {
    bool valid=false;
    std::string version,url,sha256,name,error;
    std::uint64_t size=0;
    std::vector<std::string> notes;
};

bool parse_semver(const std::string& text,SemVer& out);
bool is_newer_version(const std::string& candidate,const std::string& current);
bool is_safe_homebrew_exfat_name(const std::string& name);
bool exfat_contains_trofy_markers(const unsigned char* bytes,std::size_t size);
UpdateManifest parse_update_manifest(const std::string& json_text,const std::string& current_version,
                                     const std::string& language,bool allow_loopback_http=false);

std::string update_status_json(const std::string& current_version);
std::string update_check_json(const std::string& current_version,const std::string& language,
                              const std::string& manifest_url=default_update_manifest_url);
std::string update_begin_download(const std::string& current_version,const std::string& language,
                                  const std::string& manifest_url,bool* started_worker=nullptr);
void update_run_download_job(const std::string& current_version,const std::string& language,
                             const std::string& manifest_url);
std::string update_request_cancel(const std::string& current_version);
std::string update_begin_apply(const std::string& current_version,std::string* staged_ready_name=nullptr,
                               std::string* existing_target=nullptr,std::string* final_target=nullptr,
                               std::string* expected_sha256=nullptr,std::string* staged_version=nullptr);
void update_finish_apply(const std::string& current_version,const std::string& target_name,
                         const std::string& final_name,const std::string& staged_sha256,
                         const std::string& staged_version,unsigned delay_ms=2500,
                         const std::string& language="pt-BR");
}
