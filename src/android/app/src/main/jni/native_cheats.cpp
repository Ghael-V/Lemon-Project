// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Lemon-only emulator entry points that lived as direct JNI in the single-process
// build: cheat search / cheat file management, Nextendo Network session, and the
// Lossless Scaling / frame generation helpers. They are reached from Kotlin
// through the multiprocess protobuf IPC (suyu_ipc.proto, NativeLibrary_cheat*,
// NativeLibrary_*Nextendo*, NativeLibrary_*Lossless*).

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "binder.h"
#include "native.h"

#include "common/dynamic_library.h"
#include "common/fs/path_util.h"
#include "common/hex_util.h"
#include "common/logging.h"
#include "common/nextendo_session.h"
#include "core/core.h"
#include "core/file_sys/card_image.h"
#include "core/file_sys/content_archive.h"
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/submission_package.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/loader.h"
#include "core/loader/nso.h"
#include "core/memory_search.h"
#include "video_core/frame_gen/lossless_dll.h"
#include "video_core/vulkan_common/vulkan_instance.h"

namespace {

// Same once-per-process reasoning as GetVulkanDeviceProperties(): the GPU driver
// cannot change for the life of the process.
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
    return session.IsRunning() && session.System().GetApplicationProcessProgramID() == program_id;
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

// Matches are marshalled as one interleaved long[]: [addr0, value0, addr1, value1, ...], the same
// shape the JNI-bound Kotlin in CheatOverlay.kt encodes and decodes.
std::vector<int64_t> MatchesToFlat(const std::vector<Core::MemorySearch::Match>& matches) {
    std::vector<int64_t> flat(matches.size() * 2);
    for (size_t i = 0; i < matches.size(); i++) {
        flat[i * 2] = static_cast<int64_t>(matches[i].address);
        flat[i * 2 + 1] = static_cast<int64_t>(matches[i].value);
    }
    return flat;
}

std::vector<Core::MemorySearch::Match> FlatToMatches(const std::vector<int64_t>& flat) {
    std::vector<Core::MemorySearch::Match> matches;
    matches.reserve(flat.size() / 2);
    for (size_t i = 0; i + 1 < flat.size(); i += 2) {
        matches.push_back({static_cast<u64>(flat[i]), static_cast<s32>(flat[i + 1])});
    }
    return matches;
}

} // Anonymous namespace

// jvalueType: 0 = 32-bit integer, 1 = 32-bit float (needleValue then carries the float's bits and
// tolerance is how far a stored float may be from it and still match).
void Binder::NativeLibrary_cheatSearch(int32_t needleValue, int32_t valueType, float tolerance,
                                       std::vector<int64_t>* ret) {
    *ret = MatchesToFlat(EmulationSession::GetInstance().CheatSearch(
        static_cast<s32>(needleValue), static_cast<Core::MemorySearch::ValueType>(valueType),
        tolerance));
    return;
}

void Binder::NativeLibrary_cheatTakeSnapshot() {
    EmulationSession::GetInstance().CheatTakeSnapshot();
    return;
}

void Binder::NativeLibrary_cheatCompareSnapshot(int32_t comparison, int32_t valueType,
                                                std::vector<int64_t>* ret) {
    *ret = MatchesToFlat(EmulationSession::GetInstance().CheatCompareSnapshot(
        static_cast<Core::MemorySearch::Comparison>(comparison),
        static_cast<Core::MemorySearch::ValueType>(valueType)));
    return;
}

// comparison: -1 means an exact-value refine using needleValue, otherwise 0/1 (Increased /
// Decreased) compare each candidate against its own snapshotted value and ignore needleValue.
void Binder::NativeLibrary_cheatRefine(const std::vector<int64_t>& candidates, int32_t comparison,
                                       int32_t needleValue, int32_t valueType, float tolerance,
                                       std::vector<int64_t>* ret) {
    const std::optional<Core::MemorySearch::Comparison> cmp =
        comparison < 0
            ? std::nullopt
            : std::make_optional(static_cast<Core::MemorySearch::Comparison>(comparison));
    *ret = MatchesToFlat(EmulationSession::GetInstance().CheatRefine(
        FlatToMatches(candidates), cmp, static_cast<s32>(needleValue),
        static_cast<Core::MemorySearch::ValueType>(valueType), tolerance));
    return;
}

void Binder::NativeLibrary_cheatRead(int64_t address, int32_t length,
                                     std::vector<uint8_t>* ret) {
    if (length <= 0) {
        return;
    }
    std::vector<u8> buffer(static_cast<std::size_t>(length));
    if (!EmulationSession::GetInstance().CheatRead(static_cast<u64>(address), buffer)) {
        return;
    }
    ret->assign(buffer.begin(), buffer.end());
    return;
}

void Binder::NativeLibrary_cheatWrite(int64_t address, const std::vector<uint8_t>& value,
                                      bool* ret) {
    *ret = EmulationSession::GetInstance().CheatWrite(static_cast<u64>(address), value);
    return;
}

void Binder::NativeLibrary_cheatSetFrozen(int64_t address, int32_t value) {
    EmulationSession::GetInstance().CheatSetFrozen(static_cast<u64>(address),
                                                   static_cast<s32>(value));
    return;
}

void Binder::NativeLibrary_cheatClearFrozen(int64_t address) {
    EmulationSession::GetInstance().CheatClearFrozen(static_cast<u64>(address));
    return;
}

void Binder::NativeLibrary_cheatGetFrozen(std::vector<int64_t>* ret) {
    *ret = MatchesToFlat(EmulationSession::GetInstance().CheatGetFrozen());
    return;
}

void Binder::NativeLibrary_getCheatBuildId(const std::string& path,
                                           const std::string& programId, std::string* ret) {
    auto& system = EmulationSession::GetInstance().System();
    const u64 program_id = EmulationSession::GetProgramId(programId);
    std::optional<FileSys::PatchManager::BuildID> build_id;
    if (IsRunningGame(program_id)) {
        build_id = system.GetApplicationProcessBuildID();
    } else {
        build_id = ReadMainBuildId(system, path, program_id);
    }
    if (!build_id) {
        return;
    }
    *ret = Common::HexToString(*build_id, true).substr(0, 16);
    return;
}

void Binder::NativeLibrary_getCheats(const std::string& programId, const std::string& buildId,
                                     std::vector<std::string>* ret) {
    const u64 program_id = EmulationSession::GetProgramId(programId);
    const auto cheats =
        CheatPatchManager(program_id).ListCheats(ParseBuildId(buildId));
    // One string per cheat: folder, name, enabled, master, joined by \x1F.
    for (const auto& cheat : cheats) {
        ret->push_back(fmt::format("{}\x1F{}\x1F{}\x1F{}", cheat.folder, cheat.name,
                                   cheat.enabled ? 1 : 0, cheat.master ? 1 : 0));
    }
    return;
}

void Binder::NativeLibrary_setCheatEnabled(const std::string& programId,
                                           const std::string& buildId, const std::string& folder,
                                           const std::string& name, bool enabled, int32_t* ret) {
    const u64 program_id = EmulationSession::GetProgramId(programId);
    using Result = FileSys::PatchManager::CheatToggleResult;
    const Result result = CheatPatchManager(program_id).SetCheatEnabled(
        EmulationSession::GetInstance().System().GetFilesystem(), ParseBuildId(buildId), folder,
        name, enabled);
    if (result == Result::Saved && IsRunningGame(program_id)) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
    // 0 saved, 1 failed, 2 too many on.
    *ret = result == Result::Saved ? 0 : result == Result::TooMany ? 2 : 1;
    return;
}

void Binder::NativeLibrary_reloadCheats(const std::string& programId) {
    if (IsRunningGame(EmulationSession::GetProgramId(programId))) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
    return;
}

void Binder::NativeLibrary_addCheats(const std::string& programId, const std::string& buildId,
                                     const std::string& text, const std::string& folder,
                                     int32_t* ret) {
    const u64 program_id = EmulationSession::GetProgramId(programId);
    const long count = CheatPatchManager(program_id).AddCheats(
        EmulationSession::GetInstance().System().GetFilesystem(), ParseBuildId(buildId), text,
        folder);
    if (count > 0 && IsRunningGame(program_id)) {
        EmulationSession::GetInstance().System().ReloadCheats();
    }
    *ret = static_cast<int32_t>(count);
    return;
}

void Binder::NativeLibrary_setNextendoSession(int64_t pid, const std::string& username,
                                              const std::string& nexToken) {
    Common::Nextendo::SetSession({
        .pid = static_cast<u64>(pid),
        .username = username,
        .nex_token = nexToken,
    });
    return;
}

void Binder::NativeLibrary_clearNextendoSession() {
    Common::Nextendo::ClearSession();
    return;
}

void Binder::NativeLibrary_supportsFrameGeneration(bool* ret) {
    *ret = GetFrameGenerationSupport();
    return;
}

void Binder::NativeLibrary_getLosslessDllPath(std::string* ret) {
#ifdef HAS_LSFG
    *ret = Common::FS::PathToUTF8String(VideoCore::FrameGen::GetLosslessDllPath());
#endif
    return;
}

void Binder::NativeLibrary_validateLosslessDll(int32_t* ret) {
#ifdef HAS_LSFG
    *ret = static_cast<int32_t>(VideoCore::FrameGen::GetInstalledLosslessStatus());
#else
    *ret = static_cast<int32_t>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
    return;
}

void Binder::NativeLibrary_prepareLosslessDll(int32_t* ret) {
#ifdef HAS_LSFG
    *ret = static_cast<int32_t>(VideoCore::FrameGen::BuildShaderCache());
#else
    *ret = static_cast<int32_t>(VideoCore::FrameGen::LosslessStatus::NotInstalled);
#endif
    return;
}

void Binder::NativeLibrary_removeLosslessDll(bool* ret) {
#ifdef HAS_LSFG
    *ret = VideoCore::FrameGen::RemoveInstalledLosslessDll();
#else
    *ret = false;
#endif
    return;
}
