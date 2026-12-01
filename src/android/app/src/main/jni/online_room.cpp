// SPDX-FileCopyrightText: Copyright 2026 Lemon Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Lemon Online: the link between the app's room screens and the core's RoomMember.
// The service (HTTP) hands the app a relay address and a one-use ticket; this file only joins and
// leaves that relay and reports back what the RoomMember sees. Lemon keeps one global RoomMember,
// created by the first Network::Init() call; every game's LDN and socket services use it.
// Nothing here calls Network::Shutdown(): the RoomMember lives as long as the app.
// Tickets are credentials: they are never logged.
//
// Multiprocess port: the app reaches these through the protobuf IPC (suyu_ipc.proto,
// OnlineRoom_native*), and the RoomMember's callbacks travel back as backend -> frontend IPC calls
// (FrontendMethod OnlineRoom_onNative*), so the backend never touches a Java object.

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "binder.h"
#include "frontend_client.h"

#include "common/logging.h"
#include "core/memory/cheat_engine.h"
#include "network/network.h"
#include "network/room_member.h"

namespace {

std::mutex s_bind_mutex;
// The RoomMember the callbacks are on. If it is replaced, they are bound again to the new one.
std::weak_ptr<Network::RoomMember> s_bound;

Network::RoomMember::CallbackHandle<Network::RoomMember::State> s_state_handle;
Network::RoomMember::CallbackHandle<Network::RoomMember::Error> s_error_handle;
Network::RoomMember::CallbackHandle<Network::RoomInformation> s_info_handle;

std::shared_ptr<Network::RoomMember> Member() {
    return Network::GetRoomMember().lock();
}

// Members as "nickname<US>game name<US>username" so Kotlin gets one flat String[]. The
// relay's username is "u" + the member's friend code (empty for anonymous members).
void SendMembers(const Network::RoomMember& member) {
    const auto& list = member.GetMemberInformation();
    std::vector<std::string> entries;
    entries.reserve(list.size());
    for (const auto& item : list) {
        entries.push_back(item.nickname + '\x1f' + item.game_info.name + '\x1f' + item.username);
    }
    FrontendClient::Instance().OnlineRoom_onNativeMembers(entries);
}

// Hooks the callbacks to the current RoomMember, unless they already are. Runs again before
// every join: a RoomMember made after the first binding would otherwise join rooms without
// telling the app (it stayed on "Connecting" while the room showed us in).
void BindCallbacks() {
    std::scoped_lock lock{s_bind_mutex};
    auto member = Member();
    if (!member) {
        LOG_ERROR(Network, "Online: no room member to bind to");
        return;
    }
    if (s_bound.lock() == member) {
        return;
    }
    s_bound = member;
    // The callbacks run on the RoomMember's network thread; the IPC layer gives each backend
    // thread its own message socket, so calling the frontend from here is safe.
    s_state_handle = member->BindOnStateChanged([](const Network::RoomMember::State& state) {
        FrontendClient::Instance().OnlineRoom_onNativeState(static_cast<int>(state));
    });
    s_error_handle = member->BindOnError([](const Network::RoomMember::Error& error) {
        LOG_INFO(Network, "Online: room error {}", static_cast<int>(error));
        FrontendClient::Instance().OnlineRoom_onNativeError(static_cast<int>(error));
    });
    s_info_handle = member->BindOnRoomInformationChanged([](const Network::RoomInformation&) {
        // Called right after the member list was rewritten, on the same thread: safe to read.
        if (auto room_member = Member()) {
            SendMembers(*room_member);
        }
    });
}

} // Anonymous namespace

void Binder::OnlineRoom_nativeBind() {
    // The app's start-up creates the RoomMember; make sure it exists before binding to it.
    // Network::Init keeps an existing one.
    Network::Init();
    BindCallbacks();
    return;
}

// Blocks while ENet connects (up to a few seconds): the frontend calls it off the UI thread.
void Binder::OnlineRoom_nativeJoin(const std::string& host, int32_t port,
                                   const std::string& nickname, const std::string& ticket) {
    auto member = Member();
    if (!member) {
        return;
    }
    BindCallbacks();
    if (member->IsConnected()) {
        member->Leave();
    }
    LOG_INFO(Network, "Online: joining relay {}:{}", host, port);
    // The room password stays empty: the service already checked it, the ticket is the pass.
    member->Join(nickname, host.c_str(), static_cast<u16>(port), 0, Network::NoPreferredIP, "",
                 ticket);
    return;
}

void Binder::OnlineRoom_nativeLeave() {
    if (auto member = Member(); member && member->IsConnected()) {
        LOG_INFO(Network, "Online: leaving the room");
        member->Leave();
    }
    return;
}

void Binder::OnlineRoom_nativeState(int32_t* ret) {
    auto member = Member();
    *ret = member ? static_cast<int32_t>(member->GetState()) : 0;
    return;
}

// A room that doesn't allow cheats: stop the cheat engine and the memory cheater while in it.
void Binder::OnlineRoom_nativeSetCheatsBlocked(bool blocked) {
    Core::Memory::SetCheatsBlocked(blocked);
    return;
}
