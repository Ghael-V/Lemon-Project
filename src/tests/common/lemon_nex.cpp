// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/lemon_nex.h"

using Common::LemonNex::RedirectCandidates;
using List = std::vector<std::string>;

TEST_CASE("LemonNex: a game server goes to its own name first", "[common]") {
    REQUIRE(RedirectCandidates("g22306d00-lp1.s.n.srv.nintendo.net", "", "") ==
            List{"g22306d00.nex.lemon-emu.org", "nex.lemon-emu.org", "51.210.86.231"});
    // The game may ask in capitals.
    REQUIRE(RedirectCandidates("G22306D00-lp1.s.n.srv.nintendo.net", "", "") ==
            List{"g22306d00.nex.lemon-emu.org", "nex.lemon-emu.org", "51.210.86.231"});
}

TEST_CASE("LemonNex: other Nintendo hosts share our server", "[common]") {
    REQUIRE(RedirectCandidates("api.lp1.s.n.srv.nintendo.net", "", "") ==
            List{"nex.lemon-emu.org", "51.210.86.231"});
    // "g" followed by something that is not a game server id.
    REQUIRE(RedirectCandidates("gamelist-lp1.nintendo.net", "", "") ==
            List{"nex.lemon-emu.org", "51.210.86.231"});
    REQUIRE(RedirectCandidates("g-lp1.nintendo.net", "", "") ==
            List{"nex.lemon-emu.org", "51.210.86.231"});
}

TEST_CASE("LemonNex: the NAT check keeps its own address", "[common]") {
    REQUIRE(RedirectCandidates("nncs2-lp1.n.n.srv.nintendo.net", "", "") == List{"159.173.142.58"});
    REQUIRE(RedirectCandidates("nncs2-lp1.n.n.srv.nintendo.net", "", "10.0.0.2") ==
            List{"10.0.0.2"});
}

TEST_CASE("LemonNex: a server set in the settings answers for every game", "[common]") {
    REQUIRE(RedirectCandidates("g22306d00-lp1.s.n.srv.nintendo.net", "192.168.1.17", "") ==
            List{"192.168.1.17"});
}

TEST_CASE("LemonNex: hosts outside nintendo.net are left alone", "[common]") {
    REQUIRE(RedirectCandidates("lemon-emu.org", "", "").empty());
    REQUIRE(RedirectCandidates("g22306d00-lp1.notnintendo.net", "", "").empty());
    REQUIRE(RedirectCandidates("nintendo.net.example.com", "", "").empty());
}
