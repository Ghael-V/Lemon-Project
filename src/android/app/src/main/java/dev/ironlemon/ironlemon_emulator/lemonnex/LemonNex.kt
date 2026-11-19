// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.ironlemon.ironlemon_emulator.lemonnex

import android.content.Context
import androidx.core.content.edit
import dev.ironlemon.ironlemon_emulator.BuildConfig
import dev.ironlemon.ironlemon_emulator.YuzuApplication
import dev.ironlemon.ironlemon_emulator.NativeLibrary
import dev.ironlemon.ironlemon_emulator.features.settings.model.BooleanSetting
import dev.ironlemon.ironlemon_emulator.utils.Log
import java.security.SecureRandom

/**
 * Lemon NEX: Lemon's own servers for the games' online play (LemonNetwork, lemon-nex). For now
 * only in developer builds, with a development session: every device gets a test account of its
 * own, so two devices are two players. Later the session comes from Lemon Online.
 *
 * The PID and the token identify the player: never log or display them.
 */
object LemonNex {
    private const val PREFS = "lemon_nex"
    private const val PREF_DEV_SESSION = "dev_session"
    private const val PREF_DEV_PID = "dev_pid"
    private const val DEV_USERNAME = "LemonDev"

    private val prefs
        get() = YuzuApplication.appContext.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    /** Debug and local developer builds only: tools that must never reach players. */
    val devToolsBuild: Boolean
        get() = BuildConfig.DEBUG

    /** The development session: off by default, and only in [devToolsBuild]. */
    var devSession: Boolean
        get() = devToolsBuild && prefs.getBoolean(PREF_DEV_SESSION, false)
        set(value) {
            if (devToolsBuild) prefs.edit { putBoolean(PREF_DEV_SESSION, value) }
        }

    /**
     * This device's test PID: random the first time, then kept, never 0. Below 2^32 in case a game
     * keeps PIDs in 32 bits.
     */
    @Synchronized
    private fun devPid(): Long {
        val saved = prefs.getLong(PREF_DEV_PID, 0L)
        if (saved != 0L) return saved
        val pid = 1_000_000_000L + SecureRandom().nextInt(Int.MAX_VALUE).toLong()
        prefs.edit(commit = true) { putLong(PREF_DEV_PID, pid) }
        return pid
    }

    /** Hands the session to the emulated account service. Runs on the emulation thread. */
    fun prepareForBoot() {
        if (!BooleanSetting.LEMON_NEX_ENABLED.getBoolean()) {
            NativeLibrary.clearLemonNexSession()
            return
        }
        if (devSession) {
            val pid = devPid()
            // The development server accepts any token; this one is this device's own.
            NativeLibrary.setLemonNexSession(pid, DEV_USERNAME, "lnxdev.$pid")
            Log.info("[LemonNex] development session in use")
            return
        }
        NativeLibrary.clearLemonNexSession()
        Log.warning("[LemonNex] on without a session: games will not log in")
    }
}
