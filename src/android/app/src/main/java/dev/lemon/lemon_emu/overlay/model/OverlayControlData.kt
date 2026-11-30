// SPDX-FileCopyrightText: Copyright 2026 suyu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.lemon.lemon_emu.overlay.model

import dev.lemon.lemon_emu.LemonApplication

/** What pressing an on-screen button does. Saved in the config as these numbers. */
object OverlayPressMode {
    const val NORMAL = 0

    /** A tap holds the button down, the next tap lets it go. */
    const val TOGGLE = 1

    /** The button is pressed repeatedly while a finger is on it. */
    const val TURBO = 2
}

typealias OverlayControlData = dev.lemon.lemon_emu.ipc.OverlayControlData

fun OverlayControlData.positionFromLayout(layout: OverlayLayout): Pair<Double, Double> =
    when (layout) {
        OverlayLayout.Landscape -> Pair(landscapePositionX, landscapePositionY)
        OverlayLayout.Portrait -> Pair(portraitPositionX, portraitPositionY)
        OverlayLayout.Foldable -> Pair(foldablePositionX, foldablePositionY)
    }

fun OverlayControlData.initialize(
    id: String,
    enabled: Boolean,
    landscapePosition: Pair<Double, Double>,
    portraitPosition: Pair<Double, Double>,
    foldablePosition: Pair<Double, Double>,
    individualScale: Float
): OverlayControlData = toBuilder()
    .setId(id)
    .setEnabled(enabled)
    .setLandscapePositionX(landscapePosition.first)
    .setLandscapePositionY(landscapePosition.second)
    .setPortraitPositionX(portraitPosition.first)
    .setPortraitPositionY(portraitPosition.second)
    .setFoldablePositionX(foldablePosition.first)
    .setFoldablePositionY(foldablePosition.second)
    .setIndividualScale(individualScale)
    .build()

// Lemon-specific: per-button press mode. suyu's protobuf OverlayControlData has no
// press_mode field, so this is kept frontend-side in SharedPreferences, keyed by the
// control id, instead of being carried through the IPC config channel.
private val pressModePrefs = LemonApplication.appContext
    .getSharedPreferences("overlay_press_modes", android.content.Context.MODE_PRIVATE)

var OverlayControlData.pressMode: Int
    get() = pressModePrefs.getInt(id, OverlayPressMode.NORMAL)
    set(value) {
        pressModePrefs.edit().putInt(id, value).apply()
    }
