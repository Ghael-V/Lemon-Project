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

/// The application field of a game's presence: what the game shares with its friends. MK8D's
/// Friends mode describes the room it hosts there, and friends join from it.
using PresenceData = std::array<u8, 0xC0>;

/// A Lemon Online friend as the games' friend service shows them.
struct Friend {
    u64 pid{};            ///< Their Lemon NEX PID: what games see as their account id.
    std::string nickname;
    bool online{};
    bool same_game{};     ///< Playing the game that is running here.
    PresenceData presence_data{}; ///< Their game's presence data; zeros when it shares none.
};

/// True while the frontend has handed over a session: the game then plays online on our servers.
bool IsEnabled();

/// Set by the frontend before a game boots; a session without a PID or a token is dropped.
void SetSession(Session session);
void ClearSession();
std::optional<Session> GetSession();

/// The address that answers for this host while Lemon NEX is on: the NAT check host (nncs2-*)
/// goes to the NAT address, every other host under nintendo.net to the server address. Nothing
/// for other hosts, or when the address it needs is not set.
std::optional<std::string> RedirectFor(std::string_view host);

/// Fills in the environment of an NSD host name: '%' becomes "lp1", the retail environment.
std::string ExpandNsdHost(std::string host);

/// Remembers which host a redirected address stands for, so a TLS connection that only knows
/// the address can still name the host (SNI).
/// Set by the frontend: the friends who have a Lemon NEX PID. Replaces the previous list.
void SetFriends(std::vector<Friend> friends);
std::vector<Friend> GetFriends();

/// Kept when the running game updates its presence; the frontend passes it on to the friends.
void SetOwnPresenceData(const PresenceData& data);

/// The running game's presence data, with a counter that moves on every update (and when a
/// session starts or ends, which clears the data).
std::pair<u64, PresenceData> GetOwnPresenceData();

void RememberRedirect(const std::string& address, std::string host);

/// The host a redirected address stands for, or empty.
std::string HostForAddress(const std::string& address);

/// Whether a server key is one of our Lemon NEX servers'. They stand in for Nintendo's hosts, so
/// no public authority vouches for them: the client trusts exactly these keys instead.
/// spki_sha256 is the SHA-256 of the key's DER SubjectPublicKeyInfo.
bool IsServerKey(std::span<const u8, 32> spki_sha256);

} // namespace Common::LemonNex
