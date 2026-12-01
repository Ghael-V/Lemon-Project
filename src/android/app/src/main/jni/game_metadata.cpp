// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <mutex>

#include "binder.h"
#include "core/core.h"
#include "core/file_sys/fs_filesystem.h"
#include "core/file_sys/patch_manager.h"
#include "core/loader/loader.h"
#include "core/loader/nro.h"
#include "native.h"

struct RomMetadata {
    std::string title;
    u64 programId;
    std::string developer;
    std::string version;
    std::vector<u8> icon;
    bool isHomebrew;
};
// Read and written from whichever thread asks (game-list scan, icon loads, properties screens),
// and cleared by resetMetadata() - possibly while another thread is mid-lookup.
static std::mutex m_rom_metadata_mutex;
static ::Common::unordered_map<std::string, RomMetadata> m_rom_metadata_cache;

static RomMetadata CacheRomMetadata(const std::string& path) {
    auto& instance = EmulationSession::GetInstance();
    const auto file = Core::GetGameFileFromPath(instance.System().GetFilesystem(), path);
    if (auto loader = Loader::GetLoader(instance.System(), file, 0, 0); loader) {
        RomMetadata entry;
        loader->ReadTitle(entry.title);
        loader->ReadProgramId(entry.programId);
        loader->ReadIcon(entry.icon);

        const FileSys::PatchManager pm{
            entry.programId,
            instance.System().GetFileSystemController(),
            instance.System().GetContentProvider()
        };
        const auto control = pm.GetControlMetadata();

        if (control.first != nullptr) {
            entry.developer = control.first->GetDeveloperName();
            entry.version = control.first->GetVersionString();
        } else {
            FileSys::NACP nacp{};
            entry.developer = loader->ReadControlData(nacp) == Loader::ResultStatus::Success
                ? nacp.GetDeveloperName()
                : "";
            entry.version = "1.0.0";
        }
        if (loader->GetFileType() == Loader::FileType::NRO) {
            auto loader_nro = static_cast<Loader::AppLoader_NRO*>(loader.get());
            entry.isHomebrew = loader_nro->IsHomebrew();
        } else {
            entry.isHomebrew = false;
        }
        std::scoped_lock lock{m_rom_metadata_mutex};
        m_rom_metadata_cache[path] = entry;
        return entry;
    }
    return {};
}

static RomMetadata GetRomMetadata(const std::string& path, bool reload = false) {
    if (!reload) {
        std::scoped_lock lock{m_rom_metadata_mutex};
        if (auto it = m_rom_metadata_cache.find(path); it != m_rom_metadata_cache.end())
            return it->second;
    }
    // Loaded outside the lock so one slow container doesn't stall every other lookup.
    return CacheRomMetadata(path);
}

void Binder::GameMetadata_getIsValid(const std::string& path, bool* ret) {
    if (auto const file = EmulationSession::GetInstance().System().GetFilesystem()->OpenFile(path, FileSys::OpenMode::Read); file) {
        if (auto loader = Loader::GetLoader(EmulationSession::GetInstance().System(), file); loader) {
            auto const file_type = loader->GetFileType();
            if (file_type == Loader::FileType::Unknown || file_type == Loader::FileType::Error) {
                *ret = false;
                return;
            }
            if (Loader::IsContainerType(file_type) && !loader->HasApplicationProgram()) {
                *ret = false;
                return;
            }
            u64 program_id = 0;
            *ret = loader->ReadProgramId(program_id) == Loader::ResultStatus::Success;
            return;
        }
    }
    *ret = false;
    return;
}

void Binder::GameMetadata_getTitle(const std::string& path, std::string* ret) {
    *ret = GetRomMetadata(path).title;
    return;
}

void Binder::GameMetadata_getProgramId(const std::string& path, std::string* ret) {
    *ret = std::to_string(GetRomMetadata(path).programId);
    return;
}

void Binder::GameMetadata_getDeveloper(const std::string& path, std::string* ret) {
    *ret = GetRomMetadata(path).developer;
    return;
}

void Binder::GameMetadata_getVersion(const std::string& path, bool reload, std::string* ret) {
    *ret = GetRomMetadata(path, reload).version;
    return;
}

void Binder::GameMetadata_getIcon(const std::string& path, std::vector<uint8_t>* ret) {
    *ret = GetRomMetadata(path).icon;
    return;
}

void Binder::GameMetadata_getIsHomebrew(const std::string& path, bool* ret) {
    *ret = GetRomMetadata(path).isHomebrew;
    return;
}

void Binder::GameMetadata_resetMetadata() {
    std::scoped_lock lock{m_rom_metadata_mutex};
    m_rom_metadata_cache.clear();
    return;
}
