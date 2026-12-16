// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/pkp_worker_inputs.h"
#include "core/pkp_game_version.h"
#include "core/pkp_guest.h"
#include "nxrt/log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace nxrt::games::pkp {
namespace {

constexpr uint64_t kViewRead = 0x909c1c;
constexpr uint64_t kViewRecord = 0x3573680;
constexpr uint64_t kFormatter = 0x11409c0;
constexpr uint64_t kLoadMessageReturn = 0x66c0c4;
constexpr size_t kMessageSize = 257;
std::atomic<bool> saw_view{}, repaired_view{}, saw_message{}, bad_part{};

bool first(std::atomic<bool>& seen) {
    return !seen.load(std::memory_order_relaxed) && !seen.exchange(true, std::memory_order_relaxed);
}

// The batch loads x21 once from main's relocated GOT slot +0x3487c88.
// Every iteration uses that same static view, including after calling the previous object's update.
void refresh_view(::Ctx* c, uint64_t pc, void*) {
    const uint64_t view = pc - kViewRead + kViewRecord;
    if (c->x[21] != view) {
        if (first(repaired_view))
            NXLOG_W("pkp", "object update: restored shared view %llx (worker had %llx)",
                    static_cast<unsigned long long>(view), static_cast<unsigned long long>(c->x[21]));
        c->x[21] = view;
    }
    if (first(saw_view)) NXLOG_I("pkp", "object update: using the shared view for placed-object batches");
}

// Copy at most the remaining output capacity. Check one guest page at a time so a NUL
// at the end of a readable page does not require the following page to exist.
bool append_part(uint64_t src, char* out, size_t capacity, size_t& used) {
    if (!src) return true;
    while (used < capacity) {
        const size_t in_page = static_cast<size_t>(mem::kPage - (src % mem::kPage));
        const size_t count = std::min(capacity - used, in_page);
        if (!guest::ok(src, count)) return false;
        const char* bytes = reinterpret_cast<const char*>(src);
        const char* end = static_cast<const char*>(std::memchr(bytes, 0, count));
        const size_t copy = end ? static_cast<size_t>(end - bytes) : count;
        std::memcpy(out + used, bytes, copy);
        used += copy;
        if (end) break;
        src += count;
    }
    return true;
}

// This caller assembles four pointers at sp+8 and an initially empty 257-byte output at sp+0x2c.
// Keep the inputs and the cursor separate from the guest buffer until the complete message is ready.
int format_load_message(::Ctx* c, uint64_t pc, void*) {
    if (c->x[30] != pc - kFormatter + kLoadMessageReturn) return 0;
    const uint64_t sp = c->x[31];
    std::array<uint64_t, 4> parts{};
    std::array<char, kMessageSize> message{};
    if (!guest::ok(sp, 0x2c + message.size())) return 0;
    std::memcpy(parts.data(), reinterpret_cast<const void*>(sp + 8), sizeof(parts));
    size_t used = 0;
    for (uint64_t part : parts) {
        const size_t start = used;
        if (!append_part(part, message.data(), message.size() - 1, used)) {
            used = start;
            if (first(bad_part)) NXLOG_W("pkp", "load message: omitted unreadable text at %llx", static_cast<unsigned long long>(part));
        }
    }
    message[used] = 0;
    std::memcpy(reinterpret_cast<void*>(sp + 0x2c), message.data(), used + 1);
    if (first(saw_message)) NXLOG_I("pkp", "load message: formatted the four fields");
    return 1;
}

void install(const FeatureInstall& in) {
    if constexpr (kGameBuild != 201) return;   // These worker sites have only been verified on 2.0.1a.
    in.hooks.add_inline(in.base + kViewRead, &refresh_view);
    in.hooks.add_entry(in.base + kFormatter, &format_load_message);
}

}  // namespace
const Feature kWorkerInputsFeature = {.name = "worker_inputs", .install = &install};
}  // namespace nxrt::games::pkp
