// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <chrono>
#include <mutex>
#include <random>
#include <string>
#include <string_view>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/lemon_nex.h"
#include "common/logging/log.h"
#include "core/hle/service/acc/lemon_nex_id_token.h"

namespace Service::Account::LemonNex {

namespace {

// How long a token stays valid for the game, and how long we hand out the same one.
constexpr s64 TokenLifetimeSeconds = 3 * 60 * 60;
constexpr auto ReuseFor = std::chrono::hours{2};

std::string Base64Url(std::string_view data) {
    static constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    u32 bits = 0;
    int count = 0;
    for (const char c : data) {
        bits = (bits << 8) | static_cast<u8>(c);
        count += 8;
        while (count >= 6) {
            count -= 6;
            out.push_back(alphabet[(bits >> count) & 0x3F]);
        }
    }
    if (count > 0) {
        out.push_back(alphabet[(bits << (6 - count)) & 0x3F]);
    }
    return out; // JWTs leave out the '=' padding
}

std::string RandomBytes(size_t size) {
    std::random_device device;
    std::string out(size, '\0');
    for (char& c : out) {
        c = static_cast<char>(device() & 0xFF);
    }
    return out;
}

std::string RandomHex(size_t bytes) {
    std::string out;
    for (const char c : RandomBytes(bytes)) {
        out += fmt::format("{:02x}", static_cast<u8>(c));
    }
    return out;
}

std::string BuildIdToken(const Common::LemonNex::Session& session) {
    const s64 now = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    const nlohmann::json header{{"alg", "RS256"}, {"typ", "JWT"}};
    const nlohmann::json payload{
        {"iss", "https://e0d67c509fb203858ebcb2fe3f88c2aa.baas.nintendo.com"},
        {"sub", RandomHex(8)},
        {"typ", "id_token"},
        {"iat", now},
        {"exp", now + TokenLifetimeSeconds},
        {"jti", RandomHex(16)},
        {"nintendo", {{"dt", "NX Prod 1"}, {"pc", "HAC"}, {"ist", false}}},
        {"lnex", session.token},
    };
    // The signature is filler: a game could only check it with Nintendo's key, and lemon-nex
    // checks our token inside instead.
    return Base64Url(header.dump()) + "." + Base64Url(payload.dump()) + "." +
           Base64Url(RandomBytes(256));
}

} // Anonymous namespace

std::optional<u64> GetNetworkServiceAccountId() {
    const auto session = Common::LemonNex::GetSession();
    if (!session) {
        return std::nullopt;
    }
    return session->pid;
}

std::vector<u8> GetIdToken() {
    static std::mutex mutex;
    static std::string cached;
    static std::string cached_for; // the session token it carries
    static std::chrono::steady_clock::time_point reuse_until{};

    const auto session = Common::LemonNex::GetSession();
    if (!session) {
        LOG_WARNING(Service_ACC, "Lemon NEX: no session, the game gets no id token");
        return {};
    }

    std::scoped_lock lock{mutex};
    const auto now = std::chrono::steady_clock::now();
    if (cached.empty() || cached_for != session->token || now >= reuse_until) {
        cached = BuildIdToken(*session);
        cached_for = session->token;
        reuse_until = now + ReuseFor;
        LOG_INFO(Service_ACC, "Lemon NEX: id token issued ({} bytes)", cached.size());
    }
    return {cached.begin(), cached.end()};
}

} // namespace Service::Account::LemonNex
