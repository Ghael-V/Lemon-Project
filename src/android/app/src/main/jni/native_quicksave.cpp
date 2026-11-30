// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Lemon-only quick save / quick load / cheat search implementations.
//
// These were dropped from native.cpp by the multiprocess port (their JNI entry
// points had no IPC counterpart); they are restored here as pure EmulationSession
// implementations, reached from Kotlin through the protobuf IPC methods declared
// in suyu_ipc.proto (NativeLibrary_quickSave*, NativeLibrary_getQuickSaveSlots,
// NativeLibrary_cheat*).

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fmt/format.h>

#include "native.h"

#include "android_settings.h"
#include "audio_core/renderer/system_manager.h"
#include "common/fs/fs.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/hle/service/nvdrv/nvdrv_interface.h"
#include "core/hle/service/nvnflinger/buffer_queue_core.h"
#include "core/hle/service/sm/sm.h"
#include "core/memory_search.h"
#include "core/savestate.h"
#include "video_core/capture.h"
#include "video_core/gpu.h"
#include "video_core/host1x/host1x.h"
#include "video_core/textures/decoders.h"
namespace {
std::filesystem::path GetQuickSaveDir() {
    const auto dir = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveStateDir);
    void(Common::FS::CreateDirs(dir));
    return dir;
}

std::string GetQuickSavePath(u64 id) {
    return (GetQuickSaveDir() / fmt::format("quicksave-{}.bin", id)).string();
}

s64 UnixTimeMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// A Quick Save only loads in the run of the game it was made in, and each is over a gigabyte: the
// files of an earlier run (saves and their pictures, and those of earlier builds) are deleted when
// a game starts.
[[maybe_unused]] void DeleteOldQuickSaves() {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(GetQuickSaveDir(), error)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("quicksave") && entry.is_regular_file(error) &&
            !Common::FS::RemoveFile(entry.path())) {
            LOG_WARNING(Frontend, "Quick Save: could not delete '{}' from an earlier run", name);
        }
    }
}
} // namespace

std::string EmulationSession::QuickSaveThumbnailPath(u64 id) {
    return (GetQuickSaveDir() / fmt::format("quicksave-{}.jpg", id)).string();
}

namespace {
// The audio renderer goes on while the game is paused, signalling the game's audio thread every
// few milliseconds: a Quick Save or Load comparing the game's threads found that thread awake
// moments after it had looked, and looked again for seconds (often until it gave up). So it is
// held while the game is paused for one, and goes on while the game runs between looks.
bool audio_held = false;

void HoldAudio() {
    if (!AudioCore::Renderer::SystemManager::Hold()) {
        LOG_WARNING(Frontend, "Quick Save/Load: an audio frame was still being made");
    }
}

class QuickStateAudioHold {
public:
    QuickStateAudioHold() {
        HoldAudio();
        audio_held = true;
    }
    ~QuickStateAudioHold() {
        audio_held = false;
        AudioCore::Renderer::SystemManager::Release();
    }
};

} // namespace

void EmulationSession::RunForAMoment(std::chrono::milliseconds duration) {
    if (audio_held) {
        AudioCore::Renderer::SystemManager::Release();
    }
    m_system.Run();
    std::this_thread::sleep_for(duration);
    m_system.Pause();
    if (audio_held) {
        HoldAudio();
    }
}

bool EmulationSession::WaitForSafeMoment(bool can_run, const std::vector<u32>* target,
                                         std::chrono::steady_clock::time_point deadline,
                                         const std::vector<u64>* target_tls,
                                         std::unique_lock<std::shared_timed_mutex>* gate,
                                         Core::SaveState::LoadCheck* check,
                                         const std::vector<u32>* target_svc) {
    static constexpr int MaxAttempts = 100;
    static constexpr auto Step = std::chrono::milliseconds(30);
    std::vector<u32> previous;
    int equal_in_a_row = 0;
    // For the log: how often each thread's wait changed from one look to the next, and the last
    // change, plus the looks that found an arbitration wait (see LogNoSafeMoment).
    int looks = 0;
    int arbiter_looks = 0;
    std::vector<ThreadChurn> churn;
    std::minstd_rand jitter{
        static_cast<u32>(std::chrono::steady_clock::now().time_since_epoch().count())};
    // For a save: a load has to find every thread in the state it had at the save, and
    // a save caught a busy thread in a passing state (the main thread mid-work, another in the
    // middle of a kernel call) could not be loaded again for a long time.
    // So first watch the threads for a while and count each one's states; then save at a look where
    // each thread is in the state it was seen in most, the one a load is most likely to find again.
    static constexpr int ObserveLooks = 30;
    static constexpr int StrictLooks = 50; // then one thread may be off its usual state
    std::vector<std::unordered_map<u32, int>> seen;
    std::vector<u32> usual;
    int observed = 0;
    int picking = 0;
    for (int attempt = 0; attempt < MaxAttempts && std::chrono::steady_clock::now() < deadline;
         attempt++) {
        looks++;
        // Some threads wait on the GPU (one on a request the GPU completes, another on a GPU
        // event). Whether they are still waiting depends on whether the GPU has caught up, and the
        // save and the restore wait for it, which woke them after they were looked at (a load
        // refused itself 133 times on one of them). So let the GPU catch up before every look, at a
        // save and at a load alike, and compare the threads as they are once it has.
        (void)m_system.GPU().SettleFor(std::chrono::milliseconds(2000));
        // A load looks with no service able to answer (see the gate parameter): a game had a
        // thread waiting for an answer about half the time, and after a look found it waiting as
        // at the save, the answer came before the restore looked again, up to 13 times in a row,
        // until the load gave up.
        const bool gate_closed = gate != nullptr && Core::SaveState::CloseServiceGate(
                                                        *gate, std::chrono::milliseconds(50));
        const std::vector<u32> now = Core::SaveState::WaitSignature(m_system, target_tls);
        const bool arbiter = Core::SaveState::HasRiskyPendingWaits(m_system);
        if (arbiter) {
            arbiter_looks++;
        }
        if (churn.size() != now.size()) {
            churn.assign(now.size(), {});
        }
        if (!previous.empty() && previous.size() == now.size()) {
            for (size_t i = 0; i < now.size(); i++) {
                if (previous[i] != now[i]) {
                    churn[i].changes++;
                    churn[i].from = previous[i];
                    churn[i].to = now[i];
                }
            }
        }
        equal_in_a_row = (now == previous) ? equal_in_a_row + 1 : 0;
        previous = now;

        bool good = false;
        if (target == nullptr && can_run) {
            if (seen.size() != now.size()) {
                // The thread count changed: start counting again.
                seen.assign(now.size(), {});
                usual.clear();
                observed = 0;
                picking = 0;
            }
            if (observed < ObserveLooks) {
                for (size_t i = 0; i < now.size(); i++) {
                    seen[i][now[i]]++;
                }
                if (++observed == ObserveLooks) {
                    usual.resize(now.size());
                    for (size_t i = 0; i < now.size(); i++) {
                        usual[i] = std::max_element(seen[i].begin(), seen[i].end(),
                                                    [](const auto& a, const auto& b) {
                                                        return a.second < b.second;
                                                    })
                                       ->first;
                    }
                }
            } else {
                std::vector<size_t> off;
                for (size_t i = 0; i < now.size(); i++) {
                    if (now[i] != usual[i]) {
                        off.push_back(i);
                    }
                }
                // An address-arbiter wait is fine where it is the thread's usual state: a load then
                // finds it in the same wait on the same address (a game's main thread waits on one
                // between frames in some areas and on loading screens, in 88 of 100 looks, so no
                // save could be made there). One caught in a passing arbiter wait is an event or
                // lock changing hands: not then.
                const bool passing_arbiter = std::ranges::any_of(off, [&](size_t i) {
                    return (now[i] & 0x7F) ==
                           static_cast<u32>(Kernel::ThreadWaitReasonForDebugging::Arbitration);
                });
                // Nor a thread off its usual state waiting for a service's answer: the service
                // answers within milliseconds, also while the game is paused, so a load finds it
                // there only now and then and it has moved on by the time the restore looks again
                // (a load refused itself 8 times on one such thread).
                const bool passing_ipc = std::ranges::any_of(off, [&](size_t i) {
                    return (now[i] & 0x7F) ==
                           static_cast<u32>(Kernel::ThreadWaitReasonForDebugging::IPC);
                });
                const size_t allowed = ++picking <= StrictLooks ? 0 : 1;
                if (!passing_arbiter && !passing_ipc && off.size() <= allowed) {
                    // The save waits for the GPU and copies what it drew first; the GPU work that
                    // finishes then can wake a thread (one waiting on an event was saved as
                    // running), so do that now and take this look only if nothing changed.
                    Core::SaveState::CopyGpuDrawnImages(m_system);
                    (void)m_system.GPU().SettleFor(std::chrono::milliseconds(2000));
                    const std::vector<u32> settled = Core::SaveState::WaitSignature(m_system);
                    if (settled != now) {
                        LOG_INFO(Frontend,
                                 "Quick Save: threads changed while the GPU caught up, looking "
                                 "again: {}",
                                 Core::SaveState::DescribeWaitDifferences(now, settled));
                        RunForAMoment(Step);
                        continue;
                    }
                    LOG_INFO(Frontend,
                             "Quick Save: typical moment after {} look(s), {} thread(s) off its "
                             "usual state",
                             looks, off.size());
                    return true;
                }
            }
        } else if (target != nullptr && target_tls != nullptr) {
            // Every thread as at the save first (the match asks for every arbiter wait of the save,
            // on the same address, and no other; the restore checks the full address). After a
            // while, or at once when threads of the save have ended or the game is held paused,
            // the restore may put threads back into their saved state (see Restore's
            // allow_rebuild): after a scene change the scene's threads have ended and long-lived
            // ones wait elsewhere, and no look would ever find them as at the save (a boss fight's
            // save, loaded after dying and waking at a bench, was refused every time).
            static constexpr int ExactLooks = 30;
            static const std::vector<u32> no_svc;
            const auto& svc = target_svc != nullptr ? *target_svc : no_svc;
            auto result = Core::SaveState::CheckLoad(m_system, *target, *target_tls, svc, false);
            if (!result.ok && (!can_run || looks > ExactLooks || result.ended > 0)) {
                result = Core::SaveState::CheckLoad(m_system, *target, *target_tls, svc, true);
            }
            if (check != nullptr) {
                *check = result;
            }
            good = result.ok && (gate == nullptr || gate_closed);
        } else if (target != nullptr) {
            good =
                Core::SaveState::SignaturesMatch(*target, now) && (gate == nullptr || gate_closed);
        } else if (!arbiter) {
            good = equal_in_a_row >= 2;
        }
        if (good) {
            return true;
        }
        if (gate != nullptr && gate->owns_lock()) {
            gate->unlock();
        }
        if (!can_run) {
            // Held paused by the user: nothing will change. A save has no way to check for
            // stability, so it only needs the lock handoff to be over; a load needs the match.
            const bool ok = target == nullptr && !arbiter;
            if (!ok) {
                LogNoSafeMoment(target, now, looks, arbiter_looks, churn, "paused by the user");
            }
            return ok;
        }
        // A little longer or shorter each time: with a fixed step the looks could keep falling on
        // the same point of the game's frame and never see the states that come at another.
        RunForAMoment(Step / 2 + std::chrono::milliseconds(jitter() % Step.count()));
    }
    LogNoSafeMoment(target, previous, looks, arbiter_looks, churn, "out of attempts or time");
    return false;
}

void EmulationSession::LogNoSafeMoment(const std::vector<u32>* target, const std::vector<u32>& last,
                                       int looks, int arbiter_looks,
                                       const std::vector<ThreadChurn>& churn, const char* why) {
    // What kept WaitForSafeMoment from finding a moment: for a load, the threads not as at the
    // save; for a save, the threads whose wait kept changing.
    std::vector<size_t> order;
    for (size_t i = 0; i < churn.size(); i++) {
        if (churn[i].changes > 0) {
            order.push_back(i);
        }
    }
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return churn[a].changes > churn[b].changes; });
    std::string changing;
    for (size_t n = 0; n < order.size() && n < 8; n++) {
        const auto& c = churn[order[n]];
        changing += fmt::format("{}thread {}: {} change(s), last {} -> {}", n > 0 ? "; " : "",
                                order[n], c.changes, Core::SaveState::DescribeWaitWord(c.from),
                                Core::SaveState::DescribeWaitWord(c.to));
    }
    LOG_WARNING(Frontend,
                "No safe moment ({}, {} look(s)): threads not matching the save: {}; threads whose "
                "wait kept changing: {}; looks with an arbitration wait: {} (now: {})",
                why, looks,
                target != nullptr ? Core::SaveState::DescribeWaitDifferences(*target, last)
                                  : std::string{"n/a (saving)"},
                changing.empty() ? std::string{"none"} : changing, arbiter_looks,
                Core::SaveState::DescribeRiskyPendingWaits(m_system));
}

void EmulationSession::WaitForGpuIdle(const char* what) {
    static constexpr auto Timeout = std::chrono::milliseconds(2000);
    const auto start = std::chrono::steady_clock::now();
    const bool idle = m_system.GPU().WaitForIdleFor(Timeout);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    if (!idle) {
        LOG_WARNING(Frontend, "{}: GPU still busy after {} ms, going ahead anyway", what, ms);
    }
}

void EmulationSession::RewindSyncpoints(
    const std::optional<std::array<u32, Tegra::Host1x::SyncpointManager::NumSyncpoints>>&
        saved_syncpoints) {
    if (!saved_syncpoints) {
        LOG_WARNING(Frontend, "Quick Load: no syncpoint values from a save, left as they are");
        return;
    }
    auto& host1x = m_system.GPU().Host1x().GetSyncpointManager();
    auto nvdrv =
        m_system.ServiceManager().GetService<Service::Nvidia::NVDRV>("nvdrv:s", true)->GetModule();
    auto& nvdrv_syncpoints = nvdrv->GetContainer().GetSyncpointManager();
    for (u32 id = 0; id < Tegra::Host1x::SyncpointManager::NumSyncpoints; id++) {
        const u32 now = host1x.GetGuestSyncpointValue(id);
        const u32 saved = (*saved_syncpoints)[id];
        const u32 delta = now - saved;
        if (delta == 0) {
            continue;
        }
        if (delta > 0x7FFFFFFF) {
            LOG_WARNING(Frontend, "Quick Load: syncpoint {} is at {}, behind the save's {}, left",
                        id, now, saved);
            continue;
        }
        const size_t waiting = host1x.RewindForRestore(id, delta);
        nvdrv_syncpoints.RewindForRestore(id, delta);
        const size_t fences = Service::android::BufferQueueCore::RewindFencesForRestore(id, delta);
        LOG_INFO(Frontend,
                 "Quick Load: syncpoint {} moved back {} to {} (host now {}), {} action(s) "
                 "waiting on it, {} display fence(s) moved",
                 id, delta, saved, host1x.GetHostSyncpointValue(id), waiting, fences);
    }
}

EmulationSession::QuickSaveResult EmulationSession::QuickSaveState() {
    std::scoped_lock lock(m_mutex);
    const bool was_paused = m_is_paused;
    if (!was_paused) {
        m_system.Pause();
    }
    std::optional<QuickStateAudioHold> audio_hold{std::in_place};

    // A save made while a thread is in the middle of a lock handoff can never be loaded back
    // without freezing the game, so wait for a moment a load can find again (see
    // WaitForSafeMoment).
    QuickSaveResult result = QuickSaveResult::NoSafeMoment;
    if (WaitForSafeMoment(!was_paused, nullptr)) {
        WaitForGpuIdle("Quick Save");
        u64 new_id = 0;
        const size_t limit = static_cast<size_t>(
            std::clamp(AndroidSettings::values.quick_save_slots.GetValue(), 1, MaxQuickSaveSlots));
        if (!MakeRoomForQuickSave(limit)) {
            result = QuickSaveResult::NoSpace;
        } else {
            new_id = m_next_slot_id++;
            const std::string path = GetQuickSavePath(new_id);
            result = Core::SaveState::Capture(m_system, path) ? QuickSaveResult::Saved
                                                              : QuickSaveResult::Failed;
            if (result == QuickSaveResult::Failed) {
                Core::SaveState::DiscardSave(path);
            }
        }
        if (result == QuickSaveResult::Saved) {
            QuickSaveSlot slot{new_id, UnixTimeMs(), {}};
            auto& saved = slot.host;
            saved.audio = AudioCore::Renderer::System::SnapshotAll();
            saved.engines = m_system.GPU().SnapshotEngines();
            saved.display_slots = Service::android::BufferQueueCore::SnapshotProducerSlots();
            auto& host1x = m_system.GPU().Host1x().GetSyncpointManager();
            saved.syncpoints.emplace();
            for (u32 id = 0; id < saved.syncpoints->size(); id++) {
                (*saved.syncpoints)[id] = host1x.GetGuestSyncpointValue(id);
            }

            // The picture the load dialog shows: the frame the game last presented, which is the
            // one on screen while it is paused for the save.
            const auto picture_start = std::chrono::steady_clock::now();
            std::vector<u8> picture;
            {
                using namespace VideoCore::Capture;
                const auto tiled = m_system.GPU().GetAppletCaptureBuffer();
                if (tiled.size() >= TiledSize) {
                    picture.resize(LinearWidth * LinearHeight * BytesPerPixel);
                    Tegra::Texture::UnswizzleTexture(picture, tiled, BytesPerPixel, LinearWidth,
                                                     LinearHeight, LinearDepth, BlockHeight,
                                                     BlockDepth);
                }
            }
            LOG_INFO(Frontend, "Quick Save: picture of slot {} taken in {} ms{}", slot.id,
                     std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - picture_start)
                         .count(),
                     picture.empty() ? " (none: the renderer gave no frame)" : "");

            std::scoped_lock slots_lock{m_slots_mutex};
            m_thumbnail = std::move(picture);
            m_slots.push_back(std::move(slot));
            while (m_slots.size() > limit) {
                DiscardQuickSaveSlot(0);
            }
        }
    } else {
        LOG_WARNING(Frontend, "Quick Save: no safe moment found, nothing was saved");
    }

    audio_hold.reset();
    if (!was_paused) {
        m_system.Run();
    }
    return result;
}

void EmulationSession::DiscardQuickSaveSlot(size_t index) {
    const u64 id = m_slots[index].id;
    Core::SaveState::DiscardSave(GetQuickSavePath(id));
    const std::string picture = QuickSaveThumbnailPath(id);
    if (Common::FS::Exists(picture)) {
        void(Common::FS::RemoveFile(picture));
    }
    m_slots.erase(m_slots.begin() + static_cast<std::ptrdiff_t>(index));
}

bool EmulationSession::MakeRoomForQuickSave(size_t limit) {
    // About the size of the last save (the game's memory changes little between saves), or before
    // the first one all the memory the game uses (a save skips what is zero), with some margin.
    u64 needed = 0;
    {
        std::scoped_lock slots_lock{m_slots_mutex};
        if (!m_slots.empty()) {
            std::error_code error;
            needed = std::filesystem::file_size(GetQuickSavePath(m_slots.back().id), error);
            if (error) {
                needed = 0;
            }
        }
    }
    if (needed == 0) {
        if (auto* process = m_system.ApplicationProcess()) {
            needed = process->GetUsedUserPhysicalMemorySize(m_system.Kernel());
        }
    }
    needed += needed / 20 + (64ULL << 20);

    const auto dir = GetQuickSaveDir();
    const auto available = [&dir] {
        std::error_code error;
        const auto space = std::filesystem::space(dir, error);
        return error ? std::numeric_limits<u64>::max() : static_cast<u64>(space.available);
    };
    // Slots that a new save would push out anyway go first, so that a full storage does not stop
    // saving once the slots are filled.
    std::scoped_lock slots_lock{m_slots_mutex};
    while (available() < needed && !m_slots.empty() && m_slots.size() >= limit) {
        LOG_WARNING(Frontend,
                    "Quick Save: {} MiB free, about {} MiB needed: slot {} deleted before saving",
                    available() >> 20, needed >> 20, m_slots.front().id);
        DiscardQuickSaveSlot(0);
    }
    if (available() < needed) {
        LOG_WARNING(Frontend, "Quick Save: {} MiB free, about {} MiB needed: nothing was saved",
                    available() >> 20, needed >> 20);
        return false;
    }
    return true;
}

std::vector<EmulationSession::QuickSaveSlotInfo> EmulationSession::QuickSaveSlots() const {
    std::scoped_lock slots_lock{m_slots_mutex};
    std::vector<QuickSaveSlotInfo> out;
    out.reserve(m_slots.size());
    for (const auto& slot : m_slots) {
        out.push_back(
            {slot.id, slot.saved_at_ms, Core::SaveState::CanStillLoad(GetQuickSavePath(slot.id))});
    }
    return out;
}

std::vector<u8> EmulationSession::TakeQuickSaveThumbnail() {
    std::scoped_lock slots_lock{m_slots_mutex};
    return std::exchange(m_thumbnail, {});
}

EmulationSession::QuickLoadResult EmulationSession::QuickLoadState(u64 id) {
    std::scoped_lock lock(m_mutex);
    const bool was_paused = m_is_paused;

    // A save from before the game started (an earlier run) cannot be loaded: refused at once, not
    // after looks that could never match (its threads all "ended"). Slots exist only in this run.
    const auto slot_it = id == 0 ? (m_slots.empty() ? m_slots.end() : std::prev(m_slots.end()))
                                 : std::ranges::find(m_slots, id, &QuickSaveSlot::id);
    if (slot_it == m_slots.end()) {
        return QuickLoadResult::NotThisSession;
    }
    const size_t slot_index = static_cast<size_t>(slot_it - m_slots.begin());
    const std::string path = GetQuickSavePath(slot_it->id);
    if (!Core::SaveState::HasSaveFromThisSession(path)) {
        return QuickLoadResult::NotThisSession;
    }

    // The game is paused, but other parts of the emulator can still wake its threads in the
    // milliseconds between looking at them and restoring (the restore itself checks again and
    // refuses, see RestoreFailure::NotSettled): so wait, try, and wait again if it was refused
    // for that reason.
    static constexpr int MaxTries = 20;
    // However many tries that takes, the player is not kept waiting much longer than this: up to
    // a minute could go by before (20 tries of up to 3 s each).
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    Core::SaveState::RestoreFailure failure = Core::SaveState::RestoreFailure::Other;
    bool restored = false;
    bool no_safe_moment = false;
    bool threads_missing = false;
    bool moved_past = false;
    std::optional<QuickStateAudioHold> audio_hold;
    for (int attempt = 0; attempt < MaxTries; attempt++) {
        m_system.Pause();
        if (!audio_hold) {
            audio_hold.emplace();
        }

        // A restore done while threads are waking or going to sleep leaves the game frozen or
        // aborted (see WaitSignature): wait until they wait the way they did at the save.
        std::vector<u32> saved_signature;
        std::vector<u64> saved_tls;
        std::vector<u32> saved_svc;
        if (!Core::SaveState::ReadSavedSignature(path, saved_signature, &saved_tls, &saved_svc)) {
            audio_hold.reset();
            if (!was_paused) {
                m_system.Run();
            }
            return QuickLoadResult::Failed; // no usable save
        }
        std::unique_lock gate{Core::SaveState::ServiceReplyGate(), std::defer_lock};
        Core::SaveState::LoadCheck check;
        if (!WaitForSafeMoment(!was_paused, &saved_signature, deadline, &saved_tls, &gate, &check,
                               &saved_svc)) {
            no_safe_moment = true;
            // Threads of the save have ended and cannot be created again in the state they were
            // saved in: the game is between scenes (a death screen can end a level's workers
            // until the level loads again).
            threads_missing = check.ended_blocked;
            // Or the save holds a thread that had already ended then, and the game has moved on:
            // waiting will not help (seen when a save made during a game's opening video was loaded
            // after it), only a new save will.
            moved_past = check.moved_past;
            break;
        }

        WaitForGpuIdle("Quick Load");
        restored = Core::SaveState::Restore(m_system, path, &failure, &gate, check.rebuilt > 0);
        if (gate.owns_lock()) {
            gate.unlock();
        }
        if (restored) {
            const auto& saved = m_slots[slot_index].host;
            if (saved.engines) {
                const size_t channels = m_system.GPU().RestoreEngines(*saved.engines);
                LOG_INFO(Frontend, "Quick Load: GPU engine state of {} channel(s) put back",
                         channels);
            }
            RewindSyncpoints(saved.syncpoints);
            AudioCore::Renderer::System::RestoreAll(saved.audio);
            Service::android::BufferQueueCore::RestoreProducerSlots(saved.display_slots);
        }
        if (restored || failure != Core::SaveState::RestoreFailure::NotSettled) {
            break;
        }
        if (attempt + 1 == MaxTries || std::chrono::steady_clock::now() >= deadline) {
            no_safe_moment = true;
        }
    }

    audio_hold.reset();
    if (!was_paused) {
        m_system.Run();
    }
    if (no_safe_moment) {
        LOG_WARNING(Frontend, "Quick Load: no safe moment found{}, nothing was changed",
                    moved_past        ? " (a thread that had ended at the save is in the way: "
                                        "the game has moved past the save)"
                    : threads_missing ? " (threads of the save have ended since)"
                                      : "");
        if (moved_past) {
            return QuickLoadResult::MovedPast;
        }
        return threads_missing ? QuickLoadResult::GameLoading : QuickLoadResult::NoSafeMoment;
    }
    if (restored) {
        // The slots after this one were made from what the load undid: they cannot load any more.
        std::scoped_lock slots_lock{m_slots_mutex};
        while (m_slots.size() > slot_index + 1) {
            DiscardQuickSaveSlot(m_slots.size() - 1);
        }
        return QuickLoadResult::Loaded;
    }
    return failure == Core::SaveState::RestoreFailure::MemoryLayoutChanged
               ? QuickLoadResult::Incompatible
               : QuickLoadResult::Failed;
}

std::vector<Core::MemorySearch::Match> EmulationSession::CheatSearch(
    s32 needle_value, Core::MemorySearch::ValueType type, float tolerance) {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::Search(m_system, needle_value, type, tolerance);
}

void EmulationSession::CheatTakeSnapshot() {
    std::scoped_lock lock(m_mutex);
    Core::MemorySearch::TakeSnapshot(m_system);
}

std::vector<Core::MemorySearch::Match> EmulationSession::CheatCompareSnapshot(
    Core::MemorySearch::Comparison comparison, Core::MemorySearch::ValueType type) {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::CompareSnapshot(m_system, comparison, type);
}

std::vector<Core::MemorySearch::Match> EmulationSession::CheatRefine(
    std::span<const Core::MemorySearch::Match> candidates,
    std::optional<Core::MemorySearch::Comparison> comparison, s32 needle_value,
    Core::MemorySearch::ValueType type, float tolerance) {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::Refine(m_system, candidates, comparison, needle_value, type,
                                      tolerance);
}

bool EmulationSession::CheatRead(u64 address, std::span<u8> out) {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::Read(m_system, address, out);
}

bool EmulationSession::CheatWrite(u64 address, std::span<const u8> value) {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::Write(m_system, address, value);
}

void EmulationSession::CheatSetFrozen(u64 address, s32 value) {
    std::scoped_lock lock(m_mutex);
    Core::MemorySearch::SetFrozen(m_system, address, value);
}

void EmulationSession::CheatClearFrozen(u64 address) {
    std::scoped_lock lock(m_mutex);
    Core::MemorySearch::ClearFrozen(address);
}

std::vector<Core::MemorySearch::Match> EmulationSession::CheatGetFrozen() {
    std::scoped_lock lock(m_mutex);
    return Core::MemorySearch::GetFrozen();
}
