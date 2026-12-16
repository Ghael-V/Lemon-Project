// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <map>
#include <mutex>

#include "common/lemon_nex.h"
#include "common/settings.h"

namespace Common::LemonNex {

namespace {

// Where Lemon NEX lives. The settings can point a developer build somewhere else.
constexpr const char* DefaultServerIp = "51.210.86.231";
constexpr const char* DefaultNatIp = "159.173.142.58";

std::mutex g_mutex;
std::optional<Session> g_session;
std::atomic_bool g_active{false};
std::vector<Friend> g_friends;
PresenceData g_own_presence{};
u64 g_own_presence_updates{};
std::map<std::string, std::string> g_hosts_by_address;

std::string Lowercase(std::string_view text) {
    std::string out{text};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool UnderNintendoNet(std::string_view host) {
    constexpr std::string_view domain = "nintendo.net";
    if (host == domain) {
        return true;
    }
    return host.size() > domain.size() && host.ends_with(domain) &&
           host[host.size() - domain.size() - 1] == '.';
}

std::string OrDefault(std::string value, const char* fallback) {
    return value.empty() ? std::string{fallback} : value;
}

} // Anonymous namespace

bool IsEnabled() {
    return g_active.load(std::memory_order_relaxed);
}

void SetSession(Session session) {
    std::scoped_lock lock{g_mutex};
    if (session.pid == 0 || session.token.empty()) {
        g_session.reset();
        g_active = false;
        return;
    }
    g_session = std::move(session);
    g_active = true;
    g_own_presence = {};
    ++g_own_presence_updates;
}

void ClearSession() {
    std::scoped_lock lock{g_mutex};
    g_session.reset();
    g_active = false;
    g_own_presence = {};
    ++g_own_presence_updates;
}

std::optional<Session> GetSession() {
    std::scoped_lock lock{g_mutex};
    return g_session;
}

std::optional<std::string> RedirectFor(std::string_view host_in) {
    if (!IsEnabled()) {
        return std::nullopt;
    }
    const std::string host = Lowercase(host_in);
    if (!UnderNintendoNet(host)) {
        return std::nullopt;
    }
    // The game's NAT check needs a second responder on another address.
    if (host.starts_with("nncs2-")) {
        return OrDefault(Settings::values.lemon_nex_nat_ip.GetValue(), DefaultNatIp);
    }
    return OrDefault(Settings::values.lemon_nex_server_ip.GetValue(), DefaultServerIp);
}

std::string ExpandNsdHost(std::string host) {
    for (size_t pos = host.find('%'); pos != std::string::npos; pos = host.find('%', pos + 3)) {
        host.replace(pos, 1, "lp1");
    }
    return host;
}

void SetFriends(std::vector<Friend> friends) {
    std::erase_if(friends, [](const Friend& f) { return f.pid == 0; });
    std::scoped_lock lock{g_mutex};
    g_friends = std::move(friends);
}

std::vector<Friend> GetFriends() {
    std::scoped_lock lock{g_mutex};
    return g_friends;
}

void SetOwnPresenceData(const PresenceData& data) {
    std::scoped_lock lock{g_mutex};
    g_own_presence = data;
    ++g_own_presence_updates;
}

std::pair<u64, PresenceData> GetOwnPresenceData() {
    std::scoped_lock lock{g_mutex};
    return {g_own_presence_updates, g_own_presence};
}

void RememberRedirect(const std::string& address, std::string host) {
    std::scoped_lock lock{g_mutex};
    g_hosts_by_address[address] = std::move(host);
}

bool IsServerKey(std::span<const u8, 32> spki_sha256) {
    // SHA-256 of each Lemon NEX server key's DER SubjectPublicKeyInfo. A key missing here needs a
    // client update, so the next key is listed before the server switches to it.
    static constexpr std::array<std::array<u8, 32>, 2> keys{{
        // Production key.
        {0xc7, 0xdd, 0x6f, 0x9d, 0x86, 0xdd, 0x6d, 0xaf, 0xb8, 0x5d, 0x49, 0x4f, 0x64, 0x4c, 0xa9, 0xff,
         0x00, 0xee, 0x32, 0xf0, 0x1d, 0x35, 0xe3, 0xd6, 0x13, 0xa6, 0x14, 0x45, 0xd1, 0x52, 0xa6, 0xc1},
        // Backup key, kept offline: the server can change keys without a client update.
        {0x85, 0x66, 0x7e, 0x5f, 0xab, 0xd5, 0x3e, 0xce, 0xe6, 0x82, 0x88, 0x0e, 0x38, 0x43, 0x89, 0x6a,
         0x43, 0x1b, 0xd3, 0x6b, 0x1f, 0x1a, 0x3a, 0xa0, 0xe3, 0x26, 0xde, 0x98, 0xee, 0xbb, 0x9c, 0xad},
    }};
    for (const auto& key : keys) {
        if (std::equal(key.begin(), key.end(), spki_sha256.begin())) {
            return true;
        }
    }
    return false;
}

std::string HostForAddress(const std::string& address) {
    std::scoped_lock lock{g_mutex};
    const auto it = g_hosts_by_address.find(address);
    return it != g_hosts_by_address.end() ? it->second : std::string{};
}

} // namespace Common::LemonNex
