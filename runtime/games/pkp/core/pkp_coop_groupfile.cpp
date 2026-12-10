// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's group-state file (pkp_coop_internal.h groupfile): the group record (pkp_coop_group.cpp) and the
// escorts' owners (pkp_coop_follow_owner.cpp) between sessions. <save dir>/group.bin, beside stamp.json (saveset::group_path()):
// "CGRP", u8 format kFormat, u32 n then n bytes of the record's image (group::image: u64 record sequence, u8 count, then per field
// u8 id, u64 sequence, u16 size, its bytes), u32 m then m bytes of the escort owners' image (follow::owners_image), written whole
// (temp file and rename).
//
// When: the authority writes it at each save point, just before the save copy reads the save (pkp_coop_savecopy.cpp poll_world:
// the game's world files or CMNDAT changed and held still), so the file is part of the copy that save point makes and every member
// that takes the copy takes the record of the same moment (saveset puts it beside its own stamp.json). Whoever hosts the next
// session seeds its record from the file (group::seed at its first area load); a save without one seeds from that host's own save
// (a first run, not a migration). A file of another format is not read: the record then starts from the save.
// The file is written about kStable seconds after a save point and only while the process runs, so the save's last commit can be
// newer (a Save and Quit that closes the window at once, a process stopped after an autosave). The file is used only when it is at
// least as new as this save's CMNDAT: else the save is the newer state (this PC played the group's world itself since the file was
// written, as the authority or as a member whose own save took the record's values) and the record seeds from it.
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_saveset.h"
#include "core/pkp_save_files.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "nxrt/file_write.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::groupfile {

namespace {

constexpr const char* kTag = "pkp";
constexpr char kMagic[4] = {'C', 'G', 'R', 'P'};
constexpr uint8_t kFormat = 3;   // 2: fields 7..10 (abilities, story lines, save flag, area levels); 3: framed parts, the escort owners.
                                 // Fields 11 (the stage states) and 12 (the home areas) did not raise it: a format-3 file without
                                 // the field is read and the field seeds from the save (group::seed), so an existing file keeps its
                                 // other fields
constexpr size_t kHead = sizeof kMagic + 1;
enum class Part : uint8_t { Record = 0, Escorts = 1 };

void put_part(std::string& b, const std::vector<uint8_t>& part) {
    const uint32_t n = static_cast<uint32_t>(part.size());
    for (int i = 0; i < 4; ++i) b += static_cast<char>(n >> (8 * i));
    b.append(reinterpret_cast<const char*>(part.data()), part.size());
}

// One part of the file (false: no file, an older one, one of another build, or the part cut short: logged).
bool read_part(Part which, std::vector<uint8_t>* out) {
    std::error_code ec;
    const std::filesystem::path cmn = save_files::account_dir() / "G00" / "CMNDAT.BIN";
    const auto file_at = std::filesystem::last_write_time(saveset::group_path(), ec);
    if (ec) return false;   // none
    const auto save_at = std::filesystem::last_write_time(cmn, ec);
    if (!ec && save_at > file_at) {
        NXLOG_I(kTag, "Co-op group: this save's CMNDAT is newer than the group-state file; it is not used for %s",
                which == Part::Record ? "the record (it starts from the save)" : "the escort owners (every escort mark has none)");
        return false;
    }
    std::string b;
    if (std::ifstream in{saveset::group_path(), std::ios::binary}) b.assign(std::istreambuf_iterator<char>(in), {});
    if (b.empty()) return false;
    if (b.size() <= kHead || std::memcmp(b.data(), kMagic, sizeof kMagic) != 0 || static_cast<uint8_t>(b[4]) != kFormat) {
        NXLOG_W(kTag, "Co-op group: %s is not a group-state file of this build; it is not used", save_files::u8(saveset::group_path()).c_str());
        return false;
    }
    size_t at = kHead;
    for (uint8_t part = 0; part <= static_cast<uint8_t>(which); ++part) {
        uint32_t n = 0;
        for (int i = 0; i < 4 && at + i < b.size(); ++i) n |= uint32_t{static_cast<uint8_t>(b[at + i])} << (8 * i);
        if (at + 4 > b.size() || b.size() - at - 4 < n) {
            NXLOG_W(kTag, "Co-op group: %s is cut short (part %u); it is not used", save_files::u8(saveset::group_path()).c_str(), part);
            return false;
        }
        if (part == static_cast<uint8_t>(which)) out->assign(b.begin() + static_cast<std::ptrdiff_t>(at + 4),
                                                             b.begin() + static_cast<std::ptrdiff_t>(at + 4 + n));
        at += 4 + n;
    }
    NXLOG_I(kTag, "Co-op group: the group-state file was read (%s: %zu bytes)", which == Part::Record ? "the record" : "the escort owners",
            out->size());
    return true;
}

}  // namespace

bool read(std::vector<uint8_t>* image) { return read_part(Part::Record, image); }

bool escorts(std::vector<uint8_t>* image) { return read_part(Part::Escorts, image); }

bool write() {
    std::vector<uint8_t> image, owners;
    if (!group::image(&image)) return false;
    follow::owners_image(&owners);
    std::string b(kMagic, sizeof kMagic);
    b += static_cast<char>(kFormat);
    put_part(b, image);
    put_part(b, owners);
    std::string err;
    if (!write_file_atomic(save_files::u8(saveset::group_path()), b, &err)) {
        NXLOG_W(kTag, "Co-op group: the group-state file was not written: %s", err.c_str());
        return false;
    }
    return true;
}

}  // namespace nxrt::games::pkp::coop::groupfile
