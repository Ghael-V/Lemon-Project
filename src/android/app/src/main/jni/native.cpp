// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"

#include <algorithm>
#include <random>
#include <chrono>
#include <unordered_map>
#include <codecvt>
#include <cstdio>
#include <cstring>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <filesystem>
#include <dlfcn.h>
#include <unistd.h>

#include <iostream>
#ifdef ARCHITECTURE_arm64
#include <adrenotools/driver.h>
#endif

#include <android/api-level.h>
#include <android/native_window_jni.h>
#include <common/fs/fs.h>
#include <core/file_sys/patch_manager.h>
#include <core/file_sys/savedata_factory.h>
#include <core/loader/nro.h>
#include <frontend_common/content_manager.h>
#include <jni.h>

extern "C" {
#include <libavcodec/jni.h>
}

#include "android_settings.h"
#include "audio_core/renderer/system_manager.h"
#include "common/android/multiplayer/multiplayer.h"
#include "common/android/android_common.h"
#include "common/android/id_cache.h"
#include "common/dynamic_library.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/lemon_nex.h"
#include "common/scm_rev.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/string_util.h"
#include "common/thread.h"
#include "frontend_common/play_time_manager.h"
#include "core/constants.h"
#include "core/core.h"
#include "core/cpu_manager.h"
#include "core/crypto/key_manager.h"
#include "core/crypto/ncz_decompressor.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/nca_metadata.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/frontend/applets/cabinet.h"
#include "core/frontend/applets/controller.h"
#include "core/frontend/applets/error.h"
#include "core/frontend/applets/general.h"
#include "core/frontend/applets/mii_edit.h"
#include "core/frontend/applets/profile_select.h"
#include "core/frontend/applets/software_keyboard.h"
#include "core/frontend/applets/web_browser.h"
#include "common/android/applets/web_browser.h"
#include "core/file_sys/common_funcs.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applets.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/hle/service/nvdrv/nvdrv_interface.h"
#include "core/hle/service/nvnflinger/buffer_queue_core.h"
#include "core/hle/service/sm/sm.h"
#include "core/hle/service/set/system_settings_server.h"
#include "core/loader/loader.h"
#include "core/loader/nso.h"
#include "common/hex_util.h"
#include "core/memory_search.h"
#include "core/savestate.h"
#include "frontend_common/config.h"
#include "frontend_common/firmware_manager.h"
#ifdef ENABLE_UPDATE_CHECKER
#include "frontend_common/update_checker.h"
#endif
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_types.h"
#include "input_common/drivers/virtual_amiibo.h"
#include "jni/native.h"
#include "video_core/frame_gen/lossless_dll.h"
#include "video_core/gpu.h"
#include "video_core/host1x/host1x.h"
#include "video_core/renderer_base.h"
#include "video_core/renderer_vulkan/renderer_vulkan.h"
#include "video_core/capture.h"
#include "video_core/textures/decoders.h"
#include "video_core/frame_gen/presented_frames.h"
#include "video_core/vulkan_common/vulkan_instance.h"
#include "video_core/vulkan_common/vulkan_surface.h"
#include "video_core/shader_notify.h"
#include "network/announce_multiplayer_session.h"

#define jconst [[maybe_unused]] const auto
#define jauto [[maybe_unused]] auto

static EmulationSession s_instance;

//Abdroid Multiplayer which can be initialized with parameters
std::unique_ptr<AndroidMultiplayer> multiplayer{nullptr};
std::shared_ptr<Core::AnnounceMultiplayerSession> announce_multiplayer_session;

//Power Status default values
std::atomic<int> g_battery_percentage = {100};
std::atomic<bool> g_is_charging = {false};
std::atomic<bool> g_has_battery = {true};

// playtime
std::unique_ptr<PlayTime::PlayTimeManager> play_time_manager;

EmulationSession::EmulationSession() {
    m_vfs = std::make_shared<FileSys::RealVfsFilesystem>();
}

EmulationSession& EmulationSession::GetInstance() {
    return s_instance;
}

const Core::System& EmulationSession::System() const {
    return m_system;
}

Core::System& EmulationSession::System() {
    return m_system;
}

FileSys::ManualContentProvider* EmulationSession::GetContentProvider() {
    return m_manual_provider.get();
}

InputCommon::InputSubsystem& EmulationSession::GetInputSubsystem() {
    return m_input_subsystem;
}

const EmuWindow_Android& EmulationSession::Window() const {
    return *m_window;
}

EmuWindow_Android& EmulationSession::Window() {
    return *m_window;
}

ANativeWindow* EmulationSession::NativeWindow() const {
    return m_native_window;
}

void EmulationSession::SetNativeWindow(ANativeWindow* native_window) {
    m_native_window = native_window;
}

void EmulationSession::InitializeGpuDriver(const std::string& hook_lib_dir,
                                           const std::string& custom_driver_dir,
                                           const std::string& custom_driver_name,
                                           const std::string& file_redirect_dir) {
#ifdef ARCHITECTURE_arm64
    void* handle{};
    const char* file_redirect_dir_{};
    int featureFlags{};

    // Enable driver file redirection when renderer debugging is enabled.
    if (Settings::values.renderer_debug && file_redirect_dir.size()) {
        featureFlags |= ADRENOTOOLS_DRIVER_FILE_REDIRECT;
        file_redirect_dir_ = file_redirect_dir.c_str();
    }

    // Try to load a custom driver.
    if (custom_driver_name.size()) {
        // Confirmed via a real device log (Samsung S21+/Snapdragon 888): the first 1-2 calls
        // here returned null (falling through to the system driver below, which then failed
        // emulation almost immediately - "Unsuitable driver" - each time) before a later call
        // finally succeeded and ran the game fine for 40+ seconds. The system driver fallback
        // is not a safe first response on this device class, so retry the custom driver briefly
        // instead of giving up after one attempt.
        static constexpr int MaxAttempts = 3;
        static constexpr auto RetryDelay = std::chrono::milliseconds(50);
        for (int attempt = 0; attempt < MaxAttempts && !handle; ++attempt) {
            if (attempt > 0) {
                std::this_thread::sleep_for(RetryDelay);
            }
            handle = adrenotools_open_libvulkan(
                RTLD_NOW, featureFlags | ADRENOTOOLS_DRIVER_CUSTOM, nullptr, hook_lib_dir.c_str(),
                custom_driver_dir.c_str(), custom_driver_name.c_str(), file_redirect_dir_, nullptr);
            if (!handle) {
                // The diagnosis behind this retry was never confirmed with this path logging
                // anything (the "Unsuitable driver" lines in that report can also come from the
                // system-driver probes). Log it so the next report can tell.
                LOG_WARNING(Frontend, "Custom driver load attempt {}/{} failed ({}{})",
                            attempt + 1, MaxAttempts, custom_driver_dir, custom_driver_name);
            }
        }
    }

    // Try to load the system driver.
    if (!handle) {
        if (custom_driver_name.size()) {
            LOG_ERROR(Frontend, "Custom driver {} could not be loaded, falling back to the system "
                                "driver",
                      custom_driver_name);
        }
        handle = adrenotools_open_libvulkan(RTLD_NOW, featureFlags, nullptr, hook_lib_dir.c_str(),
                                            nullptr, nullptr, file_redirect_dir_, nullptr);
    }

    m_vulkan_library = std::make_shared<Common::DynamicLibrary>(handle);
#endif
}

bool EmulationSession::IsRunning() const {
    return m_is_running;
}

bool EmulationSession::IsPaused() const {
    return m_is_running && m_is_paused;
}

const Core::PerfStatsResults& EmulationSession::PerfStats() {
    m_perf_stats = m_system.GetAndResetPerfStats();
    return m_perf_stats;
}

int EmulationSession::ShadersBuilding() {
    auto& shader_notify = m_system.GPU().ShaderNotify();
    m_shaders_building = shader_notify.ShadersBuilding();
    return m_shaders_building;
}

void EmulationSession::SurfaceChanged() {
    if (!IsRunning()) {
        return;
    }
    m_window->OnSurfaceChanged(m_native_window);
}

void EmulationSession::ConfigureFilesystemProvider(const std::string& filepath) {
    const auto file = m_system.GetFilesystem()->OpenFile(filepath, FileSys::OpenMode::Read);
    if (!file) {
        return;
    }

    if (m_manual_provider->AddEntriesFromContainer(file)) {
        return;
    }

    auto loader = Loader::GetLoader(m_system, file);
    if (!loader) {
        return;
    }

    const auto file_type = loader->GetFileType();
    if (file_type == Loader::FileType::Unknown || file_type == Loader::FileType::Error) {
        return;
    }

    u64 program_id = 0;
    const auto res2 = loader->ReadProgramId(program_id);
    if (res2 == Loader::ResultStatus::Success && file_type == Loader::FileType::NCA) {
        m_manual_provider->AddEntry(FileSys::TitleType::Application,
                                    FileSys::GetCRTypeFromNCAType(FileSys::NCA{file}.GetType()),
                                    program_id, file);
    }
}

void EmulationSession::ConfigureFilesystemProviderFromGameFolder(const std::string& filepath) {
    if (!Settings::values.ext_content_from_game_dirs.GetValue()) {
        return;
    }
    ConfigureFilesystemProvider(filepath);
}

void EmulationSession::InitializeSystem(bool reload) {
    if (!reload) {
        // Initialize logging system
        Common::Log::Initialize();
        Common::Log::SetColorConsoleBackendEnabled(true);
        Common::Log::Start();

        m_input_subsystem.Initialize();
    }

    // Initialize filesystem.
    m_system.SetFilesystem(m_vfs);
    m_system.GetUserChannel().clear();
    m_manual_provider = std::make_unique<FileSys::ManualContentProvider>();
    m_system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    m_system.RegisterContentProvider(FileSys::ContentProviderUnionSlot::FrontendManual,
                                     m_manual_provider.get());
    m_system.GetFileSystemController().CreateFactories(*m_vfs);
}

void EmulationSession::SetAppletId(int applet_id) {
    m_applet_id = applet_id;
    m_system.GetFrontendAppletHolder().SetCurrentAppletId(
        static_cast<Service::AM::AppletId>(m_applet_id));
}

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
void DeleteOldQuickSaves() {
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

Core::SystemResultStatus EmulationSession::InitializeEmulation(const std::string& filepath,
                                                               const std::size_t program_index,
                                                               const bool frontend_initiated) {
    std::scoped_lock lock(m_mutex);

    // Create the render window.
    m_window = std::make_unique<EmuWindow_Android>(m_native_window, m_vulkan_library);

    // Initialize system.
    jauto android_keyboard = std::make_unique<Common::Android::SoftwareKeyboard::AndroidKeyboard>();
    jauto android_webapplet = std::make_unique<Common::Android::WebBrowser::AndroidWebBrowser>();
    m_software_keyboard = android_keyboard.get();
    m_system.SetShuttingDown(false);
    m_system.ApplySettings();
    Settings::LogSettings();
    m_system.HIDCore().ReloadInputDevices();
    m_system.SetFrontendAppletSet({
        nullptr,                     // Amiibo Settings
        nullptr,                     // Controller Selector
        nullptr,                     // Error Display
        nullptr,                     // Mii Editor
        nullptr,                     // Parental Controls
        nullptr,                     // Photo Viewer
        nullptr,                     // Profile Selector
        std::move(android_keyboard), // Software Keyboard
        std::move(android_webapplet),// Web Browser
        nullptr,                     // Net Connect
    });

    // Initialize filesystem.
    ConfigureFilesystemProvider(filepath);

    DeleteOldQuickSaves();

    // Load the ROM.
    const u64 previous_program_id =
        program_index != 0 && m_next_program_id.load() >
                                  static_cast<u64>(Service::AM::AppletProgramId::MaxProgramId)
            ? m_next_program_id.load()
            : 0;

    Service::AM::FrontendAppletParameters params{
        .program_id = previous_program_id,
        .applet_id = static_cast<Service::AM::AppletId>(m_applet_id),
        .launch_type = frontend_initiated ? Service::AM::LaunchType::FrontendInitiated
                                          : Service::AM::LaunchType::ApplicationInitiated,
        .program_index = static_cast<s32>(program_index),
        .previous_program_index =
            previous_program_id != 0
                ? static_cast<s32>(previous_program_id -
                                   FileSys::GetBaseTitleID(previous_program_id))
                : -1,
    };

    m_load_result = m_system.Load(EmulationSession::GetInstance().Window(), filepath, params);
    if (m_load_result != Core::SystemResultStatus::Success) {
        return m_load_result;
    }

    // Complete initialization.
    m_system.GPU().Start();
    m_system.GetCpuManager().OnGpuReady();
    m_system.RegisterExitCallback([&] { HaltEmulation(); });

    m_system.RegisterApplicationChangedCallback(
        [&](u64 changed_program_id) { RequestDiskShaderCacheReload(changed_program_id); });

    // Register an ExecuteProgram callback such that Core can execute a sub-program
    m_system.RegisterExecuteProgramCallback([&](std::size_t program_index_) {
        m_next_program_id = m_system.GetApplicationProcessProgramID();
        m_next_program_index = program_index_;
        EmulationSession::GetInstance().HaltEmulation();
    });

    OnEmulationStarted();
    return Core::SystemResultStatus::Success;
}

void EmulationSession::ShutdownEmulation() {
    std::scoped_lock lock(m_mutex);

    // Frozen Cheater addresses are only meaningful for the process they were found in - clear
    // them (and stop the background rewrite thread) before anything else here, so they can
    // never bleed into whatever game loads next.
    Core::MemorySearch::ClearAllFrozen();

    if (m_next_program_index != -1) {
        ChangeProgram(m_next_program_index);
        m_next_program_index = -1;
    }

    m_is_running = false;
    m_is_paused = false;
    // What the Quick Saves kept on the host belongs to the game that just ended.
    {
        std::scoped_lock slots_lock{m_slots_mutex};
        m_slots.clear();
        m_thumbnail.clear();
    }

    // Unload user input.
    m_system.HIDCore().UnloadInputDevices();

    // Enable all controllers
    m_system.HIDCore().SetSupportedStyleTag({Core::HID::NpadStyleSet::All});

    // Shutdown the main emulated process
    if (m_load_result == Core::SystemResultStatus::Success) {
        m_system.DetachDebugger();
        m_system.ShutdownMainProcess();
        m_load_result = Core::SystemResultStatus::ErrorNotInitialized;
        m_window.reset();
        OnEmulationStopped(Core::SystemResultStatus::Success);
        return;
    }

    // Tear down the render window.
    m_window.reset();
}

void EmulationSession::PauseEmulation() {
    std::scoped_lock lock(m_mutex);
    // While the game still loads (the app pauses on any onPause, e.g. a second tap on the game)
    // the kernel may not exist yet: only remember it, RunEmulation starts paused.
    if (m_is_running) {
        m_system.Pause();
    }
    m_is_paused = true;
}

void EmulationSession::UnPauseEmulation() {
    std::scoped_lock lock(m_mutex);
    if (m_is_running) {
        m_system.Run();
    }
    m_is_paused = false;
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

void EmulationSession::HaltEmulation() {
    std::scoped_lock lock(m_mutex);
    m_is_running = false;
    m_cv.notify_one();
}

void EmulationSession::RunEmulation() {
    {
        std::scoped_lock lock(m_mutex);
        m_is_running = true;
        // A change of the surface while the game was loading was ignored: the display may have
        // turned since the window was made, and the picture would keep the shape of the old one.
        if (m_native_window) {
            m_window->OnSurfaceChanged(m_native_window);
        }
    }

    // Load the disk shader cache.
    if (Settings::values.use_disk_shader_cache.GetValue()) {
        LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Prepare, 0, 0);
        m_system.Renderer().ReadRasterizer()->LoadDiskResources(
            m_system.GetApplicationProcessProgramID(), std::stop_token{}, LoadDiskCacheProgress);
        LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Complete, 0, 0);
    }

    {
        std::scoped_lock lock(m_mutex);
        if (!m_is_paused) {
            void(m_system.Run());
        }
    }

    if (m_system.DebuggerEnabled()) {
        m_system.InitializeDebugger();
    }

    while (true) {
        std::optional<u64> reload_title;
        {
            [[maybe_unused]] std::unique_lock lock(m_mutex);
            if (m_cv.wait_for(lock, std::chrono::milliseconds(800), [&]() {
                    return !m_is_running || m_pending_shader_cache_title.has_value();
                })) {
                if (!m_is_running) {
                    break;
                }
                reload_title = std::exchange(m_pending_shader_cache_title, std::nullopt);
            }
        }

        if (reload_title.has_value())
            ReloadDiskShaderCache(*reload_title);
    }

    // Reset current applet ID.
    m_applet_id = static_cast<int>(Service::AM::AppletId::Application);
}

void EmulationSession::RequestDiskShaderCacheReload(u64 program_id) {
    {
        std::scoped_lock lock(m_mutex);
        m_pending_shader_cache_title = program_id;
    }
    m_cv.notify_one();
}

void EmulationSession::ReloadDiskShaderCache(u64 program_id) {
    if (!Settings::values.use_disk_shader_cache.GetValue())
        return;

    LOG_INFO(Frontend, "Reloading disk shader cache for {:016X}", program_id);

    const bool was_paused = m_is_paused;

    m_system.Pause();
    m_system.GPU().WaitForIdle();
    m_system.GPU().ObtainContext();

    LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Prepare, 0, 0);
    m_system.Renderer().ReadRasterizer()->LoadDiskResources(program_id, std::stop_token{},
                                                            LoadDiskCacheProgress);
    LoadDiskCacheProgress(VideoCore::LoadCallbackStage::Complete, 0, 0);

    m_system.GPU().ReleaseContext();

    if (!was_paused)
        m_system.Run();
}

Common::Android::SoftwareKeyboard::AndroidKeyboard* EmulationSession::SoftwareKeyboard() {
    return m_software_keyboard;
}

void EmulationSession::LoadDiskCacheProgress(VideoCore::LoadCallbackStage stage, int progress,
                                             int max) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetDiskCacheProgressClass(),
                              Common::Android::GetDiskCacheLoadProgress(), static_cast<jint>(stage),
                              static_cast<jint>(progress), static_cast<jint>(max));
}

void EmulationSession::OnEmulationStarted() {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnEmulationStarted());
}

void EmulationSession::OnEmulationStopped(Core::SystemResultStatus result) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnEmulationStopped(), static_cast<jint>(result));
}

void EmulationSession::ChangeProgram(std::size_t program_index) {
    JNIEnv* env = Common::Android::GetEnvForThread();
    env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                              Common::Android::GetOnProgramChanged(),
                              static_cast<jint>(program_index));
}

u64 EmulationSession::GetProgramId(JNIEnv* env, jstring jprogramId) {
    auto program_id_string = Common::Android::GetJString(env, jprogramId);
    try {
        return std::stoull(program_id_string);
    } catch (...) {
        return 0;
    }
}

static Core::SystemResultStatus RunEmulation(const std::string& filepath,
                                             const size_t program_index,
                                             const bool frontend_initiated) {
    LOG_INFO(Frontend, "starting");

    if (filepath.empty()) {
        LOG_CRITICAL(Frontend, "failed to load: filepath empty!");
        return Core::SystemResultStatus::ErrorLoader;
    }

    SCOPE_EXIT {
        EmulationSession::GetInstance().ShutdownEmulation();
    };

    jconst result = EmulationSession::GetInstance().InitializeEmulation(filepath, program_index,
                                                                        frontend_initiated);
    if (result != Core::SystemResultStatus::Success) {
        return result;
    }

    EmulationSession::GetInstance().RunEmulation();

    return Core::SystemResultStatus::Success;
}

namespace {

struct CpuPartInfo {
    u32 vendor;
    u32 part;
    const char* name;
};

constexpr CpuPartInfo s_cpu_list[] = {
    // ARM - 0x41
    {0x41, 0xd01, "Cortex-A32"},
    {0x41, 0xd02, "Cortex-A34"},
    {0x41, 0xd04, "Cortex-A35"},
    {0x41, 0xd03, "Cortex-A53"},
    {0x41, 0xd05, "Cortex-A55"},
    {0x41, 0xd46, "Cortex-A510"},
    {0x41, 0xd80, "Cortex-A520"},
    {0x41, 0xd88, "Cortex-A520AE"},
    {0x41, 0xd07, "Cortex-A57"},
    {0x41, 0xd06, "Cortex-A65"},
    {0x41, 0xd43, "Cortex-A65AE"},
    {0x41, 0xd08, "Cortex-A72"},
    {0x41, 0xd09, "Cortex-A73"},
    {0x41, 0xd0a, "Cortex-A75"},
    {0x41, 0xd0b, "Cortex-A76"},
    {0x41, 0xd0e, "Cortex-A76AE"},
    {0x41, 0xd0d, "Cortex-A77"},
    {0x41, 0xd41, "Cortex-A78"},
    {0x41, 0xd42, "Cortex-A78AE"},
    {0x41, 0xd4b, "Cortex-A78C"},
    {0x41, 0xd47, "Cortex-A710"},
    {0x41, 0xd4d, "Cortex-A715"},
    {0x41, 0xd81, "Cortex-A720"},
    {0x41, 0xd89, "Cortex-A720AE"},
    {0x41, 0xd87, "Cortex-A725"},
    {0x41, 0xd44, "Cortex-X1"},
    {0x41, 0xd4c, "Cortex-X1C"},
    {0x41, 0xd48, "Cortex-X2"},
    {0x41, 0xd4e, "Cortex-X3"},
    {0x41, 0xd82, "Cortex-X4"},
    {0x41, 0xd85, "Cortex-X925"},
    {0x41, 0xd4a, "Neoverse E1"},
    {0x41, 0xd0c, "Neoverse N1"},
    {0x41, 0xd49, "Neoverse N2"},
    {0x41, 0xd8e, "Neoverse N3"},
    {0x41, 0xd40, "Neoverse V1"},
    {0x41, 0xd4f, "Neoverse V2"},
    {0x41, 0xd84, "Neoverse V3"},
    {0x41, 0xd83, "Neoverse V3AE"},
    // Qualcomm - 0x51
    {0x51, 0x201, "Kryo"},
    {0x51, 0x205, "Kryo"},
    {0x51, 0x211, "Kryo"},
    {0x51, 0x800, "Kryo 385 Gold"},
    {0x51, 0x801, "Kryo 385 Silver"},
    {0x51, 0x802, "Kryo 485 Gold"},
    {0x51, 0x803, "Kryo 485 Silver"},
    {0x51, 0x804, "Kryo 680 Prime"},
    {0x51, 0x805, "Kryo 680 Gold"},
    {0x51, 0x06f, "Krait"},
    {0x51, 0xc00, "Falkor"},
    {0x51, 0xc01, "Saphira"},
    {0x51, 0x001, "Oryon"},
};

const char* find_cpu_name(u32 vendor, u32 part) {
    for (const auto& cpu : s_cpu_list) {
        if (cpu.vendor == vendor && cpu.part == part) {
            return cpu.name;
        }
    }
    return nullptr;
}

u64 read_midr_sysfs(u32 cpu_id) {
    char path[128];
    std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u/regs/identification/midr_el1", cpu_id);

    FILE* f = std::fopen(path, "r");
    if (!f) return 0;

    char value[32];
    if (!std::fgets(value, sizeof(value), f)) {
        std::fclose(f);
        return 0;
    }
    std::fclose(f);

    return std::strtoull(value, nullptr, 16);
}

std::pair<u32, std::string> get_pretty_cpus() {
    std::map<u64, int> core_layout;
    u32 valid_cpus = 0;
    for (u32 i = 0; i < std::thread::hardware_concurrency(); ++i) {
        const auto midr = read_midr_sysfs(i);
        if (midr == 0) break;

        valid_cpus++;
        core_layout[midr]++;
    }

    std::string cpus;

    if (!core_layout.empty()) {
        const CpuPartInfo* lowest_part = nullptr;
        u32 lowest_part_id = 0xFFFFFFFF;

        for (const auto& [midr, count] : core_layout) {
            const auto vendor = (midr >> 24) & 0xff;
            const auto part = (midr >> 4) & 0xfff;

            if (!cpus.empty()) cpus += " + ";
            // A core that is not in the table (a chip newer than this build) must not take the
            // whole summary down: formatting a null name threw, and the caller then reported the
            // CPU as just "Unknown". Print the raw ids instead so the next log tells us what to add.
            if (const char* name = find_cpu_name(vendor, part)) {
                cpus += fmt::format("{}x {}", count, name);
            } else {
                cpus += fmt::format("{}x Unknown (implementer 0x{:02x}, part 0x{:03x})", count,
                                    vendor, part);
            }
        }
    }

    return {valid_cpus, cpus};
}

std::string get_arm_cpu_name() {
    std::map<u64, int> core_layout;
    for (u32 i = 0; i < std::thread::hardware_concurrency(); ++i) {
        const auto midr = read_midr_sysfs(i);
        if (midr == 0) break;

        core_layout[midr]++;
    }

    if (!core_layout.empty()) {
        const CpuPartInfo* lowest_part = nullptr;
        u32 lowest_part_id = 0xFFFFFFFF;

        for (const auto& [midr, count] : core_layout) {
            const auto vendor = (midr >> 24) & 0xff;
            const auto part = (midr >> 4) & 0xfff;

            for (const auto& cpu : s_cpu_list) {
                if (cpu.vendor == vendor && cpu.part == part) {
                    if (cpu.part < lowest_part_id) {
                        lowest_part_id = cpu.part;
                        lowest_part = &cpu;
                    }
                    break;
                }
            }
        }

        if (lowest_part) {
            return lowest_part->name;
        }
    }

    FILE* f = std::fopen("/proc/cpuinfo", "r");
    if (!f) return "";

    char buf[512];
    std::string result;

    auto trim = [](std::string& s) {
        const auto start = s.find_first_not_of(" \t\r\n");
        const auto end = s.find_last_not_of(" \t\r\n");
        s = (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
    };

    while (std::fgets(buf, sizeof(buf), f)) {
        std::string line(buf);
        if (line.find("Hardware") == 0) {
            auto pos = line.find(':');
            if (pos != std::string::npos) {
                result = line.substr(pos + 1);
                trim(result);
                break;
            }
        }
    }
    std::fclose(f);

    if (!result.empty()) {
        std::transform(result.begin(), result.end(), result.begin(), ::tolower);
    }

    return result;
}

const char* fallback_cpu_detection() {
    static std::string s_result = []() -> std::string {
        std::string result = get_arm_cpu_name();
        if (result.empty()) {
            return "Cortex-A34";
        }
        return result;
    }();

    return s_result.c_str();
}

} // namespace

extern "C" {
jint InitFFmpegOnLoad(JavaVM* vm) {
    av_jni_set_java_vm(vm, nullptr);
    return 0;
}
}

extern "C" {

void Java_dev_lemon_lemon_1emu_NativeLibrary_surfaceChanged(JNIEnv* env, jobject instance,
                                                          [[maybe_unused]] jobject surf) {
    EmulationSession::GetInstance().SetNativeWindow(ANativeWindow_fromSurface(env, surf));
    EmulationSession::GetInstance().SurfaceChanged();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_surfaceDestroyed(JNIEnv* env, jobject instance) {
    if (auto* native_window = EmulationSession::GetInstance().NativeWindow(); native_window) {
        ANativeWindow_release(native_window);
    }
    EmulationSession::GetInstance().SetNativeWindow(nullptr);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setAppDirectory(JNIEnv* env, jobject instance,
                                                           [[maybe_unused]] jstring j_directory) {
    Common::FS::SetAppDirectory(Common::Android::GetJString(env, j_directory));
}

int Java_dev_lemon_lemon_1emu_NativeLibrary_installFileToNand(JNIEnv* env, jobject instance,
                                                            jstring j_file, jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJDouble(env, max),
                                                   Common::Android::ToJDouble(env, progress));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };

    return static_cast<int>(
        ContentManager::InstallNSP(EmulationSession::GetInstance().System(),
                                   *EmulationSession::GetInstance().System().GetFilesystem(),
                                   Common::Android::GetJString(env, j_file), callback));
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_doesUpdateMatchProgram(JNIEnv* env, jobject jobj,
                                                                      jstring jprogramId,
                                                                      jstring jupdatePath) {
    const u64 program_id = FileSys::GetBaseTitleID(EmulationSession::GetProgramId(env, jprogramId));
    std::string updatePath = Common::Android::GetJString(env, jupdatePath);
    std::shared_ptr<FileSys::NSP> nsp = std::make_shared<FileSys::NSP>(
        EmulationSession::GetInstance().System().GetFilesystem()->OpenFile(
            updatePath, FileSys::OpenMode::Read));
    for (const auto& item : nsp->GetNCAs()) {
        for (const auto& nca_details : item.second) {
            if (nca_details.second->GetName().ends_with(".cnmt.nca")) {
                const auto update_id = FileSys::GetBaseTitleID(nca_details.second->GetTitleId());
                if (update_id == program_id) {
                    return true;
                }
            }
        }
    }
    return false;
}

void JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_initializeGpuDriver(JNIEnv* env,
                                                                       [[maybe_unused]] jclass clazz,
                                                                       jstring hook_lib_dir,
                                                                       jstring custom_driver_dir,
                                                                       jstring custom_driver_name,
                                                                       jstring file_redirect_dir) {
    // Log active Freedreno environment variables
    const char* tu_debug = getenv("TU_DEBUG");
    const char* fd_debug = getenv("FD_MESA_DEBUG");
    const char* ir3_debug = getenv("IR3_SHADER_DEBUG");
    const char* fd_rd_dump = getenv("FD_RD_DUMP");
    const char* tu_breadcrumbs = getenv("TU_BREADCRUMBS");

    if (tu_debug || fd_debug || ir3_debug || fd_rd_dump || tu_breadcrumbs) {
        LOG_INFO(Frontend, "[Freedreno] Initializing GPU driver with configuration:");
        if (tu_debug) LOG_INFO(Frontend, "[Freedreno]   TU_DEBUG={}", tu_debug);
        if (fd_debug) LOG_INFO(Frontend, "[Freedreno]   FD_MESA_DEBUG={}", fd_debug);
        if (ir3_debug) LOG_INFO(Frontend, "[Freedreno]   IR3_SHADER_DEBUG={}", ir3_debug);
        if (fd_rd_dump) LOG_INFO(Frontend, "[Freedreno]   FD_RD_DUMP={}", fd_rd_dump);
        if (tu_breadcrumbs) LOG_INFO(Frontend, "[Freedreno]   TU_BREADCRUMBS={}", tu_breadcrumbs);
    }

    EmulationSession::GetInstance().InitializeGpuDriver(
        Common::Android::GetJString(env, hook_lib_dir),
        Common::Android::GetJString(env, custom_driver_dir),
        Common::Android::GetJString(env, custom_driver_name),
        Common::Android::GetJString(env, file_redirect_dir));
}

[[maybe_unused]] static bool CheckKgslPresent() {
    constexpr auto KgslPath{"/dev/kgsl-3d0"};

    return access(KgslPath, F_OK) == 0;
}

[[maybe_unused]] static bool CheckMaliPresent() {
    constexpr auto MaliPath{"/dev/mali0"};

    return access(MaliPath, F_OK) == 0;
}

[[maybe_unused]] bool SupportsCustomDriver() {
    if (android_get_device_api_level() < 28) {
        return false;
    }
    // Mesa PanVK builds that talk to the Mali kernel driver (mali_kbase) load too (this was Lemon
    // Lite's alone). adrenotools' custom-driver path only swaps the vulkan.* HAL the system loader
    // opens, so it isn't tied to Adreno; its KGSL helpers (turbo, GPU mappings) stay Adreno-only.
    if (CheckMaliPresent()) {
        return true;
    }
    return CheckKgslPresent();
}

jboolean JNICALL Java_dev_lemon_lemon_1emu_utils_GpuDriverHelper_supportsCustomDriverLoading(
    JNIEnv* env, jobject instance) {
#ifdef ARCHITECTURE_arm64
    // If the KGSL device exists custom drivers can be loaded using adrenotools
    return SupportsCustomDriver();
#else
    return false;
#endif
}

jboolean JNICALL Java_dev_lemon_lemon_1emu_utils_GpuDriverHelper_hasKgslDevice(JNIEnv* env,
                                                                                jobject instance) {
#ifdef ARCHITECTURE_arm64
    return CheckKgslPresent();
#else
    return false;
#endif
}

} // extern "C"

// ProbeSystemDriver() returns a non-trivial C++ type, which can't have C linkage - closed the
// surrounding extern "C" block above and reopen it below just for this group, same as the
// InitFFmpegOnLoad() split further up in this file.
#ifdef ARCHITECTURE_arm64
namespace {
struct SystemDriverProbe {
    std::string driver_name;
    std::string driver_version;
    std::string model_name;
};

// Reads GPU/driver identification strings for the driver manager UI. getSystemDriverInfo() and
// getGpuModel() used to each build a full renderer-grade Vulkan Device (vkCreateDevice, the same
// extension/feature suitability check and driver-workaround detection the real renderer runs,
// plus an EmuWindow_Android/ANativeWindow/VkSurfaceKHR nobody needed) just to read three strings
// that vkGetPhysicalDeviceProperties2 already exposes on the physical device alone, with no
// logical device required. On old Adreno/KGSL devices that churn (two full probes back-to-back,
// then a real driver switch via installCustomDriver()) stacked into several dlopen/dlclose
// cycles of the GPU driver in a few seconds - confirmed by a real device log to be where the app
// died. This probes the physical device only: no surface, no logical device, no suitability
// pass.
SystemDriverProbe QuerySystemDriver(const std::string& hook_lib_dir) {
    const char* file_redirect_dir_{};
    int featureFlags{};
    auto handle = adrenotools_open_libvulkan(RTLD_NOW, featureFlags, nullptr, hook_lib_dir.c_str(),
                                             nullptr, nullptr, file_redirect_dir_, nullptr);
    Common::DynamicLibrary driver_library(handle);

    Vulkan::vk::InstanceDispatch dld;
    Vulkan::vk::Instance vk_instance = Vulkan::CreateInstance(
        driver_library, dld, VK_API_VERSION_1_1, Core::Frontend::WindowSystemType::Headless);

    const std::vector<VkPhysicalDevice> devices = vk_instance.EnumeratePhysicalDevices();
    const u32 device_index = Settings::values.vulkan_device.GetValue();
    if (device_index >= static_cast<u32>(devices.size())) {
        throw std::runtime_error("Invalid Vulkan device index");
    }
    const Vulkan::vk::PhysicalDevice physical_device(devices[device_index], dld);

    VkPhysicalDeviceDriverProperties driver_props{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
        .pNext = nullptr,
    };
    VkPhysicalDeviceProperties2 properties2{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &driver_props,
    };
    physical_device.GetProperties2(properties2);

    const u32 driver_version = properties2.properties.driverVersion;
    return SystemDriverProbe{
        .driver_name = driver_props.driverName,
        .driver_version = fmt::format("{}.{}.{}", VK_API_VERSION_MAJOR(driver_version),
                                      VK_API_VERSION_MINOR(driver_version),
                                      VK_API_VERSION_PATCH(driver_version)),
        .model_name = properties2.properties.deviceName,
    };
}

// Trimming the probe down to the physical device still left one full dlopen/dlclose of the
// system driver per call, and the driver manager calls both getSystemDriverInfo() and
// getGpuModel() - so the load/unload churn blamed above was reduced, not removed. The system
// driver can't change for the life of the process: probe it once. If the probe throws, the
// static isn't initialized and the next call retries.
SystemDriverProbe ProbeSystemDriver(const std::string& hook_lib_dir) {
    static const SystemDriverProbe probe = QuerySystemDriver(hook_lib_dir);
    return probe;
}
} // namespace
#endif

extern "C" {

jobjectArray Java_dev_lemon_lemon_1emu_utils_GpuDriverHelper_getSystemDriverInfo(
    JNIEnv* env, jobject j_obj, jobject j_surf, jstring j_hook_lib_dir) {
#ifdef ARCHITECTURE_arm64
    try {
        const auto probe = ProbeSystemDriver(Common::Android::GetJString(env, j_hook_lib_dir));
        jobjectArray j_driver_info = env->NewObjectArray(
            2, Common::Android::GetStringClass(),
            Common::Android::ToJString(env, probe.driver_version));
        env->SetObjectArrayElement(j_driver_info, 1,
                                   Common::Android::ToJString(env, probe.driver_name));
        return j_driver_info;
    } catch (const std::exception& exception) {
        LOG_ERROR(Frontend, "getSystemDriverInfo: failed to probe system driver: {}",
                  exception.what());
        jobjectArray j_driver_info = env->NewObjectArray(
            2, Common::Android::GetStringClass(), Common::Android::ToJString(env, "N/A"));
        env->SetObjectArrayElement(j_driver_info, 1, Common::Android::ToJString(env, "N/A"));
        return j_driver_info;
    }
#else
    jobjectArray j_driver_info = env->NewObjectArray(
        2, Common::Android::GetStringClass(), Common::Android::ToJString(env, "1.1.0"));
    env->SetObjectArrayElement(j_driver_info, 1, Common::Android::ToJString(env, "generic"));
    return j_driver_info;
#endif
}

jstring Java_dev_lemon_lemon_1emu_utils_GpuDriverHelper_getGpuModel(JNIEnv *env, jobject j_obj, jobject j_surf, jstring j_hook_lib_dir) {
#ifdef ARCHITECTURE_arm64
    // Same reasoning as getSystemDriverInfo() above - see ProbeSystemDriver().
    try {
        const auto probe = ProbeSystemDriver(Common::Android::GetJString(env, j_hook_lib_dir));
        return Common::Android::ToJString(env, probe.model_name);
    } catch (const std::exception& exception) {
        LOG_ERROR(Frontend, "getGpuModel: failed to probe system driver: {}", exception.what());
        return Common::Android::ToJString(env, "Unknown");
    }
#else
    return Common::Android::ToJString(env, "no-info");
#endif
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_reloadKeys(JNIEnv* env, jclass clazz) {
    Core::Crypto::KeyManager::Instance().ReloadKeys();
    return static_cast<jboolean>(Core::Crypto::KeyManager::Instance().AreKeysLoaded());
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_unpauseEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().UnPauseEmulation();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_pauseEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().PauseEmulation();
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_quickSaveState(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(EmulationSession::GetInstance().QuickSaveState());
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_quickLoadState(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(EmulationSession::GetInstance().QuickLoadState());
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_quickLoadSlot(JNIEnv* env, jclass clazz, jlong id) {
    return static_cast<jint>(EmulationSession::GetInstance().QuickLoadState(static_cast<u64>(id)));
}

jlongArray Java_dev_lemon_lemon_1emu_NativeLibrary_getQuickSaveSlots(JNIEnv* env, jclass clazz) {
    // Three numbers a slot, oldest slot first: id, when it was made (Unix ms), loadable (1 or 0).
    std::vector<jlong> flat;
    for (const auto& slot : EmulationSession::GetInstance().QuickSaveSlots()) {
        flat.push_back(static_cast<jlong>(slot.id));
        flat.push_back(static_cast<jlong>(slot.saved_at_ms));
        flat.push_back(slot.loadable ? 1 : 0);
    }
    jlongArray out = env->NewLongArray(static_cast<jsize>(flat.size()));
    if (out != nullptr) {
        env->SetLongArrayRegion(out, 0, static_cast<jsize>(flat.size()), flat.data());
    }
    return out;
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_quickSaveThumbnailPath(JNIEnv* env, jclass clazz,
                                                                       jlong id) {
    return Common::Android::ToJString(
        env, EmulationSession::QuickSaveThumbnailPath(static_cast<u64>(id)));
}

jbyteArray Java_dev_lemon_lemon_1emu_NativeLibrary_takeQuickSaveThumbnail(JNIEnv* env,
                                                                          jclass clazz) {
    const auto picture = EmulationSession::GetInstance().TakeQuickSaveThumbnail();
    jbyteArray out = env->NewByteArray(static_cast<jsize>(picture.size()));
    if (out != nullptr && !picture.empty()) {
        env->SetByteArrayRegion(out, 0, static_cast<jsize>(picture.size()),
                                reinterpret_cast<const jbyte*>(picture.data()));
    }
    return out;
}

} // extern "C"

namespace {
// These have real C++ linkage (std::vector return types), so they can't live inside the
// surrounding extern "C" block - it's closed above and reopened below just for this group.
std::vector<u8> JByteArrayToBytes(JNIEnv* env, jbyteArray array) {
    std::vector<u8> bytes;
    if (array == nullptr) {
        return bytes;
    }
    const jsize length = env->GetArrayLength(array);
    bytes.resize(static_cast<std::size_t>(length));
    if (length > 0) {
        env->GetByteArrayRegion(array, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
    }
    return bytes;
}

// Matches are marshalled to/from Kotlin as a single interleaved long[]: [addr0, value0,
// addr1, value1, ...]. A custom object type would be cleaner, but this keeps the JNI surface
// to plain arrays like the rest of this file, at the cost of the caller having to decode
// pairs - see CheatOverlay.kt's decodeMatches()/encodeMatches().
jlongArray MatchVectorToJLongArray(JNIEnv* env, const std::vector<Core::MemorySearch::Match>& matches) {
    std::vector<jlong> interleaved(matches.size() * 2);
    for (size_t i = 0; i < matches.size(); i++) {
        interleaved[i * 2] = static_cast<jlong>(matches[i].address);
        interleaved[i * 2 + 1] = static_cast<jlong>(matches[i].value);
    }

    jlongArray array = env->NewLongArray(static_cast<jsize>(interleaved.size()));
    if (array != nullptr && !interleaved.empty()) {
        env->SetLongArrayRegion(array, 0, static_cast<jsize>(interleaved.size()),
                                interleaved.data());
    }
    return array;
}

std::vector<Core::MemorySearch::Match> JLongArrayToMatchVector(JNIEnv* env, jlongArray array) {
    std::vector<Core::MemorySearch::Match> matches;
    if (array == nullptr) {
        return matches;
    }

    const jsize length = env->GetArrayLength(array);
    if (length <= 0 || length % 2 != 0) {
        return matches;
    }

    std::vector<jlong> interleaved(static_cast<std::size_t>(length));
    env->GetLongArrayRegion(array, 0, length, interleaved.data());

    matches.reserve(static_cast<std::size_t>(length) / 2);
    for (jsize i = 0; i < length; i += 2) {
        matches.push_back({.address = static_cast<u64>(interleaved[i]),
                           .value = static_cast<s32>(interleaved[i + 1])});
    }
    return matches;
}
} // namespace

extern "C" {

// jvalueType: 0 = 32-bit integer, 1 = 32-bit float (jneedleValue then carries the float's bits
// and jtolerance is how far a stored float may be from it and still match).
jlongArray Java_dev_lemon_lemon_1emu_NativeLibrary_cheatSearch(JNIEnv* env, jclass clazz,
                                                              jint jneedleValue, jint jvalueType,
                                                              jfloat jtolerance) {
    const auto results = EmulationSession::GetInstance().CheatSearch(
        static_cast<s32>(jneedleValue), static_cast<Core::MemorySearch::ValueType>(jvalueType),
        static_cast<float>(jtolerance));
    return MatchVectorToJLongArray(env, results);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_cheatTakeSnapshot(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().CheatTakeSnapshot();
}

jlongArray Java_dev_lemon_lemon_1emu_NativeLibrary_cheatCompareSnapshot(JNIEnv* env, jclass clazz,
                                                                       jint jcomparison,
                                                                       jint jvalueType) {
    const auto comparison = static_cast<Core::MemorySearch::Comparison>(jcomparison);
    const auto results = EmulationSession::GetInstance().CheatCompareSnapshot(
        comparison, static_cast<Core::MemorySearch::ValueType>(jvalueType));
    return MatchVectorToJLongArray(env, results);
}

// jcomparison: -1 means an exact-value refine using jneedleValue, 0/1 map to
// Core::MemorySearch::Comparison (Increased/Decreased) and ignore jneedleValue.
jlongArray Java_dev_lemon_lemon_1emu_NativeLibrary_cheatRefine(JNIEnv* env, jclass clazz,
                                                              jlongArray jcandidates,
                                                              jint jcomparison,
                                                              jint jneedleValue, jint jvalueType,
                                                              jfloat jtolerance) {
    const auto candidates = JLongArrayToMatchVector(env, jcandidates);
    const std::optional<Core::MemorySearch::Comparison> comparison =
        jcomparison < 0 ? std::nullopt
                        : std::make_optional(static_cast<Core::MemorySearch::Comparison>(jcomparison));
    const auto results = EmulationSession::GetInstance().CheatRefine(
        candidates, comparison, static_cast<s32>(jneedleValue),
        static_cast<Core::MemorySearch::ValueType>(jvalueType), static_cast<float>(jtolerance));
    return MatchVectorToJLongArray(env, results);
}

jbyteArray Java_dev_lemon_lemon_1emu_NativeLibrary_cheatRead(JNIEnv* env, jclass clazz,
                                                            jlong jaddress, jint jlength) {
    if (jlength <= 0) {
        return env->NewByteArray(0);
    }

    std::vector<u8> buffer(static_cast<std::size_t>(jlength));
    if (!EmulationSession::GetInstance().CheatRead(static_cast<u64>(jaddress), buffer)) {
        return env->NewByteArray(0);
    }

    jbyteArray result = env->NewByteArray(static_cast<jsize>(buffer.size()));
    if (result != nullptr) {
        env->SetByteArrayRegion(result, 0, static_cast<jsize>(buffer.size()),
                                reinterpret_cast<const jbyte*>(buffer.data()));
    }
    return result;
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_cheatWrite(JNIEnv* env, jclass clazz,
                                                            jlong jaddress, jbyteArray jvalue) {
    const auto value = JByteArrayToBytes(env, jvalue);
    return static_cast<jboolean>(
        EmulationSession::GetInstance().CheatWrite(static_cast<u64>(jaddress), value));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_cheatSetFrozen(JNIEnv* env, jclass clazz,
                                                            jlong jaddress, jint jvalue) {
    EmulationSession::GetInstance().CheatSetFrozen(static_cast<u64>(jaddress),
                                                   static_cast<s32>(jvalue));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_cheatClearFrozen(JNIEnv* env, jclass clazz,
                                                              jlong jaddress) {
    EmulationSession::GetInstance().CheatClearFrozen(static_cast<u64>(jaddress));
}

jlongArray Java_dev_lemon_lemon_1emu_NativeLibrary_cheatGetFrozen(JNIEnv* env, jclass clazz) {
    const auto results = EmulationSession::GetInstance().CheatGetFrozen();
    return MatchVectorToJLongArray(env, results);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_stopEmulation(JNIEnv* env, jclass clazz) {
    EmulationSession::GetInstance().HaltEmulation();
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_returnToHomeMenu(JNIEnv* env, jclass clazz) {
    auto& session = EmulationSession::GetInstance();
    if (!session.IsRunning()) {
        return false;
    }
    return static_cast<jboolean>(session.System().GetAppletManager().ReturnToHomeMenu());
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_isRunning(JNIEnv* env, jclass clazz) {
    return static_cast<jboolean>(EmulationSession::GetInstance().IsRunning());
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_isPaused(JNIEnv* env, jclass clazz) {
    return static_cast<jboolean>(EmulationSession::GetInstance().IsPaused());
}

jbyteArray Java_dev_lemon_lemon_1emu_NativeLibrary_getAppletCaptureBuffer(JNIEnv* env, jclass clazz) {
    using namespace VideoCore::Capture;

    if (!EmulationSession::GetInstance().IsRunning()) {
        return env->NewByteArray(0);
    }

    const auto tiled = EmulationSession::GetInstance().System().GPU().GetAppletCaptureBuffer();
    if (tiled.size() < TiledSize) {
        return env->NewByteArray(0);
    }

    std::vector<u8> linear(LinearWidth * LinearHeight * BytesPerPixel);
    Tegra::Texture::UnswizzleTexture(linear, tiled, BytesPerPixel, LinearWidth, LinearHeight,
                                     LinearDepth, BlockHeight, BlockDepth);

    auto buffer = env->NewByteArray(static_cast<jsize>(linear.size()));
    if (!buffer) {
        return env->NewByteArray(0);
    }

    env->SetByteArrayRegion(buffer, 0, static_cast<jsize>(linear.size()),
                            reinterpret_cast<const jbyte*>(linear.data()));
    return buffer;
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_getAppletCaptureWidth(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(VideoCore::Capture::LinearWidth);
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_getAppletCaptureHeight(JNIEnv* env, jclass clazz) {
    return static_cast<jint>(VideoCore::Capture::LinearHeight);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_initializeSystem(JNIEnv* env, jclass clazz,
                                                            jboolean reload) {
    // Initialize the emulated system.
    if (!reload) {
        EmulationSession::GetInstance().System().Initialize();
    }
    EmulationSession::GetInstance().InitializeSystem(reload);
}

jdoubleArray Java_dev_lemon_lemon_1emu_NativeLibrary_getPerfStats(JNIEnv* env, jclass clazz) {
    jdoubleArray j_stats = env->NewDoubleArray(4);

    if (EmulationSession::GetInstance().IsRunning()) {
        jconst results = EmulationSession::GetInstance().PerfStats();

        // Converting the structure into an array makes it easier to pass it to the frontend
        double stats[4] = {results.system_fps, results.average_game_fps, results.frametime,
                           results.emulation_speed};

        env->SetDoubleArrayRegion(j_stats, 0, 4, stats);
    }

    return j_stats;
}

jdouble Java_dev_lemon_lemon_1emu_NativeLibrary_getPresentedFps(JNIEnv* env, jclass clazz) {
    // Frames handed to the display per second, generated ones included, measured over at least
    // half a second between calls.
    using Clock = std::chrono::steady_clock;
    static u64 last_count = 0;
    static Clock::time_point last_time{};
    static double rate = 0.0;
    const Clock::time_point now = Clock::now();
    const u64 count = VideoCore::FrameGen::presented_frames.load(std::memory_order_relaxed);
    const double elapsed = std::chrono::duration<double>(now - last_time).count();
    if (elapsed >= 0.5) {
        rate = last_time == Clock::time_point{}
                   ? 0.0
                   : static_cast<double>(count - last_count) / elapsed;
        last_count = count;
        last_time = now;
    }
    return rate;
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_getShadersBuilding(JNIEnv* env, jclass clazz) {
    jint j_shaders = 0;

    if (EmulationSession::GetInstance().IsRunning()) {
        j_shaders = EmulationSession::GetInstance().ShadersBuilding();
    }

    return j_shaders;
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getCpuBackend(JNIEnv* env, jclass clazz) {
    if (Settings::IsNceEnabled()) {
        return Common::Android::ToJString(env, "NCE");
    }

    return Common::Android::ToJString(env, "JIT");
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getGpuDriver(JNIEnv* env, jobject jobj) {
    return Common::Android::ToJString(
        env, EmulationSession::GetInstance().System().GPU().Renderer().GetDeviceVendor());
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getCpuSummary(JNIEnv* env, jobject /*jobj*/) {
    get_arm_cpu_name();
    constexpr const char* CPUINFO_PATH = "/proc/cpuinfo";

    auto trim = [](std::string& s) {
        const auto start = s.find_first_not_of(" \t\r\n");
        const auto end = s.find_last_not_of(" \t\r\n");
        s = (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
    };

    auto to_lower = [](std::string s) {
        for (auto& c : s) c = std::tolower(c);
        return s;
    };

    try {
        std::string result;
        std::pair<u32, std::string> pretty_cpus = get_pretty_cpus();
        u32 threads = pretty_cpus.first;
        std::string cpus = pretty_cpus.second;

        fmt::format_to(std::back_inserter(result), "CPUs: {}\n{} Threads",
                       cpus, threads);

        FILE* f = std::fopen(CPUINFO_PATH, "r");
        if (!f) return Common::Android::ToJString(env, result);

        char buf[4096];

        if (f) {
            std::set<std::string> feature_set;
            while (std::fgets(buf, sizeof(buf), f)) {
                std::string line(buf);
                if (line.find("Features") == 0 || line.find("features") == 0) {
                    auto pos = line.find(':');
                    if (pos != std::string::npos) {
                        std::string feat_line = line.substr(pos + 1);
                        trim(feat_line);

                        std::istringstream iss(feat_line);
                        std::string feature;
                        while (iss >> feature) {
                            feature_set.insert(to_lower(feature));
                        }
                    }
                }
            }
            std::fclose(f);

            bool has_neon = feature_set.count("neon") || feature_set.count("asimd");
            bool has_fp = feature_set.count("fp") || feature_set.count("vfp");
            bool has_sve = feature_set.count("sve");
            bool has_sve2 = feature_set.count("sve2");
            bool has_crypto = feature_set.count("aes") || feature_set.count("sha1") ||
                             feature_set.count("sha2") || feature_set.count("pmull");
            bool has_dotprod = feature_set.count("asimddp") || feature_set.count("dotprod");
            bool has_i8mm = feature_set.count("i8mm");
            bool has_bf16 = feature_set.count("bf16");
            bool has_fp16 = feature_set.count("fphp") || feature_set.count("asimdhp");
            bool has_atomics = feature_set.count("atomics") || feature_set.count("lse");
            bool has_lse2 = feature_set.count("uscat");
            bool has_rcpc = feature_set.count("lrcpc");
            bool has_rcpc2 = feature_set.count("ilrcpc");
            bool has_flagm = feature_set.count("flagm");
            bool has_flagm2 = feature_set.count("flagm2");

            std::string features;
            if (has_neon || has_fp) {
                features += "NEON";
                if (has_dotprod) features += "+DP";
                if (has_i8mm) features += "+I8MM";
                if (has_bf16) features += "+BF16";
                if (has_fp16) features += "+FP16";
            }

            if (has_sve) {
                if (!features.empty()) features += " | ";
                features += "SVE";
                if (has_sve2) features += "2";
            }

            if (has_crypto) {
                if (!features.empty()) features += " | ";
                features += "Crypto";
            }

            if (has_atomics) {
                if (!features.empty()) features += " | ";
                features += "LSE";
                if (has_lse2) features += "2";
            }

            if (has_rcpc) {
                if (!features.empty()) features += " | ";
                features += "RCpc";
                if (has_rcpc2) features += "2";
            }

            if (has_flagm) {
                if (!features.empty()) features += " | ";
                features += "FlagM";
                if (has_flagm2) features += "2";
            }

            if (!features.empty()) {
                result += "\nFeatures: " + features;
            }
        }

        fmt::format_to(std::back_inserter(result), "\nLLVM CPU: {}", fallback_cpu_detection());

        return Common::Android::ToJString(env, result);
    } catch (...) {
        return Common::Android::ToJString(env, "Unknown");
    }
}


namespace {
constexpr u32 VENDOR_QUALCOMM = 0x5143;
constexpr u32 VENDOR_ARM = 0x13B5;

VkPhysicalDeviceProperties QueryVulkanDeviceProperties() {
    Common::DynamicLibrary library;
    if (!library.Open("libvulkan.so")) {
        return {};
    }

    Vulkan::vk::InstanceDispatch dld;
    const auto instance = Vulkan::CreateInstance(library, dld, VK_API_VERSION_1_1);
    const auto physical_devices = instance.EnumeratePhysicalDevices();
    if (physical_devices.empty()) {
        return {};
    }

    const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);
    return physical_device.GetProperties();
}

// The system driver can't change for the life of the process, so query it once. Each query
// loads libvulkan (and the vendor driver behind it), creates and destroys an instance, then
// dlcloses it - and several callers fired back-to-back at every cold start (driver version, API
// version, GPU model), the same load/unload churn that was implicated in crashes on older
// Adreno/KGSL devices. Never throws: getGpuModel() had no try/catch, so a failing
// CreateInstance used to propagate across JNI and abort the app.
VkPhysicalDeviceProperties GetVulkanDeviceProperties() {
    static const VkPhysicalDeviceProperties properties = [] {
        try {
            return QueryVulkanDeviceProperties();
        } catch (const std::exception& e) {
            LOG_ERROR(Frontend, "Failed to query Vulkan device properties: {}", e.what());
            return VkPhysicalDeviceProperties{};
        }
    }();
    return properties;
}

bool QueryFrameGenerationSupport() {
    Common::DynamicLibrary library;
    if (!library.Open("libvulkan.so")) {
        return false;
    }

    Vulkan::vk::InstanceDispatch dld;
    const auto instance = Vulkan::CreateInstance(library, dld, VK_API_VERSION_1_1);
    const auto physical_devices = instance.EnumeratePhysicalDevices();
    if (physical_devices.empty()) {
        return false;
    }

    const Vulkan::vk::PhysicalDevice physical_device(physical_devices[0], dld);

    VkPhysicalDeviceShaderFloat16Int8Features float16_int8{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,
        .pNext = nullptr,
    };
    VkPhysicalDeviceVulkanMemoryModelFeatures memory_model{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES,
        .pNext = &float16_int8,
    };
    VkPhysicalDeviceFeatures2 features{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &memory_model,
    };
    physical_device.GetFeatures2(features);
    // Lossless Scaling's shaders.
    const bool lossless = memory_model.vulkanMemoryModel == VK_TRUE &&
                          float16_int8.shaderFloat16 == VK_TRUE;

    // Lemon FG sums with subgroup arithmetic in compute shaders (LemonFgChain::IsSupported).
    VkPhysicalDeviceSubgroupProperties subgroup{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES,
        .pNext = nullptr,
    };
    VkPhysicalDeviceProperties2 properties{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &subgroup,
    };
    physical_device.GetProperties2(properties);
    constexpr VkSubgroupFeatureFlags lemon_fg_operations =
        VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT;
    const bool lemon_fg = (subgroup.supportedOperations & lemon_fg_operations) ==
                              lemon_fg_operations &&
                          (subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0;

    return lossless || lemon_fg;
}

// Same once-per-process reasoning as GetVulkanDeviceProperties().
bool GetFrameGenerationSupport() {
    static const bool supported = [] {
        try {
            return QueryFrameGenerationSupport();
        } catch (const std::exception& e) {
            LOG_ERROR(Frontend, "Failed to query frame generation support: {}", e.what());
            return false;
        }
    }();
    return supported;
}
} // namespace

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getVulkanDriverVersion(JNIEnv* env, jobject jobj) {
    try {
        const auto props = GetVulkanDeviceProperties();
        if (props.deviceID == 0) {
            return Common::Android::ToJString(env, "N/A");
        }

        const u32 driver_version = props.driverVersion;
        const u32 vendor_id = props.vendorID;

        if (driver_version == 0) {
            return Common::Android::ToJString(env, "N/A");
        }

        std::string version_str;

        if (vendor_id == VENDOR_QUALCOMM) {
            const u32 major = (driver_version >> 24) << 2;
            const u32 minor = (driver_version >> 12) & 0xFFF;
            const u32 patch = driver_version & 0xFFF;
            version_str = fmt::format("{}.{}.{}", major, minor, patch);
        }
        else if (vendor_id == VENDOR_ARM) {
            u32 major = VK_API_VERSION_MAJOR(driver_version);
            u32 minor = VK_API_VERSION_MINOR(driver_version);
            u32 patch = VK_API_VERSION_PATCH(driver_version);

            // ARM custom encoding for newer drivers
            if (major > 10) {
                major = (driver_version >> 22) & 0x3FF;
                minor = (driver_version >> 12) & 0x3FF;
                patch = driver_version & 0xFFF;
            }
            version_str = fmt::format("{}.{}.{}", major, minor, patch);
        }
        // Standard Vulkan version encoding for other vendors
        else {
            const u32 major = VK_API_VERSION_MAJOR(driver_version);
            const u32 minor = VK_API_VERSION_MINOR(driver_version);
            const u32 patch = VK_API_VERSION_PATCH(driver_version);
            version_str = fmt::format("{}.{}.{}", major, minor, patch);
        }

        return Common::Android::ToJString(env, version_str);
    } catch (...) {
        return Common::Android::ToJString(env, "N/A");
    }
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getVulkanApiVersion(JNIEnv* env, jobject jobj) {
    try {
        const auto props = GetVulkanDeviceProperties();
        if (props.deviceID == 0) {
            return Common::Android::ToJString(env, "N/A");
        }

        const u32 api_version = props.apiVersion;
        const u32 major = VK_API_VERSION_MAJOR(api_version);
        const u32 minor = VK_API_VERSION_MINOR(api_version);
        const u32 patch = VK_API_VERSION_PATCH(api_version);
        const u32 variant = VK_API_VERSION_VARIANT(api_version);

        // Include variant if non-zero (rare on Android)
        const std::string version_str = variant > 0
            ? fmt::format("{}.{}.{}.{}", variant, major, minor, patch)
            : fmt::format("{}.{}.{}", major, minor, patch);

        return Common::Android::ToJString(env, version_str);
    } catch (...) {
        return Common::Android::ToJString(env, "N/A");
    }
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_supportsFrameGeneration(JNIEnv* env, jobject jobj) {
    try {
        return static_cast<jboolean>(GetFrameGenerationSupport());
    } catch (...) {
        return static_cast<jboolean>(false);
    }
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getGpuModel(JNIEnv* env, jobject jobj) {
    const auto props = GetVulkanDeviceProperties();
    if (props.deviceID == 0) {
        return Common::Android::ToJString(env, "Unknown");
    }

    return Common::Android::ToJString(env, props.deviceName);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_applySettings(JNIEnv* env, jobject jobj) {
    EmulationSession::GetInstance().System().ApplySettings();
    EmulationSession::GetInstance().System().HIDCore().ReloadInputDevices();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_logSettings(JNIEnv* env, jobject jobj) {
    Settings::LogSettings();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_refreshThreadPolicies(JNIEnv* env, jobject jobj) {
    Common::RefreshThreadPolicies();
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_GetDebugKnobAt(JNIEnv* env, jobject jobj, jint index) {
    return static_cast<jboolean>(Settings::GetDebugKnobAt(static_cast<u8>(index)));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setTurboSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    if (enabled) {
        Settings::values.use_speed_limit.SetValue(true);
        Settings::SetSpeedMode(Settings::SpeedMode::Turbo);
    } else {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setSlowSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    if (enabled) {
        Settings::values.use_speed_limit.SetValue(true);
        Settings::SetSpeedMode(Settings::SpeedMode::Slow);
    } else {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setStandardSpeedLimit(JNIEnv *env, jobject jobj, jboolean enabled) {
    Settings::values.use_speed_limit.SetValue(enabled);
    if (enabled) {
        Settings::SetSpeedMode(Settings::SpeedMode::Standard);
    }
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_isTurboMode(JNIEnv *env, jobject jobj) {
    return Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Turbo;
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_isSlowMode(JNIEnv *env, jobject jobj) {
    return Settings::values.current_speed_mode.GetValue() == Settings::SpeedMode::Slow;
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_run(JNIEnv* env, jobject jobj, jstring j_path,
                                               jint j_program_index,
                                               jboolean j_frontend_initiated) {
    const std::string path = Common::Android::GetJString(env, j_path);

    const Core::SystemResultStatus result{
        RunEmulation(path, j_program_index, j_frontend_initiated)};
    if (result != Core::SystemResultStatus::Success) {
        env->CallStaticVoidMethod(Common::Android::GetNativeLibraryClass(),
                                  Common::Android::GetExitEmulationActivity(),
                                  static_cast<int>(result));
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_logDeviceInfo(JNIEnv* env, jclass clazz) {
    LOG_INFO(Frontend, "Lemon Version: {}-{}", Common::g_scm_branch, Common::g_scm_desc);
    LOG_INFO(Frontend, "Host OS: Android API level {}", android_get_device_api_level());
    // 16 KiB pages (newer Android 15+ devices) change what host memory mappings may look like.
    LOG_INFO(Frontend, "Host page size: {} bytes", sysconf(_SC_PAGESIZE));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_submitInlineKeyboardText(JNIEnv* env, jclass clazz,
                                                                    jstring j_text) {
    const std::u16string input = Common::UTF8ToUTF16(Common::Android::GetJString(env, j_text));
    EmulationSession::GetInstance().SoftwareKeyboard()->SubmitInlineKeyboardText(input);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_submitInlineKeyboardInput(JNIEnv* env, jclass clazz,
                                                                     jint j_key_code) {
    EmulationSession::GetInstance().SoftwareKeyboard()->SubmitInlineKeyboardInput(j_key_code);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_initializeEmptyUserDirectory(JNIEnv* env,
                                                                        jobject instance) {
    const auto nand_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
    auto vfs_nand_dir = EmulationSession::GetInstance().System().GetFilesystem()->OpenDirectory(
        Common::FS::PathToUTF8String(nand_dir), FileSys::OpenMode::Read);

    const auto user_id = EmulationSession::GetInstance().System().GetProfileManager().GetUser(
        static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto user_save_data_path = FileSys::SaveDataFactory::GetFullPath(
        {}, vfs_nand_dir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account, 1,
        user_id->AsU128(), 0);

    const auto full_path = Common::FS::ConcatPathSafe(nand_dir, user_save_data_path);
    if (!Common::FS::CreateParentDirs(full_path)) {
        LOG_WARNING(Frontend, "Failed to create full path of the default user's save directory");
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerInit(JNIEnv* env, jobject obj) {
    // for some reason the full user directory isnt initialized in Android, so we need to create it
    const auto play_time_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::PlayTimeDir);
    if (!Common::FS::IsDir(play_time_dir) && !Common::FS::CreateDir(play_time_dir))
        LOG_WARNING(Frontend, "Failed to create play time directory");

    play_time_manager = std::make_unique<PlayTime::PlayTimeManager>();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setLemonNexSession(JNIEnv* env, jobject obj, jlong pid,
                                    jstring username, jstring token) {
    Common::LemonNex::SetSession({
        .pid = static_cast<u64>(pid),
        .username = Common::Android::GetJString(env, username),
        .token = Common::Android::GetJString(env, token),
    });
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_clearLemonNexSession(JNIEnv* env, jobject obj) {
    Common::LemonNex::ClearSession();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setLemonNexFriends(JNIEnv* env, jobject obj,
                                                                jlongArray pids,
                                                                jobjectArray nicknames,
                                                                jbooleanArray online,
                                                                jbooleanArray same_game,
                                                                jobjectArray presence_data) {
    const jsize count = env->GetArrayLength(pids);
    if (env->GetArrayLength(nicknames) != count || env->GetArrayLength(online) != count ||
        env->GetArrayLength(same_game) != count || env->GetArrayLength(presence_data) != count) {
        return;
    }
    std::vector<jlong> pid_values(count);
    std::vector<jboolean> online_values(count);
    std::vector<jboolean> same_game_values(count);
    env->GetLongArrayRegion(pids, 0, count, pid_values.data());
    env->GetBooleanArrayRegion(online, 0, count, online_values.data());
    env->GetBooleanArrayRegion(same_game, 0, count, same_game_values.data());
    std::vector<Common::LemonNex::Friend> friends;
    friends.reserve(count);
    for (jsize i = 0; i < count; ++i) {
        auto* nickname = static_cast<jstring>(env->GetObjectArrayElement(nicknames, i));
        Common::LemonNex::Friend entry{
            .pid = static_cast<u64>(pid_values[i]),
            .nickname = Common::Android::GetJString(env, nickname),
            .online = online_values[i] != JNI_FALSE,
            .same_game = same_game_values[i] != JNI_FALSE,
        };
        env->DeleteLocalRef(nickname);
        // A friend's presence data, when they publish some: anything but the exact size is dropped.
        auto* data = static_cast<jbyteArray>(env->GetObjectArrayElement(presence_data, i));
        if (data != nullptr && env->GetArrayLength(data) ==
                                   static_cast<jsize>(entry.presence_data.size())) {
            env->GetByteArrayRegion(data, 0, static_cast<jsize>(entry.presence_data.size()),
                                    reinterpret_cast<jbyte*>(entry.presence_data.data()));
        }
        if (data != nullptr) {
            env->DeleteLocalRef(data);
        }
        friends.push_back(std::move(entry));
    }
    Common::LemonNex::SetFriends(std::move(friends));
}

jlong Java_dev_lemon_lemon_1emu_NativeLibrary_getLemonNexPresenceCount(JNIEnv* env, jobject obj) {
    return static_cast<jlong>(Common::LemonNex::GetOwnPresenceData().first);
}

jbyteArray Java_dev_lemon_lemon_1emu_NativeLibrary_getLemonNexPresenceData(JNIEnv* env,
                                                                            jobject obj) {
    const auto data = Common::LemonNex::GetOwnPresenceData().second;
    jbyteArray out = env->NewByteArray(static_cast<jsize>(data.size()));
    env->SetByteArrayRegion(out, 0, static_cast<jsize>(data.size()),
                            reinterpret_cast<const jbyte*>(data.data()));
    return out;
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerStart(JNIEnv* env, jobject obj) {
    if (play_time_manager) {
        play_time_manager->SetProgramId(EmulationSession::GetInstance().System().GetApplicationProcessProgramID());
        play_time_manager->Start();
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerStop(JNIEnv* env, jobject obj) {
    if (play_time_manager)
        play_time_manager->Stop();
}

jlong Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerGetPlayTime(JNIEnv* env, jobject obj, jstring jprogramId) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        return play_time_manager->GetPlayTime(program_id);
    }
    return 0UL;
}

jlong Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerGetCurrentTitleId(JNIEnv* env,
                                                                             jobject obj) {
    return EmulationSession::GetInstance().System().GetApplicationProcessProgramID();
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerResetProgramPlayTime(JNIEnv* env, jobject obj,
                                                                jstring jprogramId) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        play_time_manager->ResetProgramPlayTime(program_id);
    }
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_playTimeManagerSetPlayTime(JNIEnv* env, jobject obj,
                                                                jstring jprogramId, jlong playTimeSeconds) {
    if (play_time_manager) {
        u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
        play_time_manager->SetPlayTime(program_id, u64(playTimeSeconds));
    }
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getAppletLaunchPath(JNIEnv* env, jclass clazz,
                                                                  jlong jid) {
    auto bis_system =
        EmulationSession::GetInstance().System().GetFileSystemController().GetSystemNANDContents();
    if (!bis_system) {
        return Common::Android::ToJString(env, "");
    }

    auto applet_nca =
        bis_system->GetEntry(static_cast<u64>(jid), FileSys::ContentRecordType::Program);
    if (!applet_nca) {
        return Common::Android::ToJString(env, "");
    }

    return Common::Android::ToJString(env, applet_nca->GetFullPath());
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setCurrentAppletId(JNIEnv* env, jclass clazz,
                                                              jint jappletId) {
    EmulationSession::GetInstance().SetAppletId(jappletId);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_setCabinetMode(JNIEnv* env, jclass clazz,
                                                          jint jcabinetMode) {
    EmulationSession::GetInstance().System().GetFrontendAppletHolder().SetCabinetMode(
        static_cast<Service::NFP::CabinetMode>(jcabinetMode));
}

bool isFirmwarePresent() {
    return FirmwareManager::CheckFirmwarePresence(EmulationSession::GetInstance().System());
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_isFirmwareAvailable(JNIEnv* env, jclass clazz) {
    return isFirmwarePresent();
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_firmwareNeedsNewerKeys(JNIEnv* env, jclass clazz) {
    return FirmwareManager::FirmwareNeedsNewerKeys(EmulationSession::GetInstance().System());
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_firmwareVersion(JNIEnv* env, jclass clazz) {
    const auto pair = FirmwareManager::GetFirmwareVersion(EmulationSession::GetInstance().System());
    const auto firmware_data = pair.first;
    const auto result = pair.second;

    if (result.IsError() || !isFirmwarePresent()) {
        return Common::Android::ToJString(env, "N/A");
    }

    const std::string display_version(firmware_data.display_version.data());
    const std::string display_title(firmware_data.display_title.data());

    LOG_INFO(Frontend, "Installed firmware: {}", display_title);

    return Common::Android::ToJString(env, display_version);
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_gameRequiresFirmware(JNIEnv* env, jclass clazz, jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);

    return FirmwareManager::GameRequiresFirmware(program_id);
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_installKeys(JNIEnv* env, jclass clazz, jstring jpath, jstring jext) {
    const auto path = Common::Android::GetJString(env, jpath);
    const auto ext = Common::Android::GetJString(env, jext);

    return static_cast<int>(FirmwareManager::InstallKeys(path, ext));
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getLosslessDllPath(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    const auto path = VideoCore::FrameGen::GetLosslessDllPath();
    return Common::Android::ToJString(env, Common::FS::PathToUTF8String(path));
#else
    return Common::Android::ToJString(env, "");
#endif
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_validateLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    return static_cast<jint>(VideoCore::FrameGen::GetInstalledLosslessStatus());
#else
    return static_cast<jint>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_prepareLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    return static_cast<jint>(VideoCore::FrameGen::BuildShaderCache());
#else
    return static_cast<jint>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_removeLosslessDll(JNIEnv* env, jclass clazz) {
#ifdef HAS_LSFG
    return static_cast<jboolean>(VideoCore::FrameGen::RemoveInstalledLosslessDll());
#else
    return static_cast<jboolean>(false);
#endif
}

jobjectArray Java_dev_lemon_lemon_1emu_NativeLibrary_getPatchesForFile(JNIEnv* env, jobject jobj,
                                                                     jstring jpath,
                                                                     jstring jprogramId) {
    const auto path = Common::Android::GetJString(env, jpath);
    const auto vFile =
        Core::GetGameFileFromPath(EmulationSession::GetInstance().System().GetFilesystem(), path);
    if (vFile == nullptr) {
        return nullptr;
    }

    auto& system = EmulationSession::GetInstance().System();
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    const FileSys::PatchManager pm{program_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    const auto loader = Loader::GetLoader(system, vFile);

    FileSys::VirtualFile update_raw;
    loader->ReadUpdateRaw(update_raw);

    auto patches = pm.GetPatches(update_raw);
    jobjectArray jpatchArray =
        env->NewObjectArray(patches.size(), Common::Android::GetPatchClass(), nullptr);
    int i = 0;
    for (const auto& patch : patches) {
        jobject jpatch = env->NewObject(
            Common::Android::GetPatchClass(), Common::Android::GetPatchConstructor(), patch.enabled,
            Common::Android::ToJString(env, patch.name),
            Common::Android::ToJString(env, patch.version), static_cast<jint>(patch.type),
            Common::Android::ToJString(env, std::to_string(patch.program_id)),
            Common::Android::ToJString(env, std::to_string(patch.title_id)),
            static_cast<jlong>(patch.numeric_version), static_cast<jint>(patch.source));
        env->SetObjectArrayElement(jpatchArray, i, jpatch);
        ++i;
    }
    return jpatchArray;
}

// ---- Lemon's cheat manager (Atmosphere cheats under the title's mod directory) ----

} // extern "C"

namespace {

// The build id the cheats of a game are keyed by: its main executable's, with the installed update
// applied (cheat codes only fit the build they were made for). Read from the game file, so it is
// known before the game has ever run.
std::optional<FileSys::PatchManager::BuildID> ReadMainBuildId(Core::System& system,
                                                              const std::string& path,
                                                              u64 program_id) {
    const auto file = Core::GetGameFileFromPath(system.GetFilesystem(), path);
    if (file == nullptr) {
        return std::nullopt;
    }
    const auto loader = Loader::GetLoader(system, file);
    if (loader == nullptr) {
        return std::nullopt;
    }

    FileSys::VirtualDir exefs;
    switch (loader->GetFileType()) {
    case Loader::FileType::NSP: {
        const FileSys::NSP nsp{file, program_id};
        exefs = nsp.GetExeFS();
        if (exefs == nullptr) {
            if (const auto nca = nsp.GetNCA(program_id, FileSys::ContentRecordType::Program)) {
                exefs = nca->GetExeFS();
            }
        }
        break;
    }
    case Loader::FileType::XCI: {
        const FileSys::XCI xci{file, program_id};
        if (const auto nca_file = xci.GetProgramNCAFile()) {
            exefs = FileSys::NCA{nca_file}.GetExeFS();
        }
        break;
    }
    case Loader::FileType::NCA:
        exefs = FileSys::NCA{file}.GetExeFS();
        break;
    case Loader::FileType::DeconstructedRomDirectory:
        exefs = file->GetContainingDirectory();
        break;
    default:
        return std::nullopt; // homebrew: no cheats keyed by build id
    }
    if (exefs == nullptr) {
        // As the NCA loader does: a program whose executable only the update holds.
        if (const auto update = system.GetContentProvider().GetEntry(
                FileSys::GetUpdateTitleID(program_id), FileSys::ContentRecordType::Program)) {
            exefs = update->GetExeFS();
        }
    }

    const FileSys::PatchManager pm{program_id, system.GetFileSystemController(),
                                   system.GetContentProvider()};
    exefs = pm.PatchExeFS(exefs);
    const auto main = exefs != nullptr ? exefs->GetFile("main") : nullptr;
    Loader::NSOHeader header{};
    if (main == nullptr || main->ReadObject(&header) != sizeof(header) ||
        header.magic != Common::MakeMagic('N', 'S', 'O', '0')) {
        return std::nullopt;
    }
    return header.build_id;
}

// Whether `program_id` is the game running now.
bool IsRunningGame(u64 program_id) {
    auto& session = EmulationSession::GetInstance();
    return session.IsRunning() &&
           session.System().GetApplicationProcessProgramID() == program_id;
}

// The 16 hex digits cheat files are named after, back into a build id.
FileSys::PatchManager::BuildID ParseBuildId(const std::string& hex) {
    FileSys::PatchManager::BuildID id{};
    const auto bytes = Common::HexStringToVector(hex.substr(0, 16), false);
    std::copy_n(bytes.begin(), (std::min)(bytes.size(), id.size()), id.begin());
    return id;
}

FileSys::PatchManager CheatPatchManager(u64 program_id) {
    auto& system = EmulationSession::GetInstance().System();
    return FileSys::PatchManager{program_id, system.GetFileSystemController(),
                                 system.GetContentProvider()};
}

} // namespace

extern "C" {

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getCheatBuildId(JNIEnv* env, jobject jobj,
                                                              jstring jpath, jstring jprogramId) {
    auto& system = EmulationSession::GetInstance().System();
    const u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
    std::optional<FileSys::PatchManager::BuildID> build_id;
    if (IsRunningGame(program_id)) {
        build_id = system.GetApplicationProcessBuildID();
    } else {
        build_id = ReadMainBuildId(system, Common::Android::GetJString(env, jpath), program_id);
    }
    if (!build_id) {
        return Common::Android::ToJString(env, "");
    }
    return Common::Android::ToJString(env, Common::HexToString(*build_id, true).substr(0, 16));
}

jobjectArray Java_dev_lemon_lemon_1emu_NativeLibrary_getCheats(JNIEnv* env, jobject jobj,
                                                             jstring jprogramId,
                                                             jstring jbuildId) {
    const u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
    const auto cheats = CheatPatchManager(program_id).ListCheats(
        ParseBuildId(Common::Android::GetJString(env, jbuildId)));
    // One string per cheat: folder, name, enabled, master, joined by \x1F.
    jobjectArray out = env->NewObjectArray(static_cast<jsize>(cheats.size()),
                                           Common::Android::GetStringClass(), nullptr);
    for (size_t i = 0; i < cheats.size(); i++) {
        const auto& cheat = cheats[i];
        const std::string row = fmt::format("{}\x1F{}\x1F{}\x1F{}", cheat.folder, cheat.name,
                                            cheat.enabled ? 1 : 0, cheat.master ? 1 : 0);
        env->SetObjectArrayElement(out, static_cast<jsize>(i),
                                   Common::Android::ToJString(env, row));
    }
    return out;
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_setCheatEnabled(JNIEnv* env, jobject jobj,
                                                           jstring jprogramId, jstring jbuildId,
                                                           jstring jfolder, jstring jname,
                                                           jboolean enabled) {
    const u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
    using Result = FileSys::PatchManager::CheatToggleResult;
    const Result result = CheatPatchManager(program_id).SetCheatEnabled(
        EmulationSession::GetInstance().System().GetFilesystem(),
        ParseBuildId(Common::Android::GetJString(env, jbuildId)),
        Common::Android::GetJString(env, jfolder), Common::Android::GetJString(env, jname),
        enabled);
    if (result == Result::Saved && IsRunningGame(program_id)) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
    // 0 saved, 1 failed, 2 too many on.
    return result == Result::Saved ? 0 : result == Result::TooMany ? 2 : 1;
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_reloadCheats(JNIEnv* env, jobject jobj,
                                                        jstring jprogramId) {
    if (IsRunningGame(EmulationSession::GetProgramId(env, jprogramId))) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_addCheats(JNIEnv* env, jobject jobj,
                                                     jstring jprogramId, jstring jbuildId,
                                                     jstring jtext, jstring jfolder) {
    const u64 program_id = EmulationSession::GetProgramId(env, jprogramId);
    const long count = CheatPatchManager(program_id).AddCheats(
        EmulationSession::GetInstance().System().GetFilesystem(),
        ParseBuildId(Common::Android::GetJString(env, jbuildId)),
        Common::Android::GetJString(env, jtext), Common::Android::GetJString(env, jfolder));
    if (count > 0 && IsRunningGame(program_id)) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
    return static_cast<jint>(count);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_removeUpdate(JNIEnv* env, jobject jobj,
                                                        jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveUpdate(EmulationSession::GetInstance().System().GetFileSystemController(),
                                 program_id);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_removeDLC(JNIEnv* env, jobject jobj,
                                                     jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveAllDLC(EmulationSession::GetInstance().System(), program_id);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_removeMod(JNIEnv* env, jobject jobj, jstring jprogramId,
                                                     jstring jname) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    ContentManager::RemoveMod(EmulationSession::GetInstance().System().GetFileSystemController(),
                              program_id, Common::Android::GetJString(env, jname));
}

jobjectArray Java_dev_lemon_lemon_1emu_NativeLibrary_verifyInstalledContents(JNIEnv* env,
                                                                           jobject jobj,
                                                                           jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJDouble(env, max),
                                                   Common::Android::ToJDouble(env, progress));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };

    auto& session = EmulationSession::GetInstance();
    std::vector<std::string> result = ContentManager::VerifyInstalledContents(
        session.System(), *session.GetContentProvider(), callback);
    jobjectArray jresult = env->NewObjectArray(result.size(), Common::Android::GetStringClass(),
                                               Common::Android::ToJString(env, ""));
    for (size_t i = 0; i < result.size(); ++i) {
        env->SetObjectArrayElement(jresult, i, Common::Android::ToJString(env, result[i]));
    }
    return jresult;
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_verifyGameContents(JNIEnv* env, jobject jobj,
                                                              jstring jpath, jobject jcallback) {
    auto jlambdaClass = env->GetObjectClass(jcallback);
    auto jlambdaInvokeMethod = env->GetMethodID(
        jlambdaClass, "invoke", "(Ljava/lang/Object;Ljava/lang/Object;)Ljava/lang/Object;");
    const auto callback = [env, jcallback, jlambdaInvokeMethod](size_t max, size_t progress) {
        auto jwasCancelled = env->CallObjectMethod(jcallback, jlambdaInvokeMethod,
                                                   Common::Android::ToJDouble(env, max),
                                                   Common::Android::ToJDouble(env, progress));
        return Common::Android::GetJBoolean(env, jwasCancelled);
    };
    auto& session = EmulationSession::GetInstance();
    return static_cast<jint>(ContentManager::VerifyGameContents(
        session.System(), Common::Android::GetJString(env, jpath), callback));
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getSavePath(JNIEnv* env, jobject jobj,
                                                          jstring jprogramId) {
    auto program_id = EmulationSession::GetProgramId(env, jprogramId);
    if (program_id == 0) {
        return Common::Android::ToJString(env, "");
    }

    auto& system = EmulationSession::GetInstance().System();

    Service::Account::ProfileManager manager;
    // TODO: Pass in a selected user once we get the relevant UI working
    const auto user_id = manager.GetUser(static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto saveDir = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
    auto vfsSaveDir = system.GetFilesystem()->OpenDirectory(Common::FS::PathToUTF8String(saveDir),
                                                            FileSys::OpenMode::Read);

    const auto user_save_data_path = FileSys::SaveDataFactory::GetFullPath(
        {}, vfsSaveDir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account, program_id,
        user_id->AsU128(), 0);
    return Common::Android::ToJString(env, user_save_data_path);
}

jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getDefaultProfileSaveDataRoot(JNIEnv* env,
                                                                            jobject jobj,
                                                                            jboolean jfuture) {
    Service::Account::ProfileManager manager;
    // TODO: Pass in a selected user once we get the relevant UI working
    const auto user_id = manager.GetUser(static_cast<std::size_t>(0));
    ASSERT(user_id);

    const auto user_save_data_root =
        FileSys::SaveDataFactory::GetUserGameSaveDataRoot(user_id->AsU128(), jfuture);
    return Common::Android::ToJString(env, user_save_data_root);
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_addFileToFilesystemProvider(JNIEnv* env, jobject jobj,
                                                                       jstring jpath) {
    EmulationSession::GetInstance().ConfigureFilesystemProvider(
        Common::Android::GetJString(env, jpath));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_addGameFolderFileToFilesystemProvider(
    JNIEnv* env, jobject jobj, jstring jpath) {
    EmulationSession::GetInstance().ConfigureFilesystemProviderFromGameFolder(
        Common::Android::GetJString(env, jpath));
}

void Java_dev_lemon_lemon_1emu_NativeLibrary_clearFilesystemProvider(JNIEnv* env, jobject jobj) {
    EmulationSession::GetInstance().GetContentProvider()->ClearAllEntries();
}

jboolean Java_dev_lemon_lemon_1emu_NativeLibrary_areKeysPresent(JNIEnv* env, jobject jobj) {
    auto& system = EmulationSession::GetInstance().System();
    // Only make sure the factories exist. The default (overwrite) destroys and recreates the
    // content providers the union points at, which crashes a game-list scan that is running at the
    // same moment (use after free in ContentProviderUnion::GetEntryRaw). Installing firmware or
    // keys already reloads the system through initializeSystem(true).
    system.GetFileSystemController().CreateFactories(*system.GetFilesystem(), false);
    return ContentManager::AreKeysPresent();
}

// "name<TAB>bytes done<TAB>bytes total" for the solid .nsz/.xcz content being decompressed right
// now, or null when none is. The game-list scan shows it so a long first-time wait is explained.
jstring Java_dev_lemon_lemon_1emu_NativeLibrary_getNczDecodeInfo(JNIEnv* env, jobject jobj) {
    const auto progress = Core::Crypto::GetNczDecodeProgress();
    if (!progress) {
        return nullptr;
    }
    return Common::Android::ToJString(env, progress->name + '\t' + std::to_string(progress->done) +
                                               '\t' + std::to_string(progress->total));
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_getVirtualAmiiboState(JNIEnv* env, jobject jobj) {
    if (!EmulationSession::GetInstance().IsRunning()) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::State::Disabled);
    }

    auto* virtual_amiibo =
        EmulationSession::GetInstance().GetInputSubsystem().GetVirtualAmiibo();
    if (virtual_amiibo == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::State::Disabled);
    }

    return static_cast<jint>(virtual_amiibo->GetCurrentState());
}

jint Java_dev_lemon_lemon_1emu_NativeLibrary_loadAmiibo(JNIEnv* env, jobject jobj,
                                                      jbyteArray jdata) {
    if (!EmulationSession::GetInstance().IsRunning() || jdata == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::WrongDeviceState);
    }

    auto* virtual_amiibo =
        EmulationSession::GetInstance().GetInputSubsystem().GetVirtualAmiibo();
    if (virtual_amiibo == nullptr) {
        return static_cast<jint>(InputCommon::VirtualAmiibo::Info::Unknown);
    }

    const jsize length = env->GetArrayLength(jdata);
    std::vector<u8> bytes(static_cast<std::size_t>(length));
    if (length > 0) {
        env->GetByteArrayRegion(jdata, 0, length,
                                reinterpret_cast<jbyte*>(bytes.data()));
    }

    const auto info =
        virtual_amiibo->LoadAmiibo(std::span<u8>(bytes.data(), bytes.size()));
    return static_cast<jint>(info);
}

extern "C" JNIEXPORT void JNICALL
Java_dev_lemon_lemon_1emu_NativeLibrary_initJvm(JNIEnv *env, jclass clazz) {
    JavaVM *vm;
    if (env->GetJavaVM(&vm) != JNI_OK)
        return;

    Common::Android::Initialize(vm, env);
}

JNIEXPORT void JNICALL
Java_dev_lemon_lemon_1emu_NativeLibrary_initMultiplayer(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    if (multiplayer) {
        return;
    }

    announce_multiplayer_session = std::make_shared<Core::AnnounceMultiplayerSession>();

    multiplayer = std::make_unique<AndroidMultiplayer>(s_instance.System(), announce_multiplayer_session);
    multiplayer->NetworkInit();
}

JNIEXPORT jobjectArray JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayGetPublicRooms(
        JNIEnv *env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayGetPublicRooms());
}

JNIEXPORT jint JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayCreateRoom(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring ipaddress, jint port,
        jstring username, jstring preferredGameName, jlong preferredGameId, jstring password,
        jstring room_name, jint max_players, jboolean isPublic) {
    return static_cast<jint>(
            multiplayer->NetPlayCreateRoom(Common::Android::GetJString(env, ipaddress), port,
                              Common::Android::GetJString(env, username), Common::Android::GetJString(env, preferredGameName),
                              preferredGameId,Common::Android::GetJString(env, password),
                              Common::Android::GetJString(env, room_name), max_players, isPublic));
}

JNIEXPORT jint JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayJoinRoom(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring ipaddress, jint port,
        jstring username, jstring password) {
    return static_cast<jint>(
            multiplayer->NetPlayJoinRoom(Common::Android::GetJString(env, ipaddress), port,
                            Common::Android::GetJString(env, username), Common::Android::GetJString(env, password)));
}

JNIEXPORT jobjectArray JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayRoomInfo(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayRoomInfo());
}

JNIEXPORT jboolean JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayIsJoined(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsJoined();
}

JNIEXPORT jboolean JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayIsHostedRoom(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsHostedRoom();
}

JNIEXPORT void JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlaySendMessage(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring msg) {
    multiplayer->NetPlaySendMessage(Common::Android::GetJString(env, msg));
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayKickUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayKickUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayLeaveRoom(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    multiplayer->NetPlayLeaveRoom();
}

JNIEXPORT jboolean JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayIsModerator(
        [[maybe_unused]] JNIEnv* env, [[maybe_unused]] jobject obj) {
    return multiplayer->NetPlayIsModerator();
}

JNIEXPORT jobjectArray JNICALL
Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayGetBanList(
        JNIEnv* env, [[maybe_unused]] jobject obj) {
    return Common::Android::ToJStringArray(env, multiplayer->NetPlayGetBanList());
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayBanUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayBanUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_network_NetPlayManager_netPlayUnbanUser(
        JNIEnv* env, [[maybe_unused]] jobject obj, jstring username) {
    multiplayer->NetPlayUnbanUser(Common::Android::GetJString(env, username));
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_updatePowerState(
        JNIEnv* env,
        jobject,
        jint percentage,
        jboolean isCharging,
        jboolean hasBattery) {

    g_battery_percentage.store(percentage, std::memory_order_relaxed);
    g_is_charging.store(isCharging, std::memory_order_relaxed);
    g_has_battery.store(hasBattery, std::memory_order_relaxed);
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_isUpdateCheckerEnabled(
        JNIEnv* env,
        jobject obj) {
#ifdef ENABLE_UPDATE_CHECKER
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
    }

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_isNightlyBuild(
    JNIEnv* env,
    jobject obj) {
#ifdef NIGHTLY_BUILD
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
}

#ifdef ENABLE_UPDATE_CHECKER


JNIEXPORT jobject JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_checkForUpdate(
        JNIEnv* env,
        jobject obj) {
    std::optional<Common::Net::Release> release = UpdateChecker::GetUpdate();
    if (!release) return nullptr;

    const std::string tag = release->tag;
    const std::string title = release->title;
    const std::string body = release->body;
    const std::string url = release->html_url;

    // Android *should* only ever define a single asset.
    // If not, something has gone wrong, but the Kotlin side can handle it.
    const auto assets = release->GetPlatformAssets();

    jclass updateResultClass = env->FindClass("dev/lemon/lemon_emu/NativeLibrary$UpdateResult");
    if (!updateResultClass) {
        LOG_ERROR(Frontend, "Could not find UpdateResult class");
        return nullptr;
    }

    jmethodID updateResultCtor = env->GetMethodID(updateResultClass, "<init>", "()V");

    if (!updateResultCtor) {
        LOG_ERROR(Frontend, "Could not find UpdateResult ctor");
        env->DeleteLocalRef(updateResultClass);
        return nullptr;
    }

    jmethodID setTag = env->GetMethodID(updateResultClass, "setTag", "(Ljava/lang/String;)V");
    jmethodID setTitle = env->GetMethodID(updateResultClass, "setTitle", "(Ljava/lang/String;)V");
    jmethodID setBody = env->GetMethodID(updateResultClass, "setBody", "(Ljava/lang/String;)V");
    jmethodID setUrl = env->GetMethodID(updateResultClass, "setUrl", "(Ljava/lang/String;)V");
    jmethodID addAsset = env->GetMethodID(updateResultClass, "addAsset", "(Ljava/lang/String;)V");

    jobject updateResult = env->NewObject(updateResultClass, updateResultCtor);

    LOG_DEBUG(Frontend, "Tag: {}", tag);
    LOG_DEBUG(Frontend, "Title: {}", title);
    LOG_DEBUG(Frontend, "Body: {}", body);
    LOG_DEBUG(Frontend, "Url: {}", url);

    const auto jtag = env->NewStringUTF(tag.c_str());
    const auto jtitle = env->NewStringUTF(title.c_str());
    const auto jbody = env->NewStringUTF(body.c_str());
    const auto jurl = env->NewStringUTF(url.c_str());

    env->CallVoidMethod(updateResult, setTag, jtag);
    env->CallVoidMethod(updateResult, setTitle, jtitle);
    env->CallVoidMethod(updateResult, setBody, jbody);
    env->CallVoidMethod(updateResult, setUrl, jurl);

    // TODO(crueter): Handling for multiple assets?
    // Maybe another data class x(
    for (const Common::Net::Asset &a : assets) {
        const auto jaurl = env->NewStringUTF(a.path.c_str());
        env->CallVoidMethod(updateResult, addAsset, jaurl);
        env->DeleteLocalRef(jaurl);
    }

    env->DeleteLocalRef(jtag);
    env->DeleteLocalRef(jtitle);
    env->DeleteLocalRef(jbody);
    env->DeleteLocalRef(jurl);

    env->DeleteLocalRef(updateResultClass);

    return updateResult;
}

#endif

JNIEXPORT jstring JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getBuildVersion(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    return env->NewStringUTF(Common::g_build_version);
}

JNIEXPORT jobjectArray JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getAllUsers(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();

    manager.ResetUserSaveFile();

    if (manager.GetUserCount() == 0) {
        manager.CreateNewUser(Common::UUID::MakeRandom(), "Lemon");
        manager.WriteUserSaveFile();
    }

    const auto& users = manager.GetAllUsers();

    jclass string_class = env->FindClass("java/lang/String");
    if (!string_class) {
        return env->NewObjectArray(0, env->FindClass("java/lang/Object"), nullptr);
    }

    jsize valid_count = 0;
    for (const auto& user : users) {
        if (user.IsValid()) {
            valid_count++;
        }
    }

    jobjectArray result = env->NewObjectArray(valid_count, string_class, nullptr);
    if (!result) {
        return env->NewObjectArray(0, string_class, nullptr);
    }

    // fill array sequentially with only valid users
    jsize array_index = 0;
    for (const auto& user : users) {
        if (user.IsValid()) {
            jstring uuid_str = env->NewStringUTF(user.FormattedString().c_str());
            if (uuid_str) {
                env->SetObjectArrayElement(result, array_index++, uuid_str);
            }
        }
    }

    return result;
}

JNIEXPORT jstring JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getUserUsername(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    Service::Account::ProfileBase profile{};
    if (!manager.GetProfileBase(uuid, profile)) {
        jstring result = env->NewStringUTF("");
        return result ? result : env->NewStringUTF("");
    }

    const auto text = Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(profile.username.data()), profile.username.size());
    jstring result = env->NewStringUTF(text.c_str());
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jlong JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getUserCount(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    return static_cast<jlong>(manager.GetUserCount());
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_canCreateUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    return manager.CanSystemRegisterUser();
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_createUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jusername) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto username = Common::Android::GetJString(env, jusername);
    const auto uuid = Common::UUID{uuid_string};

    const auto result = manager.CreateNewUser(uuid, username);
    if (result.IsSuccess()) {
        manager.WriteUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_updateUserUsername(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jusername) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto username = Common::Android::GetJString(env, jusername);
    const auto uuid = Common::UUID{uuid_string};

    Service::Account::ProfileBase profile{};
    if (!manager.GetProfileBase(uuid, profile)) {
        return false;
    }

    std::fill(profile.username.begin(), profile.username.end(), '\0');
    std::copy(username.begin(), username.end(), profile.username.begin());

    if (manager.SetProfileBase(uuid, profile)) {
        manager.WriteUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_removeUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto user_index = manager.GetUserIndex(uuid);
    if (!user_index) {
        return false;
    }

    if (Settings::values.current_user.GetValue() == static_cast<s32>(*user_index)) {
        Settings::values.current_user = 0;
    }

    if (manager.RemoveUser(uuid)) {
        manager.WriteUserSaveFile();
        manager.ResetUserSaveFile();
        return true;
    }
    return false;
}

JNIEXPORT jstring JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getCurrentUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto user_id = manager.GetUser(Settings::values.current_user.GetValue());
    if (!user_id) {
        jstring result = env->NewStringUTF("");
        return result ? result : env->NewStringUTF("");
    }
    jstring result = env->NewStringUTF(user_id->FormattedString().c_str());
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_setCurrentUser(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto index = manager.GetUserIndex(uuid);
    if (index) {
        Settings::values.current_user = static_cast<s32>(*index);
        return true;
    }
    return false;
}

JNIEXPORT jstring JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getUserImagePath(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid) {
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};

    const auto path = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
        fmt::format("system/save/8000000000000010/su/avators/{}.jpg", uuid.FormattedString());

    jstring result = Common::Android::ToJString(env, Common::FS::PathToUTF8String(path));
    return result ? result : env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_saveUserImage(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jstring juuid,
        jstring jimagePath) {
    const auto uuid_string = Common::Android::GetJString(env, juuid);
    const auto uuid = Common::UUID{uuid_string};
    const auto image_source = Common::Android::GetJString(env, jimagePath);

    const auto dest_path = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
        fmt::format("system/save/8000000000000010/su/avators/{}.jpg", uuid.FormattedString());

    const auto dest_dir = dest_path.parent_path();
    if (!Common::FS::CreateDirs(dest_dir)) {
        return false;
    }

    try {
        std::filesystem::copy_file(image_source, dest_path,
            std::filesystem::copy_options::overwrite_existing);
        return true;
    } catch (const std::filesystem::filesystem_error& e) {
        LOG_ERROR(Common_Filesystem, "Failed to copy image file: {}", e.what());
        return false;
    }
}

JNIEXPORT void JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_reloadProfiles(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    auto& manager = EmulationSession::GetInstance().System().GetProfileManager();
    manager.ResetUserSaveFile();

    // create a default user if non exist
    if (manager.GetUserCount() == 0) {
        manager.CreateNewUser(Common::UUID::MakeRandom(), "Lemon");
        manager.WriteUserSaveFile();
    }

    LOG_INFO(Service_ACC, "Profile manager reloaded, user count: {}", manager.GetUserCount());
}

//  for firmware avatar images
static std::vector<uint8_t> DecompressYaz0(const FileSys::VirtualFile& file) {
    if (!file) {
        return std::vector<uint8_t>();
    }

    uint32_t magic{};
    file->ReadObject(&magic, 0);
    if (magic != Common::MakeMagic('Y', 'a', 'z', '0')) {
        return std::vector<uint8_t>();
    }

    uint32_t decoded_length{};
    file->ReadObject(&decoded_length, 4);
    decoded_length = Common::swap32(decoded_length);

    std::size_t input_size = file->GetSize() - 16;
    std::vector<uint8_t> input(input_size);
    file->ReadBytes(input.data(), input_size, 16);

    uint32_t input_offset{};
    uint32_t output_offset{};
    std::vector<uint8_t> output(decoded_length);

    uint16_t mask{};
    uint8_t header{};

    while (output_offset < decoded_length) {
        if ((mask >>= 1) == 0) {
            if (input_offset >= input.size()) break;
            header = input[input_offset++];
            mask = 0x80;
        }

        if ((header & mask) != 0) {
            if (output_offset >= output.size() || input_offset >= input.size()) {
                break;
            }
            output[output_offset++] = input[input_offset++];
        } else {
            if (input_offset + 1 >= input.size()) break;
            uint8_t byte1 = input[input_offset++];
            uint8_t byte2 = input[input_offset++];

            uint32_t dist = ((byte1 & 0xF) << 8) | byte2;
            uint32_t position = output_offset - (dist + 1);

            uint32_t length = byte1 >> 4;
            if (length == 0) {
                if (input_offset >= input.size()) break;
                length = static_cast<uint32_t>(input[input_offset++]) + 0x12;
            } else {
                length += 2;
            }

            for (uint32_t i = 0; i < length && output_offset < decoded_length; ++i) {
                output[output_offset++] = output[position++];
            }
        }
    }

    return output;
}

static FileSys::VirtualDir GetFirmwareAvatarDirectory() {
    constexpr u64 AvatarImageDataId = 0x010000000000080AULL;

    auto* bis_system = EmulationSession::GetInstance().System().GetFileSystemController().GetSystemNANDContents();
    if (!bis_system) {
        return nullptr;
    }

    const auto nca = bis_system->GetEntry(AvatarImageDataId, FileSys::ContentRecordType::Data);
    if (!nca) {
        return nullptr;
    }

    const auto romfs = nca->GetRomFS();
    if (!romfs) {
        return nullptr;
    }

    const auto extracted = FileSys::ExtractRomFS(romfs);
    if (!extracted) {
        return nullptr;
    }

    return extracted->GetSubdirectory("chara");
}

JNIEXPORT jint JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getFirmwareAvatarCount(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    const auto chara_dir = GetFirmwareAvatarDirectory();
    if (!chara_dir) {
        return 0;
    }

    int count = 0;
    for (const auto& item : chara_dir->GetFiles()) {
        if (item->GetExtension() == "szs") {
            count++;
        }
    }
    return count;
}

JNIEXPORT jbyteArray JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getFirmwareAvatarImage(
        JNIEnv* env,
        [[maybe_unused]] jobject obj,
        jint index) {
    const auto chara_dir = GetFirmwareAvatarDirectory();
    if (!chara_dir) {
        return nullptr;
    }

    int current_index = 0;
    for (const auto& item : chara_dir->GetFiles()) {
        if (item->GetExtension() != "szs") {
            continue;
        }

        if (current_index == index) {
            auto image_data = DecompressYaz0(item);
            if (image_data.empty()) {
                return nullptr;
            }

            jbyteArray result = env->NewByteArray(image_data.size());
            if (result) {
                env->SetByteArrayRegion(result, 0, image_data.size(),
                    reinterpret_cast<const jbyte*>(image_data.data()));
            }
            return result;
        }
        current_index++;
    }

    return nullptr;
}

JNIEXPORT jbyteArray JNICALL Java_dev_lemon_lemon_1emu_NativeLibrary_getDefaultAccountBackupJpeg(
        JNIEnv* env,
        [[maybe_unused]] jobject obj) {
    jbyteArray result = env->NewByteArray(Core::Constants::ACCOUNT_BACKUP_JPEG.size());
    if (result) {
        env->SetByteArrayRegion(result, 0, Core::Constants::ACCOUNT_BACKUP_JPEG.size(),
            reinterpret_cast<const jbyte*>(Core::Constants::ACCOUNT_BACKUP_JPEG.data()));
    }
    return result;
}

} // extern "C"
