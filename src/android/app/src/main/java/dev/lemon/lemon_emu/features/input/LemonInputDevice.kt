// SPDX-FileCopyrightText: 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.lemon.lemon_emu.features.input

import android.view.InputDevice
import androidx.annotation.Keep
import dev.lemon.lemon_emu.LemonApplication
import dev.lemon.lemon_emu.R
import dev.lemon.lemon_emu.utils.InputHandler.getGUID

@Keep
interface LemonInputDevice {
    fun getName(): String

    fun getGUID(): String

    fun getPort(): Int

    fun getSupportsVibration(): Boolean

    fun vibrate(intensity: Float)

    fun getAxes(): IntArray = IntArray(0)

    fun getKeys(): IntArray = IntArray(0)
}

class LemonPhysicalDevice(
    private val device: InputDevice,
    private val port: Int,
    useSystemVibrator: Boolean = false
) : LemonInputDevice {
    private val vibrator = if (useSystemVibrator) {
        LemonVibrator.getSystemVibrator()
    } else {
        LemonVibrator.getControllerVibrator(device)
    }

    override fun getName(): String {
        return device.name
    }

    override fun getGUID(): String {
        return device.getGUID()
    }

    override fun getPort(): Int {
        return port
    }

    override fun getSupportsVibration(): Boolean {
        return vibrator.supportsVibration()
    }

    override fun vibrate(intensity: Float) {
        vibrator.vibrate(intensity)
    }

    override fun getAxes(): IntArray = device.motionRanges.map { it.axis }.toIntArray()

    override fun getKeys(): IntArray {
        val availableKeys = mutableSetOf<Int>()
        val keycodes = intArrayOf(
            android.view.KeyEvent.KEYCODE_DPAD_UP,
            android.view.KeyEvent.KEYCODE_DPAD_DOWN,
            android.view.KeyEvent.KEYCODE_DPAD_LEFT,
            android.view.KeyEvent.KEYCODE_DPAD_RIGHT,
            android.view.KeyEvent.KEYCODE_BUTTON_A,
            android.view.KeyEvent.KEYCODE_BUTTON_B,
            android.view.KeyEvent.KEYCODE_BUTTON_X,
            android.view.KeyEvent.KEYCODE_BUTTON_Y,
            android.view.KeyEvent.KEYCODE_BUTTON_L1,
            android.view.KeyEvent.KEYCODE_BUTTON_R1,
            android.view.KeyEvent.KEYCODE_BUTTON_L2,
            android.view.KeyEvent.KEYCODE_BUTTON_R2,
            android.view.KeyEvent.KEYCODE_BUTTON_THUMBL,
            android.view.KeyEvent.KEYCODE_BUTTON_THUMBR,
            android.view.KeyEvent.KEYCODE_BUTTON_START,
            android.view.KeyEvent.KEYCODE_BUTTON_SELECT
        )
        val hasKeys = device.hasKeys(*keycodes)
        for (i in keycodes.indices) {
            if (hasKeys[i]) {
                availableKeys.add(keycodes[i])
            }
        }
        return availableKeys.toIntArray()
    }
}

class LemonInputOverlayDevice(
    private val port: Int
) : LemonInputDevice {
    private val vibrator = LemonVibrator.getSystemVibrator()

    override fun getName(): String {
        return LemonApplication.appContext.getString(R.string.input_overlay)
    }

    override fun getGUID(): String {
        return "00000000000000000000000000000000"
    }

    override fun getPort(): Int {
        return port
    }

    override fun getSupportsVibration(): Boolean {
        return vibrator.supportsVibration()
    }

    override fun vibrate(intensity: Float) {
        vibrator.vibrate(intensity)
    }
}
