// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.lemon.lemon_emu.features.settings.model

import androidx.annotation.Keep
import dev.lemon.lemon_emu.R
import dev.lemon.lemon_emu.LemonApplication

object Settings {
    @Keep
    enum class MenuTag(val titleId: Int = 0) {
        SECTION_ROOT(R.string.preferences_settings),
        SECTION_SYSTEM(R.string.settings_console),
        SECTION_RENDERER(R.string.preferences_graphics),
        SECTION_GRAPHICS_ADVANCED(R.string.settings_graphics_advanced),
        SECTION_GRAPHICS_FIXES(R.string.settings_graphics_fixes),
        SECTION_PERFORMANCE(R.string.settings_performance),
        SECTION_INGAME_DISPLAY(R.string.settings_ingame_display),
        SECTION_ONLINE(R.string.settings_online),
        SECTION_CONTENT(R.string.settings_content),
        SECTION_HELP(R.string.settings_help),
        SECTION_FRAME_GEN(R.string.frame_gen),
        SECTION_POST_PROCESSING(R.string.post_processing),
        SECTION_PERFORMANCE_STATS(R.string.stats_overlay_options),
        SECTION_INPUT_OVERLAY(R.string.input_overlay_options),
        SECTION_SOC_OVERLAY(R.string.soc_overlay_options),
        SECTION_AUDIO(R.string.preferences_audio),
        SECTION_INPUT(R.string.preferences_controls),
        SECTION_INPUT_PLAYER_ONE,
        SECTION_INPUT_PLAYER_TWO,
        SECTION_INPUT_PLAYER_THREE,
        SECTION_INPUT_PLAYER_FOUR,
        SECTION_INPUT_PLAYER_FIVE,
        SECTION_INPUT_PLAYER_SIX,
        SECTION_INPUT_PLAYER_SEVEN,
        SECTION_INPUT_PLAYER_EIGHT,
        SECTION_APP_SETTINGS(R.string.settings_lemon),
        SECTION_CUSTOM_PATHS(R.string.preferences_custom_paths),
        SECTION_DEBUG(R.string.settings_advanced_debug),
        SECTION_FREEDRENO(R.string.freedreno_settings_title),
        SECTION_APPLETS(R.string.applets_menu),
        SECTION_NEXTENDO(R.string.nextendo_network);
    }

    fun getPlayerString(player: Int): String =
        LemonApplication.appContext.getString(R.string.preferences_player, player)

    fun GetDebugKnobAt(index: Int): Boolean {
        return dev.lemon.lemon_emu.NativeLibrary.GetDebugKnobAt(index)
    }

    const val PREF_FIRST_APP_LAUNCH = "FirstApplicationLaunch"
    const val PREF_SHOULD_SHOW_DRIVER_WARNING = "ShouldShowDriverWarning"
    const val PREF_MEMORY_WARNING_SHOWN = "MemoryWarningShown"
    const val SECTION_STATS_OVERLAY = "Stats Overlay"

    // Deprecated input overlay preference keys
    const val PREF_CONTROL_SCALE = "controlScale"
    const val PREF_CONTROL_OPACITY = "controlOpacity"
    const val PREF_TOUCH_ENABLED = "isTouchEnabled"
    const val PREF_BUTTON_A = "buttonToggle0"
    const val PREF_BUTTON_B = "buttonToggle1"
    const val PREF_BUTTON_X = "buttonToggle2"
    const val PREF_BUTTON_Y = "buttonToggle3"
    const val PREF_BUTTON_L = "buttonToggle4"
    const val PREF_BUTTON_R = "buttonToggle5"
    const val PREF_BUTTON_ZL = "buttonToggle6"
    const val PREF_BUTTON_ZR = "buttonToggle7"
    const val PREF_BUTTON_PLUS = "buttonToggle8"
    const val PREF_BUTTON_MINUS = "buttonToggle9"
    const val PREF_BUTTON_DPAD = "buttonToggle10"
    const val PREF_STICK_L = "buttonToggle11"
    const val PREF_STICK_R = "buttonToggle12"
    const val PREF_BUTTON_STICK_L = "buttonToggle13"
    const val PREF_BUTTON_STICK_R = "buttonToggle14"
    const val PREF_BUTTON_HOME = "buttonToggle15"
    const val PREF_BUTTON_SCREENSHOT = "buttonToggle16"
    const val PREF_MENU_SETTINGS_JOYSTICK_REL_CENTER = "EmulationMenuSettings_JoystickRelCenter"
    const val PREF_MENU_SETTINGS_DPAD_SLIDE = "EmulationMenuSettings_DpadSlideEnable"
    const val PREF_MENU_SETTINGS_HAPTICS = "EmulationMenuSettings_Haptics"
    const val PREF_MENU_SETTINGS_SHOW_FPS = "EmulationMenuSettings_ShowFps"
    const val PREF_MENU_SETTINGS_SHOW_OVERLAY = "EmulationMenuSettings_ShowOverlay"
    val overlayPreferences = listOf(
        PREF_BUTTON_A,
        PREF_BUTTON_B,
        PREF_BUTTON_X,
        PREF_BUTTON_Y,
        PREF_BUTTON_L,
        PREF_BUTTON_R,
        PREF_BUTTON_ZL,
        PREF_BUTTON_ZR,
        PREF_BUTTON_PLUS,
        PREF_BUTTON_MINUS,
        PREF_BUTTON_DPAD,
        PREF_STICK_L,
        PREF_STICK_R,
        PREF_BUTTON_HOME,
        PREF_BUTTON_SCREENSHOT,
        PREF_BUTTON_STICK_L,
        PREF_BUTTON_STICK_R
    )

    // Deprecated layout preference keys
    const val PREF_LANDSCAPE_SUFFIX = "_Landscape"
    const val PREF_PORTRAIT_SUFFIX = "_Portrait"
    const val PREF_FOLDABLE_SUFFIX = "_Foldable"
    val overlayLayoutSuffixes = listOf(
        PREF_LANDSCAPE_SUFFIX,
        PREF_PORTRAIT_SUFFIX,
        PREF_FOLDABLE_SUFFIX
    )

    // Deprecated theme preference keys
    const val PREF_THEME = "Theme"
    const val PREF_THEME_MODE = "ThemeMode"
    const val PREF_BLACK_BACKGROUNDS = "BlackBackgrounds"
    const val PREF_STATIC_THEME_COLOR = "StaticThemeColor"
    const val PREF_APP_FULLSCREEN = "AppFullscreen"
    const val APP_FULLSCREEN_DEFAULT = false

    enum class EmulationOrientation(val int: Int) {
        Unspecified(0),
        SensorLandscape(5),
        Landscape(1),
        ReverseLandscape(2),
        SensorPortrait(6),
        Portrait(4),
        ReversePortrait(3);

        companion object {
            fun from(int: Int): EmulationOrientation =
                entries.firstOrNull { it.int == int } ?: Unspecified
        }
    }

    enum class EmulationVerticalAlignment(val int: Int) {
        Top(1),
        Center(0),
        Bottom(2);

        companion object {
            fun from(int: Int): EmulationVerticalAlignment =
                entries.firstOrNull { it.int == int } ?: Center
        }
    }

    enum class OptimizeSpirvOutput(val int: Int) {
        Never(0),
        OnLoad(1),
        Always(2);

        companion object {
            fun from(int: Int): OptimizeSpirvOutput =
                entries.firstOrNull { it.int == int } ?: OnLoad
        }
    }
}
