// SPDX-License-Identifier: GPL-3.0-or-later
// Dynamic Modtopia shared-library dispatch table: defaults to the statically linked `nxrt_modtopia`, and upgrades before the first scan
// when `<game>/modtopia/runtime.json` points to a newer ABI-compatible shared library placed by the launcher.
#define _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
#include "nxrt/mods.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "mods_internal.h"
#include "nxrt/log.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace stdfs = std::filesystem;

namespace nxrt::mods {

namespace {

constexpr const char* kTag = "mods";

CoreApi g_api = {
    &mt_loader_new,
    &mt_loader_free,
    &mt_loader_scan,
    &mt_loader_start,
    &mt_loader_frame,
    &mt_loader_save_written,
    &mt_hook_dispatch,
    &mt_loader_overlay_count,
    &mt_loader_overlay_root,
    &mt_loader_overlay_mod,
    &mt_loader_check_data,
    &mt_loader_apply_patches,
    &mt_loader_point_count,
    &mt_loader_point,
    &mt_loader_note,
    &mt_loader_count,
    &mt_loader_info,
    &mt_loader_find,
    &mt_loader_set_enabled,
    &mt_loader_save_list,
    &mt_setting_count,
    &mt_setting_info,
    &mt_setting_get_text,
    &mt_setting_get_number,
    &mt_setting_set_number,
    &mt_setting_set_text,
    &mt_loader_gameplay_mods,
    &mt_loader_host_mods,
};

bool find_json_key(const std::string& json, const char* key, size_t* value_pos) {
    const std::string pat = std::string("\"") + key + "\"";
    size_t p = json.find(pat);
    while (p != std::string::npos) {
        size_t q = p + pat.size();
        while (q < json.size() && std::isspace(static_cast<unsigned char>(json[q]))) ++q;
        if (q < json.size() && json[q] == ':') {
            ++q;
            while (q < json.size() && std::isspace(static_cast<unsigned char>(json[q]))) ++q;
            *value_pos = q;
            return true;
        }
        p = json.find(pat, p + 1);
    }
    return false;
}

bool json_str(const std::string& json, const char* key, std::string* out) {
    size_t q = 0;
    if (!find_json_key(json, key, &q) || q >= json.size() || json[q] != '"') return false;
    ++q;
    std::string val;
    while (q < json.size() && json[q] != '"') {
        if (json[q] == '\\' && q + 1 < json.size()) {
            val.push_back(json[q + 1]);
            q += 2;
        } else {
            val.push_back(json[q++]);
        }
    }
    if (q >= json.size()) return false;
    *out = std::move(val);
    return true;
}

bool json_u32(const std::string& json, const char* key, uint32_t* out) {
    size_t q = 0;
    if (!find_json_key(json, key, &q) || q >= json.size() || !std::isdigit(static_cast<unsigned char>(json[q]))) return false;
    char* end = nullptr;
    unsigned long v = std::strtoul(json.c_str() + q, &end, 10);
    if (end == json.c_str() + q) return false;
    *out = static_cast<uint32_t>(v);
    return true;
}

bool safe_rel_lib(const std::string& rel) {
    if (rel.empty() || rel.front() == '/' || rel.front() == '\\' || rel.find(':') != std::string::npos) return false;
    if (rel.find("..") != std::string::npos) return false;
    return true;
}

#ifdef _WIN32
using LibHandle = HMODULE;
LibHandle open_lib(const stdfs::path& p) {
    return LoadLibraryW(p.wstring().c_str());
}
void* sym_lib(LibHandle h, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(h, name));
}
void close_lib(LibHandle h) {
    if (h) FreeLibrary(h);
}
#else
using LibHandle = void*;
LibHandle open_lib(const stdfs::path& p) {
    return dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
}
void* sym_lib(LibHandle h, const char* name) {
    return dlsym(h, name);
}
void close_lib(LibHandle h) {
    if (h) dlclose(h);
}
#endif

template <typename Fn>
bool resolve(LibHandle h, const char* name, Fn* dst) {
    void* p = sym_lib(h, name);
    if (!p) {
        NXLOG_W(kTag, "mods: dynamic Modtopia library lacks symbol %s; using built-in %s", name, MT_CORE_VERSION);
        return false;
    }
    *dst = reinterpret_cast<Fn>(p);
    return true;
}

}  // namespace

const CoreApi& core_api() { return g_api; }

namespace detail {

bool load_dynamic(const std::string& modtopia_dir) {
    const stdfs::path base = stdfs::u8path(modtopia_dir);
    std::ifstream in(base / "runtime.json", std::ios::binary);
    if (!in) return false;
    const std::string json((std::istreambuf_iterator<char>(in)), {});
    in.close();

    uint32_t host_abi = 0;
    std::string meta_ver, lib_rel;
    if (!json_u32(json, "host_abi", &host_abi) || !json_str(json, "core_version", &meta_ver) || !json_str(json, "library", &lib_rel)) {
        NXLOG_W(kTag, "mods: ignoring unreadable runtime.json; using built-in %s", MT_CORE_VERSION);
        return false;
    }
    if (host_abi != MT_HOST_ABI_VERSION || mt_version_compare(meta_ver.c_str(), MT_CORE_VERSION) < 0 || !safe_rel_lib(lib_rel)) {
        return false;
    }
    const stdfs::path lib_path = base / stdfs::u8path(lib_rel);
    if (!stdfs::is_regular_file(lib_path)) return false;

    LibHandle h = open_lib(lib_path);
    if (!h) {
        NXLOG_W(kTag, "mods: could not load %s; using built-in %s", lib_rel.c_str(), MT_CORE_VERSION);
        return false;
    }

    uint32_t (*abi_fn)() = nullptr;
    const char* (*ver_fn)() = nullptr;
    if (!resolve(h, "mt_host_abi_version", &abi_fn) || !resolve(h, "mt_core_version", &ver_fn)) {
        close_lib(h);
        return false;
    }
    const char* dyn_ver = ver_fn();
    if (abi_fn() != MT_HOST_ABI_VERSION || !dyn_ver || mt_version_compare(dyn_ver, MT_CORE_VERSION) < 0) {
        NXLOG_W(kTag, "mods: skipping %s (abi=%u version=%s; built-in abi=%u version=%s)",
                lib_rel.c_str(), abi_fn(), dyn_ver ? dyn_ver : "?", MT_HOST_ABI_VERSION, MT_CORE_VERSION);
        close_lib(h);
        return false;
    }

    CoreApi next{};
    bool ok = true;
    ok &= resolve(h, "mt_loader_new", &next.loader_new);
    ok &= resolve(h, "mt_loader_free", &next.loader_free);
    ok &= resolve(h, "mt_loader_scan", &next.loader_scan);
    ok &= resolve(h, "mt_loader_start", &next.loader_start);
    ok &= resolve(h, "mt_loader_frame", &next.loader_frame);
    ok &= resolve(h, "mt_loader_save_written", &next.loader_save_written);
    ok &= resolve(h, "mt_hook_dispatch", &next.hook_dispatch);
    ok &= resolve(h, "mt_loader_overlay_count", &next.loader_overlay_count);
    ok &= resolve(h, "mt_loader_overlay_root", &next.loader_overlay_root);
    ok &= resolve(h, "mt_loader_overlay_mod", &next.loader_overlay_mod);
    ok &= resolve(h, "mt_loader_check_data", &next.loader_check_data);
    ok &= resolve(h, "mt_loader_apply_patches", &next.loader_apply_patches);
    ok &= resolve(h, "mt_loader_point_count", &next.loader_point_count);
    ok &= resolve(h, "mt_loader_point", &next.loader_point);
    ok &= resolve(h, "mt_loader_note", &next.loader_note);
    ok &= resolve(h, "mt_loader_count", &next.loader_count);
    ok &= resolve(h, "mt_loader_info", &next.loader_info);
    ok &= resolve(h, "mt_loader_find", &next.loader_find);
    ok &= resolve(h, "mt_loader_set_enabled", &next.loader_set_enabled);
    ok &= resolve(h, "mt_loader_save_list", &next.loader_save_list);
    ok &= resolve(h, "mt_setting_count", &next.setting_count);
    ok &= resolve(h, "mt_setting_info", &next.setting_info);
    ok &= resolve(h, "mt_setting_get_text", &next.setting_get_text);
    ok &= resolve(h, "mt_setting_get_number", &next.setting_get_number);
    ok &= resolve(h, "mt_setting_set_number", &next.setting_set_number);
    ok &= resolve(h, "mt_setting_set_text", &next.setting_set_text);
    ok &= resolve(h, "mt_loader_gameplay_mods", &next.loader_gameplay_mods);
    ok &= resolve(h, "mt_loader_host_mods", &next.loader_host_mods);
    if (!ok) {
        close_lib(h);
        return false;
    }

    g_api = next;
    NXLOG_I(kTag, "mods: using downloaded Modtopia %s (%s)", dyn_ver, lib_rel.c_str());
    return true;
}

}  // namespace detail
}  // namespace nxrt::mods
