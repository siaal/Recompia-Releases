// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's group-state file (pkp_coop_internal.h groupfile): the group record (pkp_coop_group.cpp) between
// sessions. <save dir>/group.bin, beside stamp.json (saveset::group_path()): "CGRP", u8 format kFormat, then the record's image
// (group::image: u64 record sequence, u8 count, then per field u8 id, u64 sequence, u16 size, its bytes), written whole (temp file
// and rename).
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
constexpr uint8_t kFormat = 2;   // 2: fields 7..10 (abilities, story lines, save flag, area levels)
constexpr size_t kHead = sizeof kMagic + 1;

}  // namespace

bool read(std::vector<uint8_t>* image) {
    std::error_code ec;
    const std::filesystem::path cmn = save_files::account_dir() / "G00" / "CMNDAT.BIN";
    const auto file_at = std::filesystem::last_write_time(saveset::group_path(), ec);
    if (ec) return false;   // none
    const auto save_at = std::filesystem::last_write_time(cmn, ec);
    if (!ec && save_at > file_at) {
        NXLOG_I(kTag, "Co-op group: this save's CMNDAT is newer than the group-state file; the record starts from the save");
        return false;
    }
    std::string b;
    if (std::ifstream in{saveset::group_path(), std::ios::binary}) b.assign(std::istreambuf_iterator<char>(in), {});
    if (b.empty()) return false;
    if (b.size() <= kHead || std::memcmp(b.data(), kMagic, sizeof kMagic) != 0 || static_cast<uint8_t>(b[4]) != kFormat) {
        NXLOG_W(kTag, "Co-op group: %s is not a group-state file of this build; it is not used", save_files::u8(saveset::group_path()).c_str());
        return false;
    }
    image->assign(b.begin() + kHead, b.end());
    NXLOG_I(kTag, "Co-op group: the group-state file was read (%zu bytes)", image->size());
    return true;
}

bool write() {
    std::vector<uint8_t> image;
    if (!group::image(&image)) return false;
    std::string b(kMagic, sizeof kMagic);
    b += static_cast<char>(kFormat);
    b.append(reinterpret_cast<const char*>(image.data()), image.size());
    std::string err;
    if (!write_file_atomic(save_files::u8(saveset::group_path()), b, &err)) {
        NXLOG_W(kTag, "Co-op group: the group-state file was not written: %s", err.c_str());
        return false;
    }
    return true;
}

}  // namespace nxrt::games::pkp::coop::groupfile
