// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <mutex>
#include <string>
#include <string_view>

#include "common/common_types.h"

namespace VideoCore {

/// The post-processing effects in use, as the setting spells them. The frontend changes the
/// setting while the renderer draws, so the renderer reads this copy instead of the setting.
class PostEffectsChain {
public:
    void Set(std::string_view new_chain) {
        std::scoped_lock lock{mutex};
        if (version != 0 && chain == new_chain) {
            return;
        }
        chain = new_chain;
        ++version;
    }

    /// Copies the chain to [out] and returns true if it changed since [seen] (updated).
    [[nodiscard]] bool Update(u64& seen, std::string& out) const {
        std::scoped_lock lock{mutex};
        if (seen == version) {
            return false;
        }
        seen = version;
        out = chain;
        return true;
    }

private:
    mutable std::mutex mutex;
    std::string chain;
    u64 version{};
};

inline PostEffectsChain post_effects_chain;

} // namespace VideoCore
