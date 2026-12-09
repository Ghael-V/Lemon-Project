// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// Backend implementations of the post-processing (ReShade FX) entry points. The
// frontend reaches these through the multiprocess protobuf IPC (see
// docs/Android-IPC.md); the matching method ids live in suyu_ipc.proto and the
// Kotlin side forwards through Backend.stub.NativePostProcessing_*.

#include <array>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

#include "binder.h"
#ifdef HAS_RESHADE
#include "android_config.h"
#include "common/settings.h"
#include "video_core/post_processing/fx_chain.h"
#include "video_core/post_processing/fx_effect.h"
#include "video_core/post_processing/fx_preset.h"

extern std::unique_ptr<AndroidConfig> per_game_config;
#endif

namespace {

#ifdef HAS_RESHADE
bool EditingPerGame() {
    return per_game_config != nullptr;
}

void BeginFxEdit() {
    if (!EditingPerGame()) {
        return;
    }
    VideoCore::UsePerGameFxSettings();
}

nlohmann::json SerializeUniform(const VideoCore::FxUniformDesc& uniform) {
    nlohmann::json out;
    out["name"] = uniform.name;
    out["label"] = uniform.label;
    out["tooltip"] = uniform.tooltip;
    out["category"] = uniform.category;
    out["kind"] = static_cast<int>(uniform.kind);
    out["uiType"] = static_cast<int>(uniform.ui_type);
    out["components"] = uniform.components;
    out["min"] = uniform.ui_min;
    out["max"] = uniform.ui_max;
    out["step"] = uniform.ui_step;
    out["items"] = uniform.items;

    nlohmann::json defaults = nlohmann::json::array();
    for (u32 i = 0; i < uniform.components; ++i) {
        defaults.push_back(uniform.default_value[i]);
    }
    out["defaults"] = defaults;

    return out;
}

std::array<f32, 4> DefaultValueOf(size_t index, const std::string& uniform) {
    const auto entries = VideoCore::FxChain::Instance().Entries();
    if (index >= entries.size()) {
        return {};
    }
    const VideoCore::FxEffectDesc* effect = VideoCore::FindFxEffect(entries[index].file);
    if (effect == nullptr) {
        return {};
    }
    const VideoCore::FxUniformDesc* desc = VideoCore::FindFxUniform(*effect, uniform);
    if (desc == nullptr) {
        return {};
    }
    return desc->default_value;
}
#endif

} // Anonymous namespace

void Binder::NativePostProcessing_getCatalogJson(std::string* ret) {
    nlohmann::json out = nlohmann::json::array();

#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().DropUnknownEntries();

    for (const auto& effect : VideoCore::GetFxCatalog()) {
        nlohmann::json entry;
        entry["file"] = effect.file;
        entry["name"] = effect.name;
        entry["label"] = effect.label;
        entry["description"] = effect.description;
        entry["error"] = effect.error;
        entry["techniques"] = effect.techniques;

        nlohmann::json uniforms = nlohmann::json::array();
        for (const auto& uniform : effect.uniforms) {
            uniforms.push_back(SerializeUniform(uniform));
        }
        entry["uniforms"] = uniforms;

        out.push_back(entry);
    }
#endif

    *ret = out.dump();
    return;
}

void Binder::NativePostProcessing_getChainJson(std::string* ret) {
    nlohmann::json out = nlohmann::json::array();

#ifdef HAS_RESHADE
    for (const auto& entry : VideoCore::FxChain::Instance().Entries()) {
        nlohmann::json item;
        item["file"] = entry.file;
        item["technique"] = entry.technique;

        nlohmann::json values = nlohmann::json::object();
        for (const auto& [name, value] : entry.values) {
            values[name] = {value[0], value[1], value[2], value[3]};
        }
        item["values"] = values;

        out.push_back(item);
    }
#endif

    *ret = out.dump();
    return;
}

void Binder::NativePostProcessing_append(const std::string& file, const std::string& technique) {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().Append(file, technique);
#endif
    return;
}

void Binder::NativePostProcessing_replace(int32_t index, const std::string& file,
                                          const std::string& technique) {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().Replace(static_cast<size_t>(index), file, technique);
#endif
    return;
}

void Binder::NativePostProcessing_remove(int32_t index) {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().Remove(static_cast<size_t>(index));
#endif
    return;
}

void Binder::NativePostProcessing_move(int32_t index, int32_t delta) {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().Move(static_cast<size_t>(index), delta);
#endif
    return;
}

void Binder::NativePostProcessing_resetValues(int32_t index) {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().ResetValues(static_cast<size_t>(index));
#endif
    return;
}

void Binder::NativePostProcessing_getValue(int32_t index, const std::string& uniform,
                                           int32_t component, float* ret) {
    *ret = 0.0f;
#ifdef HAS_RESHADE
    if (component < 0 || component >= 4) {
        return;
    }
    const auto value =
        VideoCore::FxChain::Instance().GetValue(static_cast<size_t>(index), uniform);
    *ret = value[static_cast<size_t>(component)];
#endif
    return;
}

void Binder::NativePostProcessing_hasValue(int32_t index, const std::string& uniform, bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    *ret = VideoCore::FxChain::Instance().HasValue(static_cast<size_t>(index), uniform);
#endif
    return;
}

void Binder::NativePostProcessing_setValue(int32_t index, const std::string& uniform,
                                           int32_t component, float value) {
#ifdef HAS_RESHADE
    if (component < 0 || component >= 4) {
        return;
    }
    auto& chain = VideoCore::FxChain::Instance();
    const auto slot = static_cast<size_t>(index);

    auto current = chain.GetValue(slot, uniform);
    if (!chain.HasValue(slot, uniform)) {
        current = DefaultValueOf(slot, uniform);
    }

    current[static_cast<size_t>(component)] = value;
    chain.SetValue(slot, uniform, current);
#endif
    return;
}

void Binder::NativePostProcessing_store() {
#ifdef HAS_RESHADE
    BeginFxEdit();
    VideoCore::FxChain::Instance().StoreToSettings();
#endif
    return;
}

void Binder::NativePostProcessing_reload() {
#ifdef HAS_RESHADE
    if (!EditingPerGame()) {
        VideoCore::UseGlobalFxSettings();
    }
    VideoCore::FxChain::Instance().LoadFromSettings();
#endif
    return;
}

void Binder::NativePostProcessing_clearChain() {
#ifdef HAS_RESHADE
    VideoCore::FxChain::Instance().Clear();
#endif
    return;
}

void Binder::NativePostProcessing_getShaderDirectory(std::string* ret) {
#ifdef HAS_RESHADE
    *ret = VideoCore::GetFxRootDirectory().string();
#endif
    return;
}

void Binder::NativePostProcessing_getPresetsJson(std::string* ret) {
    nlohmann::json out = nlohmann::json::array();
#ifdef HAS_RESHADE
    VideoCore::ReloadFxPresetCatalog();

    for (const auto& preset : VideoCore::GetFxPresetCatalog()) {
        nlohmann::json entry;
        entry["name"] = preset.name;
        entry["description"] = preset.description;
        entry["bundled"] = preset.bundled;
        out.push_back(entry);
    }
#endif
    *ret = out.dump();
    return;
}

void Binder::NativePostProcessing_getActivePreset(std::string* ret) {
#ifdef HAS_RESHADE
    *ret = VideoCore::GetActiveFxPreset();
#endif
    return;
}

void Binder::NativePostProcessing_isPresetModified(bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    *ret = VideoCore::IsActiveFxPresetModified();
#endif
    return;
}

void Binder::NativePostProcessing_applyPreset(const std::string& name, bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    BeginFxEdit();
    *ret = VideoCore::ApplyFxPreset(name);
#endif
    return;
}

void Binder::NativePostProcessing_savePreset(const std::string& name,
                                             const std::string& description, bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    BeginFxEdit();
    *ret = VideoCore::SaveFxPreset(name, description);
#endif
    return;
}

void Binder::NativePostProcessing_deletePreset(const std::string& name, bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    BeginFxEdit();
    *ret = VideoCore::DeleteFxPreset(name);
#endif
    return;
}

void Binder::NativePostProcessing_clearPreset() {
#ifdef HAS_RESHADE
    BeginFxEdit();
    VideoCore::SetActiveFxPreset(std::string_view());
#endif
    return;
}

void Binder::NativePostProcessing_isEnabled(bool* ret) {
    *ret = false;
#ifdef HAS_RESHADE
    *ret = Settings::values.post_shader_enabled.GetValue();
#endif
    return;
}

void Binder::NativePostProcessing_setEnabled(bool enabled) {
#ifdef HAS_RESHADE
    BeginFxEdit();
    Settings::values.post_shader_enabled.SetValue(enabled);
#endif
    return;
}

void Binder::NativePostProcessing_getPresetDirectory(std::string* ret) {
#ifdef HAS_RESHADE
    *ret = VideoCore::GetFxPresetDirectory().string();
#endif
    return;
}
