// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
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
}

void ClearSession() {
    std::scoped_lock lock{g_mutex};
    g_session.reset();
    g_active = false;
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

void RememberRedirect(const std::string& address, std::string host) {
    std::scoped_lock lock{g_mutex};
    g_hosts_by_address[address] = std::move(host);
}

std::string HostForAddress(const std::string& address) {
    std::scoped_lock lock{g_mutex};
    const auto it = g_hosts_by_address.find(address);
    return it != g_hosts_by_address.end() ? it->second : std::string{};
}

} // namespace Common::LemonNex
