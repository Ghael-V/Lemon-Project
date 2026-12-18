// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.ironlemon.ironlemon_emulator.lemonnex

import android.content.Context
import androidx.core.content.edit
import dev.ironlemon.ironlemon_emulator.BuildConfig
import dev.ironlemon.ironlemon_emulator.YuzuApplication
import dev.ironlemon.ironlemon_emulator.NativeLibrary
import dev.ironlemon.ironlemon_emulator.online.OnlineSession
import dev.ironlemon.ironlemon_emulator.features.settings.model.BooleanSetting
import dev.ironlemon.ironlemon_emulator.utils.Log
import java.security.SecureRandom

/**
 * Lemon NEX: Lemon's own servers for the games' online play (LemonNetwork, lemon-nex). With
 * Lemon Online on, a supported game boots with this player's Lemon NEX account and plays online
 * with nothing to set up. Developer builds can use a development session instead: every device
 * gets a test account of its own, so two devices are two players.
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

    /** The games lemon-nex serves, by title ID. Developer builds try any game. */
    private val SUPPORTED_TITLES = setOf(
        "0100152000022000", // Mario Kart 8 Deluxe
        "01009B90006DC000" // Super Mario Maker 2
    )

    /** Hands the session to the emulated account service. Runs on the emulation thread. */
    fun prepareForBoot() {
        if (devToolsBuild && BooleanSetting.LEMON_NEX_ENABLED.getBoolean() && devSession) {
            val pid = devPid()
            // The development server accepts any token; this one is this device's own.
            NativeLibrary.setLemonNexSession(pid, DEV_USERNAME, "lnxdev.$pid")
            Log.info("[LemonNex] development session in use")
            return
        }
        val title = OnlineSession.playingTitle
        val supported = title != null &&
            (devToolsBuild || SUPPORTED_TITLES.any { it.equals(title, ignoreCase = true) })
        val account = if (supported) OnlineSession.nexSession() else null
        if (account == null) {
            NativeLibrary.clearLemonNexSession()
            OnlineSession.nexFriendsWanted = false
            NativeLibrary.setLemonNexFriends(LongArray(0), emptyArray(), BooleanArray(0), BooleanArray(0), emptyArray())
            return
        }
        NativeLibrary.setLemonNexSession(
            account.pid,
            OnlineSession.safeNickname(OnlineSession.nickname),
            account.token
        )
        // The game's friend list: Lemon Online friends who have played online.
        OnlineSession.loadNexFriends()
        Log.info("[LemonNex] online play on Lemon NEX")
    }
}
