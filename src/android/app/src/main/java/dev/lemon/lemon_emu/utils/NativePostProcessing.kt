// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.lemon.lemon_emu.utils

import android.os.RemoteException
import dev.lemon.lemon_emu.Backend
import org.json.JSONArray
import org.json.JSONObject

object NativePostProcessing {
    const val KIND_BOOL = 0
    const val KIND_INT = 1
    const val KIND_FLOAT = 2

    const val UI_HIDDEN = 0
    const val UI_SLIDER = 1
    const val UI_DRAG = 2
    const val UI_COMBO = 3
    const val UI_RADIO = 4
    const val UI_CHECKBOX = 5
    const val UI_COLOR = 6
    const val UI_INPUT_BOX = 7

    fun getCatalogJson(): String {
        try {
            return Backend.stub.NativePostProcessing_getCatalogJson()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "[]"
        }
    }

    fun getChainJson(): String {
        try {
            return Backend.stub.NativePostProcessing_getChainJson()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "[]"
        }
    }

    fun append(file: String, technique: String) {
        try {
            Backend.stub.NativePostProcessing_append(file, technique)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun replace(index: Int, file: String, technique: String) {
        try {
            Backend.stub.NativePostProcessing_replace(index, file, technique)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun remove(index: Int) {
        try {
            Backend.stub.NativePostProcessing_remove(index)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun move(index: Int, delta: Int) {
        try {
            Backend.stub.NativePostProcessing_move(index, delta)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun resetValues(index: Int) {
        try {
            Backend.stub.NativePostProcessing_resetValues(index)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun getValue(index: Int, uniform: String, component: Int): Float {
        try {
            return Backend.stub.NativePostProcessing_getValue(index, uniform, component)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0.0f
        }
    }

    fun hasValue(index: Int, uniform: String): Boolean {
        try {
            return Backend.stub.NativePostProcessing_hasValue(index, uniform)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun setValue(index: Int, uniform: String, component: Int, value: Float) {
        try {
            Backend.stub.NativePostProcessing_setValue(index, uniform, component, value)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun store() {
        try {
            Backend.stub.NativePostProcessing_store()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun reload() {
        try {
            Backend.stub.NativePostProcessing_reload()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun clearChain() {
        try {
            Backend.stub.NativePostProcessing_clearChain()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun getPresetsJson(): String {
        try {
            return Backend.stub.NativePostProcessing_getPresetsJson()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "[]"
        }
    }

    fun getActivePreset(): String {
        try {
            return Backend.stub.NativePostProcessing_getActivePreset()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    fun isPresetModified(): Boolean {
        try {
            return Backend.stub.NativePostProcessing_isPresetModified()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun applyPreset(name: String): Boolean {
        try {
            return Backend.stub.NativePostProcessing_applyPreset(name)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun savePreset(name: String, description: String): Boolean {
        try {
            return Backend.stub.NativePostProcessing_savePreset(name, description)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun deletePreset(name: String): Boolean {
        try {
            return Backend.stub.NativePostProcessing_deletePreset(name)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun clearPreset() {
        try {
            Backend.stub.NativePostProcessing_clearPreset()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun isEnabled(): Boolean {
        try {
            return Backend.stub.NativePostProcessing_isEnabled()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun setEnabled(enabled: Boolean) {
        try {
            Backend.stub.NativePostProcessing_setEnabled(enabled)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun getPresetDirectory(): String {
        try {
            return Backend.stub.NativePostProcessing_getPresetDirectory()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    fun persist() {
        val perGame = NativeConfig.isPerGameConfigLoaded()
        store()
        if (perGame) {
            NativeConfig.savePerGameConfig()
        } else {
            NativeConfig.saveGlobalConfig()
        }
    }


    fun getShaderDirectory(): String {
        try {
            return Backend.stub.NativePostProcessing_getShaderDirectory()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    data class Uniform(
        val name: String,
        val label: String,
        val tooltip: String,
        val category: String,
        val kind: Int,
        val uiType: Int,
        val components: Int,
        val min: Float,
        val max: Float,
        val step: Float,
        val items: List<String>,
        val defaults: List<Float>
    ) {
        val steps: Int
            get() {
                val span = max - min
                if (step <= 0f) {
                    return 1
                }
                val count = Math.round(span / step)
                if (count < 1) {
                    return 1
                }
                return count
            }

        fun describe(position: Int): String {
            val value = min + position * step
            if (kind == NativePostProcessing.KIND_FLOAT) {
                return String.format("%.3f", value)
            }
            return Math.round(value).toString()
        }

        fun defaultAt(component: Int): Float {
            if (component < defaults.size) {
                return defaults[component]
            }
            return 0f
        }
    }

    data class Effect(
        val file: String,
        val name: String,
        val label: String,
        val description: String,
        val error: String,
        val techniques: List<String>,
        val uniforms: List<Uniform>
    ) {
        val valid: Boolean
            get() = error.isEmpty() && techniques.isNotEmpty()
    }

    data class ChainEntry(val file: String, val technique: String)

    data class Preset(
        val name: String,
        val description: String,
        val bundled: Boolean
    )

    fun presets(): List<Preset> {
        val out = mutableListOf<Preset>()
        val array = JSONArray(getPresetsJson())
        for (i in 0 until array.length()) {
            val obj = array.getJSONObject(i)
            out.add(
                Preset(
                    name = obj.optString("name"),
                    description = obj.optString("description"),
                    bundled = obj.optBoolean("bundled")
                )
            )
        }
        return out
    }

    fun catalog(): List<Effect> {
        val out = mutableListOf<Effect>()
        val array = JSONArray(getCatalogJson())
        for (i in 0 until array.length()) {
            val obj = array.getJSONObject(i)
            out.add(
                Effect(
                    file = obj.optString("file"),
                    name = obj.optString("name"),
                    label = obj.optString("label"),
                    description = obj.optString("description"),
                    error = obj.optString("error"),
                    techniques = obj.optJSONArray("techniques").toStringList(),
                    uniforms = obj.optJSONArray("uniforms").toUniformList()
                )
            )
        }
        return out
    }

    fun chain(): List<ChainEntry> {
        val out = mutableListOf<ChainEntry>()
        val array = JSONArray(getChainJson())
        for (i in 0 until array.length()) {
            val obj = array.getJSONObject(i)
            out.add(ChainEntry(obj.optString("file"), obj.optString("technique")))
        }
        return out
    }

    fun findEffect(file: String): Effect? = catalog().firstOrNull { it.file == file }

    private fun JSONArray?.toStringList(): List<String> {
        if (this == null) {
            return emptyList()
        }
        val out = mutableListOf<String>()
        for (i in 0 until length()) {
            out.add(optString(i))
        }
        return out
    }

    private fun JSONArray?.toFloatList(): List<Float> {
        if (this == null) {
            return emptyList()
        }
        val out = mutableListOf<Float>()
        for (i in 0 until length()) {
            out.add(optDouble(i, 0.0).toFloat())
        }
        return out
    }

    private fun JSONArray?.toUniformList(): List<Uniform> {
        if (this == null) {
            return emptyList()
        }
        val out = mutableListOf<Uniform>()
        for (i in 0 until length()) {
            val obj: JSONObject = optJSONObject(i) ?: continue
            out.add(
                Uniform(
                    name = obj.optString("name"),
                    label = obj.optString("label"),
                    tooltip = obj.optString("tooltip"),
                    category = obj.optString("category"),
                    kind = obj.optInt("kind", KIND_FLOAT),
                    uiType = obj.optInt("uiType", UI_HIDDEN),
                    components = obj.optInt("components", 1),
                    min = obj.optDouble("min", 0.0).toFloat(),
                    max = obj.optDouble("max", 1.0).toFloat(),
                    step = obj.optDouble("step", 0.01).toFloat(),
                    items = obj.optJSONArray("items").toStringList(),
                    defaults = obj.optJSONArray("defaults").toFloatList()
                )
            )
        }
        return out
    }
}
