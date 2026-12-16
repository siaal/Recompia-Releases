// SPDX-License-Identifier: GPL-3.0-or-later
// World server: this process's own log files for a bug report (pkp_world_log_files.h).
#include "world/shared/pkp_world_log_files.h"

#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "core/pkp_save_files.h"
#include "miniz.h"
#include "nxrt/diag.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::world::log_files {
namespace {

namespace fs = std::filesystem;
using save_files::from_u8;
using save_files::u8;

// The last `max` bytes of the file at path, starting after the first line break when cut (no half line); false when it cannot be read.
bool tail(const fs::path& path, size_t max, std::string* out, size_t* full) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    if (size < 0) return false;
    *full = static_cast<size_t>(size);
    const size_t keep = *full < max ? *full : max;
    f.seekg(static_cast<std::streamoff>(*full - keep), std::ios::beg);
    out->resize(keep);
    if (keep && !f.read(out->data(), static_cast<std::streamsize>(keep))) return false;
    if (keep < *full) {
        const size_t nl = out->find('\n');
        out->erase(0, nl == std::string::npos ? 0 : nl + 1);
        *out = "[... the first " + std::to_string(*full - out->size()) + " bytes of " + std::to_string(*full) + " are cut ...]\n" + *out;
    }
    return true;
}

void add(std::vector<File>* files, std::vector<std::string>* notes, const fs::path& path, size_t max, bool must) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        if (must) notes->push_back(u8(path.filename()) + ": not found");
        return;
    }
    File f;
    f.name = u8(path.filename());
    size_t full = 0;
    if (!tail(path, max, &f.text, &full)) {
        notes->push_back(f.name + ": could not be read");
        return;
    }
    if (full > max) notes->push_back(f.name + ": " + std::to_string(full) + " bytes, the last " + std::to_string(max) + " kept");
    f.text = mask_addresses(f.text);
    files->push_back(std::move(f));
}

// The digits of an address part at s[i..]: 1 to 3 digits, value <= 255. Returns the length, 0 for none.
size_t octet(const std::string& s, size_t i, unsigned* v) {
    size_t k = 0;
    *v = 0;
    while (i + k < s.size() && k < 4 && std::isdigit(static_cast<unsigned char>(s[i + k]))) *v = *v * 10 + static_cast<unsigned>(s[i + k++] - '0');
    return k >= 1 && k <= 3 && *v <= 255 ? k : 0;
}

}  // namespace

std::string mask_addresses(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const bool start = std::isdigit(static_cast<unsigned char>(text[i])) &&
                           (i == 0 || (!std::isalnum(static_cast<unsigned char>(text[i - 1])) && text[i - 1] != '.'));
        if (start) {
            size_t j = i;
            unsigned parts[4] = {};
            int n = 0;
            for (; n < 4; ++n) {
                const size_t k = octet(text, j, &parts[n]);
                if (!k) break;
                j += k;
                if (n < 3) {
                    if (j >= text.size() || text[j] != '.') break;
                    ++j;
                }
            }
            const bool tail_ok = j >= text.size() || (!std::isalnum(static_cast<unsigned char>(text[j])) &&
                                                      !(text[j] == '.' && j + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[j + 1]))));
            if (n == 4 && tail_ok) {
                const bool keep = parts[0] == 127 || (parts[0] == 0 && parts[1] == 0 && parts[2] == 0 && parts[3] == 0);
                out += keep ? text.substr(i, j - i) : std::string("x.x.x.x");
                i = j;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

std::vector<File> own(size_t max_open, size_t max_prev, std::vector<std::string>* notes) {
    std::vector<File> files;
    log_flush();
    const std::string open = log_path();
    if (open.empty()) {
        notes->push_back("this process writes no log file");
    } else {
        const fs::path p = from_u8(open);
        add(&files, notes, p, max_open, true);
        for (int i = 1; i < 5; ++i) {
            fs::path prev = p;
            prev += i == 1 ? std::string(".prev") : ".prev" + std::to_string(i);
            add(&files, notes, prev, max_prev, false);
        }
    }
    // the reports next to the exe: <exe>_crash.txt, and its _freeze / _fatal siblings (diag.h, logfault.cpp)
    const std::string crash = crash_report_path();
    const std::string stem = crash.size() > 10 && crash.compare(crash.size() - 10, 10, "_crash.txt") == 0 ? crash.substr(0, crash.size() - 10) : "";
    if (!stem.empty())
        for (const char* end : {"_crash.txt", "_freeze.txt", "_fatal.txt"}) add(&files, notes, from_u8(stem + end), max_prev, false);
    return files;
}

bool zip(const std::vector<File>& files, const std::string& prefix, std::vector<uint8_t>* out, std::string* why) {
    mz_zip_archive z;
    std::memset(&z, 0, sizeof z);
    if (!mz_zip_writer_init_heap(&z, 0, 1 << 20)) {
        *why = "zip: cannot start";
        return false;
    }
    for (const File& f : files) {
        const std::string name = prefix + f.name;
        if (!mz_zip_writer_add_mem(&z, name.c_str(), f.text.data(), f.text.size(), MZ_DEFAULT_LEVEL)) {
            *why = "zip: cannot add " + name + " (" + mz_zip_get_error_string(mz_zip_get_last_error(&z)) + ")";
            mz_zip_writer_end(&z);
            return false;
        }
    }
    void* buf = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&z, &buf, &size)) {
        *why = std::string("zip: cannot finish (") + mz_zip_get_error_string(mz_zip_get_last_error(&z)) + ")";
        mz_zip_writer_end(&z);
        return false;
    }
    out->assign(static_cast<const uint8_t*>(buf), static_cast<const uint8_t*>(buf) + size);
    mz_free(buf);
    mz_zip_writer_end(&z);
    return true;
}

}  // namespace nxrt::games::pkp::world::log_files
