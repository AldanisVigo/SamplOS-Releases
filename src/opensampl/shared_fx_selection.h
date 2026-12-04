// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/shared_fx_catalog.h"
#include <algorithm>

namespace opensampl_fx {
// Legacy arranger slots retain their serialized IDs until the unified
// project representation is migrated. This is the sole selection adapter.
inline constexpr int arrangerEffectCount = int(legacyArrangerToCanonical.size());
inline constexpr bool externalInsertType(int type) noexcept {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const unsigned ch = (unsigned(type) >> shift) & 255;
        if (ch < 33 || ch > 126) return false;
    }
    return true;
}

inline int normalizeArrangerEffect(int type) noexcept {
    if (externalInsertType(type)) return 0;
    return std::clamp(type, 0, arrangerEffectCount - 1);
}
inline int cycleArrangerEffect(int type, int delta) noexcept {
    const int step = delta % arrangerEffectCount;
    return (normalizeArrangerEffect(type) + step + arrangerEffectCount) % arrangerEffectCount;
}
inline Effect arrangerCanonicalEffect(int type) noexcept {
    return legacyArrangerToCanonical[size_t(normalizeArrangerEffect(type))];
}
inline const char* arrangerEffectName(int type) noexcept {
    const int id = normalizeArrangerEffect(type);
    if (id >= arrangerFlangerEffect) return legacyArrangerNames[size_t(id)];
    return effectNames[size_t(arrangerCanonicalEffect(id))];
}
} // namespace opensampl_fx
