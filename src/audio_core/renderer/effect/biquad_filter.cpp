// SPDX-FileCopyrightText: Copyright 2022 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio_core/renderer/effect/biquad_filter.h"

namespace AudioCore::Renderer {

EffectInfoBase::InParameterVersion2 BiquadFilterInfo::ReadFloatParameter(
    const InParameterVersion2& in_params) {
    ParameterFloat in{};
    std::memcpy(&in, in_params.specific.data(), sizeof(in));

    // Q14: the fixed point the biquad commands take (1.0 == 0x4000).
    const auto to_q14 = [](f32 value) {
        return static_cast<s16>(std::clamp(std::lround(value * 16384.0f), -32768L, 32767L));
    };

    ParameterVersion2 out{};
    out.inputs = in.inputs;
    out.outputs = in.outputs;
    for (u32 i = 0; i < 3; i++) {
        out.b[i] = to_q14(in.b[i]);
    }
    for (u32 i = 0; i < 2; i++) {
        out.a[i] = to_q14(in.a[i]);
    }
    out.channel_count = in.channel_count;
    out.state = in.state;

    InParameterVersion2 converted{in_params};
    converted.specific = {};
    std::memcpy(converted.specific.data(), &out, sizeof(out));
    return converted;
}

void BiquadFilterInfo::Update(BehaviorInfo::ErrorInfo& error_info,
                              const InParameterVersion1& in_params, const PoolMapper& pool_mapper) {
    auto in_specific{reinterpret_cast<const ParameterVersion1*>(in_params.specific.data())};
    auto params{reinterpret_cast<ParameterVersion1*>(parameter.data())};

    std::memcpy(params, in_specific, sizeof(ParameterVersion1));
    mix_id = in_params.mix_id;
    process_order = in_params.process_order;
    enabled = in_params.enabled;

    error_info.error_code = ResultSuccess;
    error_info.address = CpuAddr(0);
}

void BiquadFilterInfo::Update(BehaviorInfo::ErrorInfo& error_info,
                              const InParameterVersion2& in_params, const PoolMapper& pool_mapper) {
    auto in_specific{reinterpret_cast<const ParameterVersion2*>(in_params.specific.data())};
    auto params{reinterpret_cast<ParameterVersion2*>(parameter.data())};

    std::memcpy(params, in_specific, sizeof(ParameterVersion2));
    mix_id = in_params.mix_id;
    process_order = in_params.process_order;
    enabled = in_params.enabled;

    error_info.error_code = ResultSuccess;
    error_info.address = CpuAddr(0);
}

void BiquadFilterInfo::UpdateForCommandGeneration() {
    if (enabled) {
        usage_state = UsageState::Enabled;
    } else {
        usage_state = UsageState::Disabled;
    }

    auto params{reinterpret_cast<ParameterVersion1*>(parameter.data())};
    params->state = ParameterState::Updated;
}

void BiquadFilterInfo::InitializeResultState(EffectResultState& result_state) {}

void BiquadFilterInfo::UpdateResultState(EffectResultState& cpu_state,
                                         EffectResultState& dsp_state) {}

} // namespace AudioCore::Renderer
