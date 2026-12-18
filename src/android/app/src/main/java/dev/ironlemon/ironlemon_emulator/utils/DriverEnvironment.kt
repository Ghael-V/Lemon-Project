// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.ironlemon.ironlemon_emulator.utils

import android.app.Activity
import android.content.Intent
import android.system.Os
import dev.ironlemon.ironlemon_emulator.YuzuApplication
import dev.ironlemon.ironlemon_emulator.model.Game
import java.io.File

/**
 * Environment variables for the Mesa GPU drivers Iron Lemon can load: Turnip on Adreno, PanVK on
 * Mali. There is one global list, and a game can have its own list, which then replaces the
 * global one for that game.
 *
 * Mesa reads them with getenv the first time the driver is used in a process (Turnip's
 * tu_env_init_once, PanVK's panvk_debug_init_once) and the driver then stays loaded, so a change
 * only takes effect in a new process. [prepareLaunch] sets a game's variables before it starts
 * and, when the driver already read different ones, starts Iron Lemon again straight into the game.
 */
object DriverEnvironment {
    /** A variable name the C environment accepts: letters, digits and _, no digit first. */
    private val validName = Regex("[A-Za-z_][A-Za-z0-9_]*")

    fun isValidName(name: String): Boolean = validName.matches(name)

    /** Custom drivers load on this GPU, so the variables have a driver to go to. */
    fun isSupported(): Boolean =
        runCatching { GpuDriverHelper.supportsCustomDriverLoading() }.getOrDefault(false)

    /** Mali (PanVK) rather than Adreno (Turnip): picks the presets to offer. */
    fun isMali(): Boolean =
        isSupported() && !runCatching { GpuDriverHelper.hasKgslDevice() }.getOrDefault(true)

    private val directory: File
        get() = File(YuzuApplication.appContext.filesDir, "driver_env")

    private fun fileFor(game: Game?): File =
        File(directory, if (game == null) "global.env" else "${game.programIdHex}.env")

    /** The global list (game null) or the game's own list, empty when it has none. */
    fun read(game: Game?): Map<String, String> {
        val file = fileFor(game)
        if (!file.isFile) {
            return emptyMap()
        }
        val vars = sortedMapOf<String, String>()
        runCatching {
            file.readLines().forEach { line ->
                val equals = line.indexOf('=')
                if (equals > 0) {
                    val name = line.substring(0, equals)
                    if (isValidName(name)) {
                        vars[name] = line.substring(equals + 1)
                    }
                }
            }
        }
        return vars
    }

    /** Saves a list. A game left with no variables of its own goes back to the global list. */
    fun write(game: Game?, vars: Map<String, String>) {
        val file = fileFor(game)
        if (vars.isEmpty() && game != null) {
            file.delete()
            return
        }
        directory.mkdirs()
        file.writeText(vars.toSortedMap().entries.joinToString("") { "${it.key}=${it.value}\n" })
    }

    fun hasOwn(game: Game): Boolean = fileFor(game).isFile

    /** What [game] runs with: its own list if it has one, the global list otherwise. */
    fun effective(game: Game): Map<String, String> =
        if (hasOwn(game)) read(game) else read(null)

    // The names this process set, to take away the ones the next game doesn't use.
    private val applied = mutableSetOf<String>()

    // The variables the driver read in this process (null: no game has started yet).
    @Volatile
    private var readByDriver: String? = null

    private fun describe(vars: Map<String, String>): String =
        vars.toSortedMap().entries.joinToString("\n") { "${it.key}=${it.value}" }

    /**
     * Sets [game]'s variables before it starts. Returns true when Iron Lemon is starting again in
     * a new process instead (the driver of this one already read different variables): the
     * caller stops there. A new process has read nothing yet, so this can't repeat.
     */
    fun prepareLaunch(activity: Activity, game: Game): Boolean {
        if (!isSupported()) {
            return false
        }
        val vars = effective(game)
        val wanted = describe(vars)
        val readBefore = readByDriver
        if (readBefore != null && readBefore != wanted && relaunch(activity)) {
            return true
        }
        applied.filter { it !in vars }.forEach { runCatching { Os.unsetenv(it) } }
        applied.clear()
        vars.forEach { (name, value) ->
            runCatching { Os.setenv(name, value, true) }
                .onSuccess { applied.add(name) }
                .onFailure { Log.warning("[DriverEnvironment] Could not set $name: ${it.message}") }
        }
        if (vars.isNotEmpty()) {
            Log.info("[DriverEnvironment] ${vars.entries.joinToString { "${it.key}=${it.value}" }}")
        }
        if (readBefore == null) {
            readByDriver = wanted
        }
        return false
    }

    // The library first, then the game on top of it, in a new task; then this process ends.
    private fun relaunch(activity: Activity): Boolean {
        val library = activity.packageManager.getLaunchIntentForPackage(activity.packageName)
            ?: return false
        library.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TASK)
        Log.info("[DriverEnvironment] The driver read other variables: starting again in a new process")
        activity.startActivities(arrayOf(library, Intent(activity.intent)))
        android.os.Process.killProcess(android.os.Process.myPid())
        return true
    }

    /** A ready-made variable: [flag] goes into [name]'s comma-separated list. */
    data class Preset(val name: String, val flag: String)

    val turnipPresets = listOf(
        Preset("TU_DEBUG", "noubwc"),
        Preset("TU_DEBUG", "nobin"),
        Preset("TU_DEBUG", "sysmem"),
        Preset("TU_DEBUG", "startup")
    )

    // PanVK refuses Bifrost GPUs (G31/G51/G52/G71/G72/G76) unless the first one is set.
    val panvkPresets = listOf(
        Preset("PAN_I_WANT_A_BROKEN_VULKAN_DRIVER", "1"),
        Preset("PANVK_DEBUG", "noafbc"),
        Preset("PANVK_DEBUG", "linear"),
        Preset("PANVK_DEBUG", "sync"),
        Preset("PANVK_DEBUG", "startup")
    )

    /** [vars] with [preset] added to what the variable already has. */
    fun withPreset(vars: Map<String, String>, preset: Preset): Map<String, String> {
        val flags = vars[preset.name].orEmpty().split(',').filter { it.isNotBlank() }
        val value = if (preset.name.endsWith("_DEBUG")) {
            (flags + preset.flag).distinct().joinToString(",")
        } else {
            preset.flag
        }
        return vars + (preset.name to value)
    }
}
