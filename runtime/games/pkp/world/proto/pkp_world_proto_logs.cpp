// SPDX-License-Identifier: GPL-3.0-or-later
// World server protocol: Logs (kind 32, the console's gather-logs).
#include "world/proto/pkp_world_proto.h"

namespace nxrt::games::pkp::world::proto {

std::vector<uint8_t> encode(const Logs& l) {
    Writer w;
    w.u8(static_cast<uint8_t>(l.type)).u32(l.id).str(l.prefix).str(l.note).u32(static_cast<uint32_t>(l.zip.size()));
    if (!l.zip.empty()) w.bytes(l.zip.data(), l.zip.size());
    return std::move(w.b);
}

bool decode(const uint8_t* body, size_t n, Logs* l, std::string* why) {
    Reader r(body, n);
    const uint8_t ty = r.u8();
    if (ty != static_cast<uint8_t>(LogsType::Request) && ty != static_cast<uint8_t>(LogsType::Bundle)) {
        *why = "Logs has unknown type " + std::to_string(ty);
        return false;
    }
    l->type = static_cast<LogsType>(ty);
    l->id = r.u32();
    l->prefix = r.str();
    l->note = r.str();
    const uint32_t len = r.u32();
    if (len > kLogsZipMax) {
        *why = "Logs zip of " + std::to_string(len) + " bytes is over the " + std::to_string(kLogsZipMax) + " limit";
        return false;
    }
    if (r.ok && len) {
        if (!r.need(len)) {
            *why = "Logs of " + std::to_string(n) + " bytes is shorter than its zip";
            return false;
        }
        l->zip.assign(body + r.o, body + r.o + len);
        r.o += len;
    }
    if (!r.done()) {
        *why = "Logs of " + std::to_string(n) + " bytes does not parse";
        return false;
    }
    return true;
}

}  // namespace nxrt::games::pkp::world::proto
