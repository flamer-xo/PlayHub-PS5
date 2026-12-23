// GPL-3.0-or-later. Standalone, bounds-checked, read-only legacy PS4 trophy reader.
// Reads /user/trophy/conf/<NPWR>/ (TROPCONF.SFM / TROPHY.TRP) and
// /user/home/<userId>/trophy/data/<NPWR>/ (TROPUSR.DAT).
// All failures (missing, encrypted, corrupt, overflow) are isolated and return valid=false.
#pragma once
#include "json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace trofy::ps4 {

using Json = nlohmann::json;

struct TrophySummary {
    bool valid = false;
    bool platinum = false;
    bool format_unsupported = false;
    bool catalog_only = false;
    unsigned earned = 0;
    unsigned total = 0;
    unsigned unknown = 0;
    unsigned hidden_count = 0;
    unsigned plat_earned = 0;
    unsigned gold_earned = 0;
    unsigned silver_earned = 0;
    unsigned bronze_earned = 0;
    std::string title;
    Json trophies = Json::array();
};

inline std::string conf_root_from_ps5(const std::string& ps5_defs_root) {
    const std::string suffix = "/trophy2/nobackup/conf";
    if (ps5_defs_root.size() > suffix.size() && ps5_defs_root.ends_with(suffix)) {
        return ps5_defs_root.substr(0, ps5_defs_root.size() - suffix.size()) + "/trophy/conf";
    }
    return {};
}

inline std::string data_root_from_ps5(const std::string& ps5_states_root) {
    const std::string suffix = "/trophy2/nobackup/data";
    if (ps5_states_root.size() > suffix.size() && ps5_states_root.ends_with(suffix)) {
        return ps5_states_root.substr(0, ps5_states_root.size() - suffix.size()) + "/trophy/data";
    }
    return {};
}

inline std::string legacy_trophy_root_from_ps5(const std::string& ps5_states_root) {
    const std::string suffix = "/trophy2/nobackup/data";
    if (ps5_states_root.size() > suffix.size() && ps5_states_root.ends_with(suffix)) {
        return ps5_states_root.substr(0, ps5_states_root.size() - suffix.size()) + "/trophy";
    }
    return {};
}

inline std::string trophy_db_path_from_ps5(const std::string& ps5_states_root) {
    auto root = legacy_trophy_root_from_ps5(ps5_states_root);
    return root.empty() ? std::string{} : root + "/db/trophy_local.db";
}

inline std::string user_home_root_from_ps5(const std::string& ps5_states_root) {
    const std::string suffix = "/trophy2/nobackup/data";
    if (ps5_states_root.size() <= suffix.size() || !ps5_states_root.ends_with(suffix)) return {};
    auto user_dir = ps5_states_root.substr(0, ps5_states_root.size() - suffix.size());
    auto slash = user_dir.rfind('/');
    if (slash == std::string::npos || slash == 0) return {};
    return user_dir.substr(0, slash);
}

namespace detail {

inline bool valid_npwr(const std::string& id) {
    if (id.size() != 12 || id.compare(0, 4, "NPWR") != 0 || id.compare(9, 3, "_00") != 0) return false;
    for (size_t i = 4; i < 9; ++i) {
        if (id[i] < '0' || id[i] > '9') return false;
    }
    return true;
}

inline uint32_t be32(const unsigned char* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint64_t be64(const unsigned char* p) {
    return (uint64_t(be32(p)) << 32) | uint64_t(be32(p + 4));
}

inline std::string iso_date_from_ms(uint64_t milliseconds) {
    if (milliseconds > 32503680000000ULL) return {};
    auto days = milliseconds / 86400000ULL;
    unsigned year = 1970, month = 1;
    auto leap = [](unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
    while (days >= 365u + leap(year)) { days -= 365u + leap(year); ++year; }
    unsigned lengths[] = {31, 28u + leap(year), 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    while (month < 12 && days >= lengths[month - 1]) { days -= lengths[month - 1]; ++month; }
    unsigned seconds = static_cast<unsigned>((milliseconds / 1000ULL) % 86400ULL);
    char iso[32]{};
    std::snprintf(iso, sizeof iso, "%04u-%02u-%02uT%02u:%02u:%02uZ",
                  year, month, static_cast<unsigned>(days) + 1,
                  seconds / 3600u, (seconds / 60u) % 60u, seconds % 60u);
    return iso;
}

template <class OpenFn>
inline std::vector<unsigned char> read_bounded_file(OpenFn open_fn, const std::string& path, size_t max_bytes) {
    int fd = open_fn(path, O_RDONLY);
    if (fd < 0) return {};
    struct stat before{}, after{};
    if (fstat(fd, &before) != 0 || !S_ISREG(before.st_mode) || before.st_size <= 0
        || static_cast<uint64_t>(before.st_size) > max_bytes) {
        close(fd);
        return {};
    }
    const size_t total = static_cast<size_t>(before.st_size);
    std::vector<unsigned char> out(total);
    size_t at = 0;
    while (at < total) {
        auto n = pread(fd, out.data() + at, std::min<size_t>(65536, total - at), static_cast<off_t>(at));
        if (n <= 0) { close(fd); return {}; }
        at += static_cast<size_t>(n);
    }
    const bool stable = fstat(fd, &after) == 0 && after.st_ino == before.st_ino
        && after.st_size == before.st_size && after.st_mtime == before.st_mtime;
    close(fd);
    return stable ? out : std::vector<unsigned char>{};
}

inline std::string xml_unescape(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        if (input[i] != '&') {
            out.push_back(input[i]);
            continue;
        }
        auto semi = input.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 10) {
            out.push_back(input[i]);
            continue;
        }
        auto ent = input.substr(i + 1, semi - i - 1);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else out.append(input, i, semi - i + 1);
        i = semi;
    }
    return out;
}

inline std::string trim(const std::string& s) {
    auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

inline std::string xml_attr(const std::string& tag, const char* attr_name) {
    std::string needle = std::string(attr_name) + "=\"";
    auto pos = tag.find(needle);
    char quote = '"';
    if (pos == std::string::npos) {
        needle = std::string(attr_name) + "='";
        pos = tag.find(needle);
        quote = '\'';
    }
    if (pos == std::string::npos) return {};
    pos += needle.size();
    auto end = tag.find(quote, pos);
    if (end == std::string::npos) return {};
    return xml_unescape(tag.substr(pos, end - pos));
}

inline std::string xml_tag_text(const std::string& body, const char* tag) {
    const std::string open = std::string("<") + tag + ">";
    const std::string close = std::string("</") + tag + ">";
    auto a = body.find(open);
    if (a == std::string::npos) return {};
    a += open.size();
    auto b = body.find(close, a);
    if (b == std::string::npos) return {};
    return trim(xml_unescape(body.substr(a, b - a)));
}

struct SfmTrophyDef {
    unsigned id = 0;
    char grade = 'B';
    bool hidden = false;
    std::string name;
    std::string detail;
};

struct SfmConfig {
    bool valid = false;
    std::string title;
    std::map<unsigned, SfmTrophyDef> defs;
};

inline SfmConfig parse_sfm_xml(const std::vector<unsigned char>& bytes) {
    SfmConfig cfg;
    if (bytes.size() < 20 || bytes.size() > 2 * 1024 * 1024) return cfg;
    std::string xml(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (xml.find("<trophyconf") == std::string::npos) return cfg;
    cfg.title = xml_tag_text(xml, "title-name");
    size_t pos = 0;
    unsigned guard = 0;
    while (pos < xml.size() && guard < 1024) {
        auto start = xml.find("<trophy ", pos);
        if (start == std::string::npos) break;
        auto gt = xml.find('>', start);
        if (gt == std::string::npos) break;
        auto end = xml.find("</trophy>", gt + 1);
        if (end == std::string::npos) break;
        ++guard;
        auto open_tag = xml.substr(start, gt - start + 1);
        auto body = xml.substr(gt + 1, end - (gt + 1));
        pos = end + 9;
        auto id_str = xml_attr(open_tag, "id");
        if (id_str.empty() || id_str.size() > 4 || id_str.find_first_not_of("0123456789") != std::string::npos) continue;
        unsigned id = static_cast<unsigned>(std::strtoul(id_str.c_str(), nullptr, 10));
        if (id >= 1000) continue;
        SfmTrophyDef def;
        def.id = id;
        auto ttype = xml_attr(open_tag, "ttype");
        if (!ttype.empty()) {
            char g = static_cast<char>(std::toupper(static_cast<unsigned char>(ttype[0])));
            if (g == 'P' || g == 'G' || g == 'S' || g == 'B') def.grade = g;
        }
        auto hid = xml_attr(open_tag, "hidden");
        def.hidden = (hid == "yes" || hid == "true" || hid == "1");
        def.name = xml_tag_text(body, "name");
        def.detail = xml_tag_text(body, "detail");
        if (def.name.empty()) {
            char label[24]{};
            std::snprintf(label, sizeof label, "Trophy %04u", id);
            def.name = label;
        }
        cfg.defs[id] = std::move(def);
    }
    cfg.valid = !cfg.defs.empty();
    return cfg;
}

inline std::vector<unsigned char> extract_sfm_from_trp(const std::vector<unsigned char>& trp) {
    // Sony TROPHY.TRP header (64 bytes): magic 0xDCA24D00 (BE32), version, file_size, entry_count, entry_size.
    if (trp.size() < 64 || trp.size() > 64 * 1024 * 1024) return {};
    if (be32(trp.data()) != 0xDCA24D00u) return {};
    const uint32_t version = be32(trp.data() + 4);
    const uint64_t declared_size = be64(trp.data() + 8);
    const uint32_t count = be32(trp.data() + 16);
    const uint32_t entry_size = be32(trp.data() + 20);
    if (version > 5 || (declared_size != 0 && declared_size > trp.size()) || !count || count > 1024 || entry_size < 64 || entry_size > 128) {
        return {};
    }
    if (size_t(count) > (trp.size() - 64) / size_t(entry_size)) return {};
    const size_t table_end = 64 + size_t(count) * size_t(entry_size);
    std::vector<unsigned char> fallback;
    for (uint32_t i = 0; i < count; ++i) {
        const unsigned char* r = trp.data() + 64 + size_t(i) * size_t(entry_size);
        size_t len = 0;
        while (len < 32 && r[len]) {
            if (r[len] < 32 || r[len] > 126 || r[len] == '/' || r[len] == '\\') return {};
            ++len;
        }
        if (!len) continue;
        std::string name(reinterpret_cast<const char*>(r), len);
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const uint64_t off = be64(r + 32);
        const uint64_t sz = be64(r + 40);
        if (off < table_end || off > trp.size() || sz > trp.size() - off || sz == 0 || sz > 2 * 1024 * 1024) continue;
        if (name == "TROPCONF.SFM" || name == "TROP.SFM") {
            return std::vector<unsigned char>(trp.begin() + static_cast<std::ptrdiff_t>(off),
                                              trp.begin() + static_cast<std::ptrdiff_t>(off + sz));
        }
        if (fallback.empty() && name.starts_with("TROP") && name.ends_with(".SFM")) {
            fallback.assign(trp.begin() + static_cast<std::ptrdiff_t>(off),
                            trp.begin() + static_cast<std::ptrdiff_t>(off + sz));
        }
    }
    return fallback;
}

inline std::vector<unsigned char> extract_icon_from_trp(const std::vector<unsigned char>& trp, int trophy_index, size_t max_bytes = 4 * 1024 * 1024) {
    // Sony TROPHY.TRP header (64 bytes): magic 0xDCA24D00 (BE32).
    if (trp.size() < 64 || trp.size() > 64 * 1024 * 1024) return {};
    if (be32(trp.data()) != 0xDCA24D00u) return {};
    const uint32_t version = be32(trp.data() + 4);
    const uint64_t declared_size = be64(trp.data() + 8);
    const uint32_t count = be32(trp.data() + 16);
    const uint32_t entry_size = be32(trp.data() + 20);
    if (version > 5 || (declared_size != 0 && declared_size > trp.size()) || !count || count > 1024 || entry_size < 64 || entry_size > 128) {
        return {};
    }
    if (size_t(count) > (trp.size() - 64) / size_t(entry_size)) return {};
    const size_t table_end = 64 + size_t(count) * size_t(entry_size);
    std::string target_a, target_b;
    if (trophy_index < 0) {
        target_a = "ICON0.PNG";
        target_b = "ICON0_00.PNG";
    } else if (trophy_index < 1000) {
        char buf_a[24]{}, buf_b[24]{};
        std::snprintf(buf_a, sizeof buf_a, "TROP%03d.PNG", trophy_index);
        std::snprintf(buf_b, sizeof buf_b, "TROP%04d.PNG", trophy_index);
        target_a = buf_a;
        target_b = buf_b;
    } else {
        return {};
    }
    std::vector<unsigned char> fallback;
    for (uint32_t i = 0; i < count; ++i) {
        const unsigned char* r = trp.data() + 64 + size_t(i) * size_t(entry_size);
        size_t len = 0;
        while (len < 32 && r[len]) {
            if (r[len] < 32 || r[len] > 126 || r[len] == '/' || r[len] == '\\') return {};
            ++len;
        }
        if (!len) continue;
        std::string name(reinterpret_cast<const char*>(r), len);
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const uint64_t off = be64(r + 32);
        const uint64_t sz = be64(r + 40);
        if (off < table_end || off > trp.size() || sz > trp.size() - off || sz < 8 || sz > max_bytes) continue;
        const unsigned char* bytes = trp.data() + off;
        if (std::memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) != 0) continue;
        if (name == target_a) {
            return std::vector<unsigned char>(bytes, bytes + sz);
        }
        if (name == target_b && fallback.empty()) {
            fallback.assign(bytes, bytes + sz);
        } else if (trophy_index < 0 && fallback.empty() && name.starts_with("ICON0") && name.ends_with(".PNG")) {
            fallback.assign(bytes, bytes + sz);
        }
    }
    return fallback;
}

struct UsrRecord {
    int earned = -1; // 0 locked, 1 earned, -1 unknown
    char grade = 0;  // 0 if unknown, else 'P'/'G'/'S'/'B'
    std::string earned_at;
};

struct UsrState {
    bool valid = false;
    std::map<unsigned, UsrRecord> records;
};

inline UsrState parse_tropusr_dat(const std::vector<unsigned char>& bytes) {
    UsrState out;
    // Sony TROPUSR.DAT header magic: 0x818F54AD (BE32).
    if (bytes.size() < 64 || bytes.size() > 4 * 1024 * 1024) return out;
    if (be32(bytes.data()) != 0x818F54ADu) return out;
    const uint32_t version = be32(bytes.data() + 4);
    const uint64_t file_size = be64(bytes.data() + 8);
    if ((version != 0x00010000u && version != 0x00020000u) || file_size != bytes.size()) return out;

    // Locate the section descriptor table: Sony formats use a 0x30 (48-byte) header
    // (or occasionally 0x20). Accept only if the descriptor chain is strictly contiguous
    // and bounds-checked inside bytes.size().
    size_t table_start = 0;
    uint32_t table_count = 0;
    for (size_t candidate_start : {size_t(0x30), size_t(0x20)}) {
        if (candidate_start + 32 > bytes.size()) continue;
        // Try reading entry count from header offset 0x0C? Wait: standard layout has
        // entry count at 0x10 (if 0x20 header) or 0x08..; instead probe descriptor count
        // strictly until the first entry offset matches candidate_start + k * 32.
        for (uint32_t k = 1; k <= 16; ++k) {
            if (candidate_start + size_t(k) * 32 > bytes.size()) break;
            const uint64_t first_off = be64(bytes.data() + candidate_start + 16);
            if (first_off == candidate_start + size_t(k) * 32) {
                table_start = candidate_start;
                table_count = k;
                break;
            }
        }
        if (table_count) break;
    }
    if (!table_count) return out;

    struct Section { uint32_t type, size, count; uint64_t offset; };
    std::vector<Section> sections;
    size_t cursor = table_start + size_t(table_count) * 32;
    for (uint32_t i = 0; i < table_count; ++i) {
        const unsigned char* r = bytes.data() + table_start + size_t(i) * 32;
        const uint32_t type = be32(r);
        const uint32_t sz = be32(r + 4);
        const uint32_t repeat = be32(r + 12);
        const uint64_t off = be64(r + 16);
        if (off != cursor || sz == 0 || sz > 4096 || repeat == 0 || repeat > 2048) return out;
        const size_t stride = size_t(sz) + 16;
        if (off > bytes.size() || repeat > (bytes.size() - off) / stride) return out;
        sections.push_back({type, sz, repeat, off});
        cursor = static_cast<size_t>(off) + size_t(repeat) * stride;
    }

    constexpr uint64_t epoch = 62135596800000000ULL;
    constexpr uint64_t max_rel = 253402300799999999ULL;
    bool found_type6 = false;

    for (const auto& s : sections) {
        const size_t stride = size_t(s.size) + 16;
        if (s.type == 4 && s.size >= 20) {
            for (uint32_t i = 0; i < s.count; ++i) {
                const unsigned char* hdr = bytes.data() + s.offset + size_t(i) * stride;
                if (be32(hdr) != 4 || be32(hdr + 4) != s.size) return out;
                const unsigned char* p = hdr + 16;
                const uint32_t tid = be32(p);
                const uint32_t grade_id = be32(p + 16);
                if (tid >= 1000) continue;
                char g = 0;
                if (grade_id == 1) g = 'P';
                else if (grade_id == 2) g = 'G';
                else if (grade_id == 3) g = 'S';
                else if (grade_id == 4) g = 'B';
                if (g) out.records[tid].grade = g;
            }
        } else if (s.type == 6 && s.size >= 32) {
            found_type6 = true;
            for (uint32_t i = 0; i < s.count; ++i) {
                const unsigned char* hdr = bytes.data() + s.offset + size_t(i) * stride;
                if (be32(hdr) != 6 || be32(hdr + 4) != s.size) return out;
                const unsigned char* p = hdr + 16;
                const uint32_t tid = be32(p);
                const uint32_t state = be32(p + 4);
                const uint64_t ts1 = be64(p + 16);
                const uint64_t ts2 = be64(p + 24);
                if (tid >= 1000) return out;
                auto& rec = out.records[tid];
                if (state == 0) {
                    rec.earned = 0;
                } else if (state == 1) {
                    rec.earned = 1;
                    const uint64_t stamp = (ts1 >= epoch && ts1 - epoch <= max_rel) ? ts1
                        : (ts2 >= epoch && ts2 - epoch <= max_rel) ? ts2 : 0;
                    if (stamp >= epoch) rec.earned_at = iso_date_from_ms((stamp - epoch) / 1000ULL);
                } else {
                    rec.earned = -1;
                }
            }
        }
    }

    out.valid = found_type6 && !out.records.empty();
    return out;
}

inline const char* tier_name(char grade) {
    if (grade == 'P') return "platinum";
    if (grade == 'G') return "gold";
    if (grade == 'S') return "silver";
    return "bronze";
}

} // namespace detail

template <class OpenFn>
inline detail::SfmConfig load_sfm_config(OpenFn open_fn, const std::string& conf_root, const std::string& npwr) {
    detail::SfmConfig sfm;
    if (!detail::valid_npwr(npwr) || conf_root.empty()) return sfm;
    auto dir = conf_root + "/" + npwr;
    for (const char* name : {"TROPCONF.SFM", "TROP.SFM"}) {
        auto raw = detail::read_bounded_file(open_fn, dir + "/" + name, 2 * 1024 * 1024);
        if (!raw.empty()) {
            sfm = detail::parse_sfm_xml(raw);
            if (sfm.valid) return sfm;
        }
    }
    auto trp = detail::read_bounded_file(open_fn, dir + "/TROPHY.TRP", 64 * 1024 * 1024);
    if (!trp.empty()) {
        auto extracted = detail::extract_sfm_from_trp(trp);
        if (!extracted.empty()) sfm = detail::parse_sfm_xml(extracted);
    }
    return sfm;
}

template <class OpenFn>
inline std::vector<unsigned char> read_trp_icon(OpenFn open_fn, const std::string& conf_root,
                                                const std::string& npwr, int trophy_index) {
    if (!detail::valid_npwr(npwr) || conf_root.empty()) return {};
    auto trp = detail::read_bounded_file(open_fn, conf_root + "/" + npwr + "/TROPHY.TRP", 64 * 1024 * 1024);
    if (trp.empty()) return {};
    return detail::extract_icon_from_trp(trp, trophy_index);
}

template <class OpenFn>
inline TrophySummary read_trophy_set(OpenFn open_fn, const std::string& conf_root, const std::string& data_root,
                                     const std::string& npwr, const std::string& game_id, bool need_trophies) {
    TrophySummary out;
    if (!detail::valid_npwr(npwr) || (conf_root.empty() && data_root.empty())) return out;

    detail::SfmConfig sfm = load_sfm_config(open_fn, conf_root, npwr);

    detail::UsrState usr;
    if (!data_root.empty()) {
        auto raw_usr = detail::read_bounded_file(open_fn, data_root + "/" + npwr + "/TROPUSR.DAT", 4 * 1024 * 1024);
        if (!raw_usr.empty()) {
            usr = detail::parse_tropusr_dat(raw_usr);
        }
    }

    if (!usr.valid) {
        // Without a validated TROPUSR.DAT we cannot prove unlocked progress,
        // but we ALWAYS expose the unencrypted TROPHY.TRP / TROPCONF.SFM catalog
        // so the PS4 set is never hidden or disabled.
        if (sfm.valid) {
            out.title = sfm.title;
            out.catalog_only = true;
            for (const auto& [id, def] : sfm.defs) {
                ++out.total;
                ++out.unknown;
                if (def.hidden) ++out.hidden_count;
                if (need_trophies && !game_id.empty()) {
                    char tid[8]{};
                    std::snprintf(tid, sizeof tid, "%04u", id);
                    out.trophies.push_back({
                        {"id", game_id + "-" + tid},
                        {"gameId", game_id},
                        {"title", def.name.empty() ? (std::string("Trophy ") + tid) : def.name},
                        {"description", def.detail},
                        {"tier", detail::tier_name(def.grade)},
                        {"earned", false},
                        {"stateKnown", false},
                        {"hidden", def.hidden}
                    });
                }
            }
            out.format_unsupported = false;
        } else {
            out.format_unsupported = true;
        }
        return out;
    }

    out.valid = true;
    out.title = sfm.title;

    // Collect ordered set of trophy IDs from TROPUSR (and SFM if present).
    std::set<unsigned> ids;
    for (const auto& [id, _] : usr.records) ids.insert(id);
    if (sfm.valid) {
        for (const auto& [id, _] : sfm.defs) ids.insert(id);
    }

    for (unsigned id : ids) {
        const auto uit = usr.records.find(id);
        const auto sit = sfm.defs.find(id);
        const int status = (uit != usr.records.end()) ? uit->second.earned : -1;
        const char grade = (sit != sfm.defs.end()) ? sit->second.grade
            : (uit != usr.records.end() && uit->second.grade ? uit->second.grade : 'B');
        const bool hidden = (sit != sfm.defs.end()) && sit->second.hidden;

        ++out.total;
        if (hidden) ++out.hidden_count;
        if (status == 1) {
            ++out.earned;
            if (grade == 'P') { out.platinum = true; ++out.plat_earned; }
            else if (grade == 'G') ++out.gold_earned;
            else if (grade == 'S') ++out.silver_earned;
            else ++out.bronze_earned;
        } else if (status == -1) {
            ++out.unknown;
        }

        if (need_trophies && !game_id.empty()) {
            char tid[8]{};
            std::snprintf(tid, sizeof tid, "%04u", id);
            std::string label = (sit != sfm.defs.end() && !sit->second.name.empty())
                ? sit->second.name : (std::string("Trophy ") + tid);
            std::string desc = (sit != sfm.defs.end()) ? sit->second.detail : std::string{};
            Json t = {
                {"id", game_id + "-" + tid},
                {"gameId", game_id},
                {"title", label},
                {"description", desc},
                {"tier", detail::tier_name(grade)},
                {"earned", status == 1},
                {"stateKnown", status != -1},
                {"hidden", hidden}
            };
            if (status == 1 && uit != usr.records.end() && !uit->second.earned_at.empty()) {
                t["earnedAt"] = uit->second.earned_at;
            }
            out.trophies.push_back(std::move(t));
        }
    }
    return out;
}

} // namespace trofy::ps4
