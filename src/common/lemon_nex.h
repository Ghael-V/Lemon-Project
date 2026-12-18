// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/common_types.h"

// Lemon NEX: Lemon's own servers for the games' online play (LemonNetwork, lemon-nex). While it
// is on, the games' lookups of Nintendo's game servers resolve to our server and the account
// service hands the games our identity. Independent of any other online service in the emulator.
//
// The session's PID and token identify the player: never log them.
namespace Common::LemonNex {

struct Session {
    u64 pid{};
    std::string username;
    std::string token; ///< Our NEX session token, carried in the id token's "lnex" claim.
};

/// What a game publishes with its presence for its friends (the application field of
/// nn::friends' presence). MK8D puts there what a friend needs to find its room.
using PresenceData = std::array<u8, 0xC0>;

/// A Lemon Online friend as the games' friend service shows them.
struct Friend {
    u64 pid{};            ///< Their Lemon NEX PID: what games see as their account id.
    std::string nickname;
    bool online{};
    bool same_game{};     ///< Playing the game that is running here.
    PresenceData presence_data{}; ///< What their game published, when it is this game.
};

/// True while the frontend has handed over a session: the game then plays online on our servers.
bool IsEnabled();

/// Set by the frontend before a game boots; a session without a PID or a token is dropped.
void SetSession(Session session);
void ClearSession();
std::optional<Session> GetSession();

/// Where to look up this host while Lemon NEX is on, best first: each entry is a name or an
/// address, and the first one that resolves answers. Empty when Lemon NEX is off or the host is
/// not one of Nintendo's.
std::vector<std::string> RedirectFor(std::string_view host);

/// RedirectFor without the on/off check, for given settings (empty = the default).
/// - The NAT check host (nncs2-*) goes to the NAT address.
/// - A server address set in the settings answers for every other host (developer builds).
/// - Otherwise a game server host (g<id>-...) goes to g<id>.nex.lemon-emu.org, then to
///   nex.lemon-emu.org, then to the built-in address. Each game can then move to another
///   machine with a DNS record, without a client update.
std::vector<std::string> RedirectCandidates(std::string_view host, std::string_view server_setting,
                                            std::string_view nat_setting);

/// Fills in the environment of an NSD host name: '%' becomes "lp1", the retail environment.
std::string ExpandNsdHost(std::string host);

/// Set by the frontend: the friends who have a Lemon NEX PID. Replaces the previous list.
void SetFriends(std::vector<Friend> friends);
std::vector<Friend> GetFriends();

/// The game running here published new presence data.
void SetOwnPresenceData(const PresenceData& data);

/// The latest presence data of the game running here, and a count that changes each time it is
/// set, so the frontend can tell when to pass it on. A new session starts with no data.
std::pair<u64, PresenceData> GetOwnPresenceData();

/// Remembers which host a redirected address stands for, so a TLS connection that only knows
/// the address can still name the host (SNI).
void RememberRedirect(const std::string& address, std::string host);

/// The host a redirected address stands for, or empty.
std::string HostForAddress(const std::string& address);

/// Whether a server key is one of our Lemon NEX servers'. Our servers stand in for Nintendo's
/// hosts, so no public authority vouches for them: the client trusts exactly these keys instead.
/// spki_sha256 is the SHA-256 of the key's DER SubjectPublicKeyInfo.
bool IsServerKey(std::span<const u8, 32> spki_sha256);

} // namespace Common::LemonNex
