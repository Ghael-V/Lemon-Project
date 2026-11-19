// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <vector>

#include "common/common_types.h"

// Lemon NEX identity, as the account service hands it to the games.
namespace Service::Account::LemonNex {

/// The network service account ID of the Lemon NEX session, if there is one. Never log it.
std::optional<u64> GetNetworkServiceAccountId();

/// The id token the games forward in their NEX login: JWT-shaped, with our session token in its
/// "lnex" claim, which lemon-nex checks. Empty without a session.
std::vector<u8> GetIdToken();

} // namespace Service::Account::LemonNex
