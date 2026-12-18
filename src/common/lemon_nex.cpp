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
// Our DNS names: one per game server (g<id>.nex...), and one for all of them.
constexpr std::string_view NexDomain = "nex.lemon-emu.org";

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

// "g22306d00" for "g22306d00-lp1.s.n.srv.nintendo.net": the game server id, or empty.
std::string_view GameServerId(std::string_view host) {
    const size_t dash = host.find('-');
    if (dash == std::string_view::npos || dash < 2 || host[0] != 'g') {
        return {};
    }
    const std::string_view id = host.substr(0, dash);
    const bool hex = std::all_of(id.begin() + 1, id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
    return hex ? id : std::string_view{};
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

std::vector<std::string> RedirectCandidates(std::string_view host_in,
                                            std::string_view server_setting,
                                            std::string_view nat_setting) {
    const std::string host = Lowercase(host_in);
    if (!UnderNintendoNet(host)) {
        return {};
    }
    // The game's NAT check needs a second responder on another address.
    if (host.starts_with("nncs2-")) {
        return {std::string{nat_setting.empty() ? DefaultNatIp : nat_setting}};
    }
    if (!server_setting.empty()) {
        return {std::string{server_setting}};
    }
    std::vector<std::string> out;
    if (const std::string_view id = GameServerId(host); !id.empty()) {
        out.push_back(std::string{id} + "." + std::string{NexDomain});
    }
    out.emplace_back(NexDomain);
    out.emplace_back(DefaultServerIp);
    return out;
}

std::vector<std::string> RedirectFor(std::string_view host) {
    if (!IsEnabled()) {
        return {};
    }
    return RedirectCandidates(host, Settings::values.lemon_nex_server_ip.GetValue(),
                              Settings::values.lemon_nex_nat_ip.GetValue());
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
