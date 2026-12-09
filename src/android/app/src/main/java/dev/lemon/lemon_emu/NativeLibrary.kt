// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.lemon.lemon_emu

import android.content.DialogInterface
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.RemoteException
import android.text.Html
import android.text.method.LinkMovementMethod
import android.view.SurfaceHolder
import android.view.View
import android.widget.TextView
import androidx.annotation.Keep
import androidx.core.net.toUri
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import java.lang.ref.WeakReference
import java.util.concurrent.locks.LockSupport
import dev.lemon.lemon_emu.activities.EmulationActivity
import dev.lemon.lemon_emu.fragments.CoreErrorDialogFragment
import dev.lemon.lemon_emu.utils.DocumentsTree
import dev.lemon.lemon_emu.utils.FileUtil
import dev.lemon.lemon_emu.utils.Log
import dev.lemon.lemon_emu.model.InstallResult
import dev.lemon.lemon_emu.model.Patch
import dev.lemon.lemon_emu.model.GameVerificationResult
import dev.lemon.lemon_emu.network.NetPlayManager
import dev.lemon.lemon_emu.applets.web.WebBrowser

/**
 * Class which contains methods that interact
 * with the native side of the Lemon code.
 *
 * In the multiprocess architecture every method that used to be a JNI call
 * into the emulator core is now a binder IPC call into the backend process
 * through [Backend]. Methods that operate on Android-side concepts (content
 * URIs, the document tree, UI callbacks) stay in the frontend process and are
 * invoked from the backend through [Frontend].
 */
object NativeLibrary {
    @Keep
    data class UpdateResult(
        var tag: String = "",
        var title: String = "",
        var body: String = "",
        var url: String = "",
        var assets: MutableList<String> = mutableListOf()
    ) {
        fun addAsset(asset: String) {
            assets.add(asset)
        }
    }

    var sEmulationActivity = WeakReference<EmulationActivity?>(null)

    private lateinit var mainLooperHandler: Handler

    private var exitCode = 0

    fun waitForMainLooper() {
        while (!(::mainLooperHandler.isInitialized)) {
            Thread.yield()
        }
    }

    fun postToMainLooper(r: Runnable) {
        val thread = Thread.currentThread()
        mainLooperHandler.post {
            try {
                r.run()
            } catch (e: Exception) {
                e.printStackTrace()
                this.stopMainLooper(-1)
            } finally {
                LockSupport.unpark(thread)
            }
        }
        LockSupport.park()
    }

    fun startMainLooper(): Int {
        if (::mainLooperHandler.isInitialized)
            return 0
        Looper.prepare()
        Looper.myLooper()?.let {
            mainLooperHandler = Handler(it)
        }
        Looper.loop()
        return exitCode
    }

    fun stopMainLooper(code: Int) {
        if (::mainLooperHandler.isInitialized) {
            this.exitCode = code
            mainLooperHandler.looper.quit()
        }
    }

    private fun openContentUri(path: String, openmode: String?): ParcelFileDescriptor? {
        return if (DocumentsTree.isNativePath(path)) {
            LemonApplication.documentsTree!!.openContentUri(path, openmode)
        } else {
            FileUtil.openContentUri(path, openmode)
        }
    }

    fun openContentUri(path: String, openmode: String, fdAddr: Long) {
        openContentUri(path, openmode)?.let {
            Backend.apply {
                synchronized(this) {
                    sendFileDescriptor(it)
                    stub.NativeLibrary_syncFileDescriptor(fdAddr)
                }
            }
        }
    }

    fun getSize(path: String?): Long {
        return if (DocumentsTree.isNativePath(path!!)) {
            LemonApplication.documentsTree!!.getFileSize(path)
        } else {
            FileUtil.getFileSize(path)
        }
    }

    fun exists(path: String?): Boolean {
        return if (DocumentsTree.isNativePath(path!!)) {
            LemonApplication.documentsTree!!.exists(path)
        } else {
            FileUtil.exists(path, suppressLog = true)
        }
    }

    fun isDirectory(path: String?): Boolean {
        return if (DocumentsTree.isNativePath(path!!)) {
            LemonApplication.documentsTree!!.isDirectory(path)
        } else {
            FileUtil.isDirectory(path)
        }
    }

    fun getParentDirectory(path: String): String =
        if (DocumentsTree.isNativePath(path)) {
            LemonApplication.documentsTree!!.getParentDirectory(path)
        } else {
            path
        }

    fun getFilename(path: String): String =
        if (DocumentsTree.isNativePath(path)) {
            LemonApplication.documentsTree!!.getFilename(path)
        } else {
            FileUtil.getFilename(Uri.parse(path))
        }

    fun copyFileToStorage(source: String, destdir: String): Boolean {
        return FileUtil.copyUriToInternalStorage(
            source.toUri(),
            destdir
        ) != null
    }

    fun getFileExtension(source: String): String {
        return FileUtil.getExtension(source.toUri())
    }

    fun setAppDirectory(directory: String) {
        try {
            Backend.stub.NativeLibrary_setAppDirectory(directory)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Installs a nsp or xci file to nand
     * @param filename String representation of file uri
     * @return int representation of [InstallResult]
     */
    fun installFileToNand(filename: String): Int {
        try {
            return Backend.stub.NativeLibrary_installFileToNand(filename)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    fun doesUpdateMatchProgram(programId: String, updatePath: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_doesUpdateMatchProgram(programId, updatePath)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun initializeGpuDriver(
        hookLibDir: String?,
        customDriverDir: String?,
        customDriverName: String?,
        fileRedirectDir: String?
    ) {
        try {
            Backend.stub.NativeLibrary_initializeGpuDriver(
                hookLibDir ?: "",
                customDriverDir ?: "",
                customDriverName ?: "",
                fileRedirectDir ?: ""
            )
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun reloadKeys(): Boolean {
        try {
            return Backend.stub.NativeLibrary_reloadKeys()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun initializeSystem(reload: Boolean) {
        try {
            Backend.stub.NativeLibrary_initializeSystem(reload)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Begins emulation.
     */
    fun run(path: String?, programIndex: Int, frontendInitiated: Boolean): Thread {
        var res: Thread? = null
        try {
            val id = Backend.stub.NativeLibrary_run(path ?: "", programIndex, frontendInitiated)
            res = Backend.getThreadById(id)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
        return res ?: Thread()
    }

    /**
     * Hands the signed-in Nextendo Network account to the emulated account service. Kept in
     * memory only; the PID and the token are credentials and must never be logged.
     */
    fun setNextendoSession(pid: Long, username: String, nexToken: String) {
        try {
            Backend.stub.NativeLibrary_setNextendoSession(pid, username, nexToken)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun clearNextendoSession() {
        try {
            Backend.stub.NativeLibrary_clearNextendoSession()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    // Surface Handling
    fun surfaceChanged(width: Int, height: Int) {
        try {
            Backend.stub.NativeLibrary_surfaceChanged(width, height)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun surfaceChanged(surf: SurfaceHolder?) {
        Backend.setSurface(surf)
        surf?.let {
            val size = surf.surfaceFrame
            surfaceChanged(size.width(), size.height())
        } ?: surfaceChanged(0, 0)
    }

    fun surfaceDestroyed() {
        try {
            Backend.stub.NativeLibrary_surfaceDestroyed()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun getAppletCaptureBuffer(): ByteArray {
        try {
            return Backend.stub.NativeLibrary_getAppletCaptureBuffer()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ByteArray(0)
        }
    }

    fun getAppletCaptureWidth(): Int {
        try {
            return Backend.stub.NativeLibrary_getAppletCaptureWidth()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    fun getAppletCaptureHeight(): Int {
        try {
            return Backend.stub.NativeLibrary_getAppletCaptureHeight()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Unpauses emulation from a paused state.
     */
    fun unpauseEmulation() {
        try {
            Backend.stub.NativeLibrary_unpauseEmulation()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Pauses emulation.
     */
    fun pauseEmulation() {
        try {
            Backend.stub.NativeLibrary_pauseEmulation()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Captures CPU register state and process memory to a new quicksave slot after the last one;
     * the oldest slots are deleted to keep as many as IntSetting.QUICK_SAVE_SLOTS says.
     * Same-session only - does not survive closing the game. Returns one of the QUICK_SAVE_*
     * results; it can wait up to about three seconds for a safe moment.
     */
    fun quickSaveState(): Int {
        try {
            return Backend.stub.NativeLibrary_quickSaveState()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return QUICK_SAVE_FAILED
        }
    }

    const val QUICK_SAVE_FAILED = 0 // the save could not be written
    const val QUICK_SAVE_SAVED = 1 // saved
    const val QUICK_SAVE_NO_SAFE_MOMENT = 2 // a lock handoff never ended; nothing was saved
    const val QUICK_SAVE_NO_SPACE = 3 // not enough free storage; nothing was saved

    /**
     * Restores CPU register state and process memory from the last quicksave slot. Returns one of
     * the QUICK_LOAD_* results.
     */
    fun quickLoadState(): Int {
        try {
            return Backend.stub.NativeLibrary_quickLoadState()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return QUICK_LOAD_FAILED
        }
    }

    const val QUICK_LOAD_FAILED = 0 // nothing was restored
    const val QUICK_LOAD_LOADED = 1 // restored
    const val QUICK_LOAD_INCOMPATIBLE = 2 // refused: a change since the save cannot be undone
    const val QUICK_LOAD_NO_SAFE_MOMENT = 3 // a lock handoff never ended; nothing was changed
    const val QUICK_LOAD_GAME_LOADING = 4 // threads of the save are not back yet; nothing was changed
    const val QUICK_LOAD_NOT_THIS_SESSION = 5 // no save made since the game started
    const val QUICK_LOAD_MOVED_PAST = 6 // the game has moved past the save; nothing was changed

    /**
     * Loads the quicksave slot [id] (see getQuickSaveSlots) like quickLoadState. Once loaded, the
     * slots after it are deleted, and it is the last one.
     */
    fun quickLoadSlot(id: Long): Int {
        try {
            return Backend.stub.NativeLibrary_quickLoadSlot(id)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return QUICK_LOAD_FAILED
        }
    }

    /**
     * The quicksave slots, oldest first (quickLoadState loads the last one): three numbers each,
     * its id, when it was made (Unix ms) and whether it can still be loaded (1 or 0). Quick: does
     * not wait for a save or load.
     */
    fun getQuickSaveSlots(): LongArray {
        try {
            return Backend.stub.NativeLibrary_getQuickSaveSlots()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return LongArray(0)
        }
    }

    /** Where the picture of the quicksave slot [id] is kept. */
    fun quickSaveThumbnailPath(id: Long): String {
        try {
            return Backend.stub.NativeLibrary_quickSaveThumbnailPath(id)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * The game's picture at the last quicksave, as RGBA of getAppletCaptureWidth() by
     * getAppletCaptureHeight(), handed over once; empty if there is none.
     */
    fun takeQuickSaveThumbnail(): ByteArray {
        try {
            return Backend.stub.NativeLibrary_takeQuickSaveThumbnail()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ByteArray(0)
        }
    }

    /**
     * Scans all live guest process memory for a 4-byte value. [valueType] 0 reads memory as a
     * signed integer and looks for an exact match of [needleValue]. [valueType] 1 reads it as a
     * float: [needleValue] then holds the float's raw bits, and any stored float within
     * [tolerance] of it matches (0 = bit-exact).
     * Returns matches interleaved as [addr0, value0, addr1, value1, ...] (capped internally to
     * a sane limit; each value is the raw 32 bits) - decode with CheatOverlay's decodeMatches().
     */
    fun cheatSearch(needleValue: Int, valueType: Int, tolerance: Float): LongArray {
        try {
            return Backend.stub.NativeLibrary_cheatSearch(needleValue, valueType, tolerance)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return LongArray(0)
        }
    }

    /**
     * "Blind search" step 1: snapshots current guest memory for a later [cheatCompareSnapshot]
     * call, for when the caller doesn't know an exact value to search for yet.
     */
    fun cheatTakeSnapshot() {
        try {
            Backend.stub.NativeLibrary_cheatTakeSnapshot()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * "Blind search" step 2: compares live memory against the snapshot taken by
     * [cheatTakeSnapshot] and returns every address whose value satisfies [comparison]
     * (0 = increased, 1 = decreased, 2 = unchanged) relative to the snapshotted value there.
     * Interleaved like [cheatSearch]. Consumes the snapshot - only callable once per
     * [cheatTakeSnapshot]. [valueType] is 0 for integers, 1 for floats.
     */
    fun cheatCompareSnapshot(comparison: Int, valueType: Int): LongArray {
        try {
            return Backend.stub.NativeLibrary_cheatCompareSnapshot(comparison, valueType)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return LongArray(0)
        }
    }

    /**
     * Narrows [candidates] (interleaved like [cheatSearch]'s return) down to just the ones
     * that still qualify - the "next scan" step. If [comparison] is -1, keeps addresses whose
     * current value equals [needleValue] (exact-match refine). Otherwise [needleValue] is
     * ignored and each candidate's current value is compared against its OWN previous value
     * (0 = increased, 1 = decreased, 2 = unchanged) - this is what lets these refines chain
     * across multiple passes, not just once right after a blind search. [valueType] and
     * [tolerance] work as in [cheatSearch].
     */
    fun cheatRefine(
        candidates: LongArray,
        comparison: Int,
        needleValue: Int,
        valueType: Int,
        tolerance: Float
    ): LongArray {
        try {
            return Backend.stub.NativeLibrary_cheatRefine(
                candidates, comparison, needleValue, valueType, tolerance
            )
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return LongArray(0)
        }
    }

    /**
     * Reads [length] bytes of live guest process memory at [address].
     * Returns an empty array on failure.
     */
    fun cheatRead(address: Long, length: Int): ByteArray {
        try {
            return Backend.stub.NativeLibrary_cheatRead(address, length)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ByteArray(0)
        }
    }

    /**
     * Writes [value] into live guest process memory at [address]. [value] must be the same
     * length as whatever it's replacing - this does not shift or resize anything.
     */
    fun cheatWrite(address: Long, value: ByteArray): Boolean {
        try {
            return Backend.stub.NativeLibrary_cheatWrite(address, value)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Freezes [address] to [value]: a native background thread keeps rewriting it (roughly
     * every 100ms) until [cheatClearFrozen] is called, so the game can't change it without a
     * matching cheat code. Calling this again for an already-frozen address just updates the
     * value being held.
     */
    fun cheatSetFrozen(address: Long, value: Int) {
        try {
            Backend.stub.NativeLibrary_cheatSetFrozen(address, value)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /** Unfreezes [address]. No-op if it wasn't frozen. */
    fun cheatClearFrozen(address: Long) {
        try {
            Backend.stub.NativeLibrary_cheatClearFrozen(address)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /** The current frozen (address, value) set, interleaved like [cheatSearch]'s return. */
    fun cheatGetFrozen(): LongArray {
        try {
            return Backend.stub.NativeLibrary_cheatGetFrozen()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return LongArray(0)
        }
    }

    /**
     * Stops emulation.
     */
    fun stopEmulation() {
        try {
            Backend.stub.NativeLibrary_stopEmulation()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Returns true if emulation is running (or is paused).
     */
    fun isRunning(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isRunning()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Returns true if emulation is paused.
     */
    fun isPaused(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isPaused()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Returns the performance stats for the current game
     */
    fun getPerfStats(): DoubleArray {
        try {
            return Backend.stub.NativeLibrary_getPerfStats()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return DoubleArray(0)
        }
    }

    /**
     * Frames handed to the display per second, generated ones included
     */
    fun getPresentedFps(): Double {
        try {
            return Backend.stub.NativeLibrary_getPresentedFps()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0.0
        }
    }

    /**
     * Returns the number of shaders being built
     */
    fun getShadersBuilding(): Int {
        try {
            return Backend.stub.NativeLibrary_getShadersBuilding()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Returns the current CPU backend.
     */
    fun getCpuBackend(): String {
        try {
            return Backend.stub.NativeLibrary_getCpuBackend()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * Returns the current GPU Driver.
     */
    fun getGpuDriver(): String {
        try {
            return Backend.stub.NativeLibrary_getGpuDriver()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    fun applySettings() {
        try {
            Backend.stub.NativeLibrary_applySettings()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun logSettings() {
        try {
            Backend.stub.NativeLibrary_logSettings()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun refreshThreadPolicies() {
        try {
            Backend.stub.NativeLibrary_refreshThreadPolicies()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun GetDebugKnobAt(index: Int): Boolean {
        try {
            return Backend.stub.NativeLibrary_getDebugKnobAt(index)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Set the current speed limit to the configured turbo speed.
     */
    fun setTurboSpeedLimit(enabled: Boolean) {
        try {
            Backend.stub.NativeLibrary_setTurboSpeedLimit(enabled)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Set the current speed limit to the configured slow speed.
     */
    fun setSlowSpeedLimit(enabled: Boolean) {
        try {
            Backend.stub.NativeLibrary_setSlowSpeedLimit(enabled)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Set the current speed limit to the configured standard speed.
     */
    fun setStandardSpeedLimit(enabled: Boolean) {
        try {
            Backend.stub.NativeLibrary_setStandardSpeedLimit(enabled)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun isTurboMode(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isTurboMode()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun isSlowMode(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isSlowMode()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Returns Vulkan driver version / API version / GPU model
     */
    fun getVulkanDriverVersion(): String {
        try {
            return Backend.stub.NativeLibrary_getVulkanDriverVersion()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "N/A"
        }
    }

    fun getVulkanApiVersion(): String {
        try {
            return Backend.stub.NativeLibrary_getVulkanApiVersion()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "N/A"
        }
    }

    fun getGpuModel(): String {
        try {
            return Backend.stub.NativeLibrary_getGpuModel()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "Unknown"
        }
    }

    /**
     * Returns a summary of detailed information about the CPU.
     */
    fun getCpuSummary(): String {
        try {
            return Backend.stub.NativeLibrary_getCpuSummary()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "Unknown"
        }
    }

    /**
     * Checks for available updates.
     */
    fun checkForUpdate(): UpdateResult? {
        try {
            val result = Backend.stub.NativeLibrary_checkForUpdate()
            if (result.size < 4) {
                return null
            }
            return UpdateResult(
                tag = result[0],
                title = result[1],
                body = result[2],
                url = result[3],
                assets = result.drop(4).toMutableList()
            )
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    /**
     * Returns whether the update checker is enabled through CMAKE options.
     */
    fun isUpdateCheckerEnabled(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isUpdateCheckerEnabled()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Returns whether or not this is a nightly build.
     */
    fun isNightlyBuild(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isNightlyBuild()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Returns the build version generated by CMake (BUILD_VERSION).
     */
    fun getBuildVersion(): String {
        try {
            return Backend.stub.NativeLibrary_getBuildVersion()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    enum class CoreError {
        ErrorSystemFiles,
        ErrorSavestate,
        ErrorUnknown
    }

    /**
     *  playtime tracking
     */
    fun playTimeManagerInit() {
        try {
            Backend.stub.NativeLibrary_playTimeManagerInit()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun playTimeManagerStart() {
        try {
            Backend.stub.NativeLibrary_playTimeManagerStart()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun playTimeManagerStop() {
        try {
            Backend.stub.NativeLibrary_playTimeManagerStop()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun playTimeManagerGetPlayTime(programId: String): Long {
        try {
            return Backend.stub.NativeLibrary_playTimeManagerGetPlayTime(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0L
        }
    }

    fun playTimeManagerGetCurrentTitleId(): Long {
        try {
            return Backend.stub.NativeLibrary_playTimeManagerGetCurrentTitleId()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0L
        }
    }

    fun playTimeManagerResetProgramPlayTime(programId: String) {
        try {
            Backend.stub.NativeLibrary_playTimeManagerResetProgramPlayTime(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun playTimeManagerSetPlayTime(programId: String, playTimeSeconds: Long) {
        try {
            Backend.stub.NativeLibrary_playTimeManagerSetPlayTime(programId, playTimeSeconds)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    var coreErrorAlertResult = false
    val coreErrorAlertLock = Object()

    private fun onCoreErrorImpl(title: String, message: String) {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.error("[NativeLibrary] EmulationActivity not present")
            return
        }

        val fragment = CoreErrorDialogFragment.newInstance(title, message)
        fragment.show(emulationActivity.supportFragmentManager, "coreError")
    }

    /**
     * Handles a core error.
     *
     * @return true: continue; false: abort
     */
    fun onCoreError(error: CoreError?, details: String): Boolean {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.error("[NativeLibrary] EmulationActivity not present")
            return false
        }

        val title: String
        val message: String
        when (error) {
            CoreError.ErrorSystemFiles -> {
                title = emulationActivity.getString(R.string.system_archive_not_found)
                message = emulationActivity.getString(
                    R.string.system_archive_not_found_message,
                    details.ifEmpty { emulationActivity.getString(R.string.system_archive_general) }
                )
            }

            CoreError.ErrorSavestate -> {
                title = emulationActivity.getString(R.string.save_load_error)
                message = details
            }

            CoreError.ErrorUnknown -> {
                title = emulationActivity.getString(R.string.fatal_error)
                message = emulationActivity.getString(R.string.fatal_error_message)
            }

            else -> {
                return true
            }
        }

        // Show the AlertDialog on the main thread.
        emulationActivity.runOnUiThread { onCoreErrorImpl(title, message) }

        // Wait for the lock to notify that it is complete.
        synchronized(coreErrorAlertLock) { coreErrorAlertLock.wait() }

        return coreErrorAlertResult
    }

    fun addNetPlayMessage(type: Int, message: String) {
        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity != null) {
            emulationActivity.addNetPlayMessages(type, message)
        } else {
            NetPlayManager.addNetPlayMessage(type, message)
        }
    }

    fun clearChat() {
        NetPlayManager.clearChat()
    }

    fun initMultiplayer() {
        try {
            Backend.stub.NativeLibrary_initMultiplayer()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun exitEmulationActivity(resultCode: Int) {
        val Success = 0
        val ErrorNotInitialized = 1
        val ErrorGetLoader = 2
        val ErrorSystemFiles = 3
        val ErrorSharedFont = 4
        val ErrorVideoCore = 5
        val ErrorUnknown = 6
        val ErrorLoader = 7

        val captionId: Int
        var descriptionId: Int
        when (resultCode) {
            ErrorVideoCore -> {
                captionId = R.string.loader_error_video_core
                descriptionId = R.string.loader_error_video_core_description
            }

            else -> {
                captionId = R.string.loader_error_encrypted
                descriptionId = R.string.loader_error_encrypted_roms_description
                if (!reloadKeys()) {
                    descriptionId = R.string.loader_error_encrypted_keys_description
                }
            }
        }

        val emulationActivity = sEmulationActivity.get()
        if (emulationActivity == null) {
            Log.warning("[NativeLibrary] EmulationActivity is null, can't exit.")
            return
        }

        val builder = MaterialAlertDialogBuilder(emulationActivity)
            .setTitle(captionId)
            .setMessage(
                Html.fromHtml(
                    emulationActivity.getString(descriptionId),
                    Html.FROM_HTML_MODE_LEGACY
                )
            )
            .setPositiveButton(android.R.string.ok) { _: DialogInterface?, _: Int ->
                emulationActivity.finish()
            }
            .setOnDismissListener { emulationActivity.finish() }
        emulationActivity.runOnUiThread {
            val alert = builder.create()
            alert.show()
            (alert.findViewById<View>(android.R.id.message) as TextView).movementMethod =
                LinkMovementMethod.getInstance()
        }
    }

    fun setEmulationActivity(emulationActivity: EmulationActivity?) {
        Log.debug("[NativeLibrary] Registering EmulationActivity.")
        sEmulationActivity = WeakReference(emulationActivity)
    }

    fun clearEmulationActivity() {
        Log.debug("[NativeLibrary] Unregistering EmulationActivity.")
        sEmulationActivity.clear()
    }

    fun onEmulationStarted() {
        sEmulationActivity.get()?.onEmulationStarted()
    }

    // The emulation thread can end after the activity is gone (closed from Recents, or destroyed
    // by the system): there is nothing left to tell then, and throwing here killed the app.
    fun onEmulationStopped(status: Int) {
        sEmulationActivity.get()?.onEmulationStopped(status)
            ?: EmulationActivity.onEmulationStoppedWithoutActivity()
    }

    fun onProgramChanged(programIndex: Int) {
        sEmulationActivity.get()?.onProgramChanged(programIndex)
    }

    /**
     * Verifies all installed content
     * @param callback UI callback for verification progress. Return true in the callback to cancel.
     * @return Array of content that failed verification. Successful if empty.
     */
    fun verifyInstalledContents(
        callback: (max: Long, progress: Long) -> Boolean
    ): Array<String> {
        synchronized(this) {
            progressCallback = WeakReference(callback)
            val res = verifyInstalledContents()
            progressCallback = WeakReference(null)
            return res
        }
    }

    /**
     * Verifies the contents of a game
     * @param path String path to a game
     * @param callback UI callback for verification progress. Return true in the callback to cancel.
     * @return Int that is meant to be converted to a [GameVerificationResult]
     */
    fun verifyGameContents(
        path: String,
        callback: (max: Long, progress: Long) -> Boolean
    ): Int {
        synchronized(this) {
            progressCallback = WeakReference(callback)
            val res = verifyGameContents(path)
            progressCallback = WeakReference(null)
            return res
        }
    }

    /**
     * Installs a nsp or xci file to nand
     * @param filename String representation of file uri
     * @param callback UI callback for installation progress. Return true in the callback to cancel.
     * @return int representation of [InstallResult]
     */
    fun installFileToNand(
        filename: String,
        callback: (max: Long, progress: Long) -> Boolean
    ): Int {
        synchronized(this) {
            progressCallback = WeakReference(callback)
            val res = installFileToNand(filename)
            progressCallback = WeakReference(null)
            return res
        }
    }

    var progressCallback = WeakReference<(max: Long, progress: Long) -> Boolean>(null)

    /**
     * Update progress of UI callback
     * @param max max value of progress
     * @param progress current value of progress
     * @return true if cancel.
     */
    fun updateProgress(max: Long, progress: Long): Boolean {
        return progressCallback.get()?.invoke(max, progress)!!
    }

    /**
     * Logs the Lemon version, Android version and, CPU.
     */
    fun logDeviceInfo() {
        try {
            Backend.stub.NativeLibrary_logDeviceInfo()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Submits inline keyboard text. Called on input for buttons that result text.
     * @param text Text to submit to the inline software keyboard implementation.
     */
    fun submitInlineKeyboardText(text: String?) {
        try {
            Backend.stub.NativeLibrary_submitInlineKeyboardText(text ?: "")
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Submits inline keyboard input. Used to indicate keys pressed that are not text.
     * @param key_code Android Key Code associated with the keyboard input.
     */
    fun submitInlineKeyboardInput(key_code: Int) {
        try {
            Backend.stub.NativeLibrary_submitInlineKeyboardInput(key_code)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Creates a generic user directory if it doesn't exist already
     */
    fun initializeEmptyUserDirectory() {
        try {
            Backend.stub.NativeLibrary_initializeEmptyUserDirectory()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Gets the launch path for a given applet. It is the caller's responsibility to also
     * set the system's current applet ID before trying to launch the nca given by this function.
     *
     * @param id The applet entry ID
     * @return The applet's launch path
     */
    fun getAppletLaunchPath(id: Long): String {
        try {
            return Backend.stub.NativeLibrary_getAppletLaunchPath(id)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * Sets the system's current applet ID before launching.
     *
     * @param appletId One of the ids in the Service::AM::Applets::AppletId enum
     */
    fun setCurrentAppletId(appletId: Int) {
        try {
            Backend.stub.NativeLibrary_setCurrentAppletId(appletId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Launch external URL when Web applet and opens browser
     *
     * @param String URL
     */
    fun openExternalUrl(url: String) {
        WebBrowser.openExternal(url)
    }

    /**
     * Sets the cabinet mode for launching the cabinet applet.
     *
     * @param cabinetMode One of the modes that corresponds to the enum in Service::NFP::CabinetMode
     */
    fun setCabinetMode(cabinetMode: Int) {
        try {
            Backend.stub.NativeLibrary_setCabinetMode(cabinetMode)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Checks whether NAND contents are available and valid.
     *
     * @return 'true' if firmware is available
     */
    fun isFirmwareAvailable(): Boolean {
        try {
            return Backend.stub.NativeLibrary_isFirmwareAvailable()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * True when the installed firmware has content the installed keys can't decrypt (firmware
     * newer than the keys). Slow: reads every system title's header.
     */
    fun firmwareNeedsNewerKeys(): Boolean {
        try {
            return Backend.stub.NativeLibrary_firmwareNeedsNewerKeys()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Gets the firmware version.
     *
     * @return Reported firmware version
     */
    fun firmwareVersion(): String {
        try {
            return Backend.stub.NativeLibrary_firmwareVersion()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return "N/A"
        }
    }

    /**
     * Check if a game requires firmware to be playable.
     *
     * @param programId The game's Program ID.
     * @return Whether or not the game requires firmware to be playable.
     */
    fun gameRequiresFirmware(programId: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_gameRequiresFirmware(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Installs keys from the specified path.
     *
     * @param path The path to install keys from.
     * @param ext What extension the keys should have.
     * @return The result code.
     */
    fun installKeys(path: String, ext: String): Int {
        // SAF documents carry no filename in the URI itself. Check the
        // display-name extension in the frontend (which has ContentResolver
        // access), and pass the display name itself: the backend uses the
        // second argument as the destination file name when copying a
        // content URI into the keys directory.
        val destinationName = if (path.startsWith("content://")) {
            if (getFileExtension(path) != ext) {
                return 3 // FirmwareManager::KeyInstallResult::ErrorWrongFilename
            }
            getFilename(path)
        } else {
            ext
        }
        try {
            return Backend.stub.NativeLibrary_installKeys(path, destinationName)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return -1
        }
    }

    /**
     * @return Whether this GPU can run the Lossless Scaling frame generation shaders,
     *         which are built against the Vulkan memory model.
     */
    fun supportsFrameGeneration(): Boolean {
        try {
            return Backend.stub.NativeLibrary_supportsFrameGeneration()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * @return Path the user-supplied Lossless Scaling library is expected at.
     */
    fun getLosslessDllPath(): String {
        try {
            return Backend.stub.NativeLibrary_getLosslessDllPath()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * Parses the installed Lossless Scaling library and checks that every shader the
     * frame generation chain needs is present.
     *
     * @return The result code, matching the losslessDllResults array.
     */
    fun validateLosslessDll(): Int {
        try {
            return Backend.stub.NativeLibrary_validateLosslessDll()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Translates the frame generation shaders out of the installed Lossless Scaling library
     * and writes them to the SPIR-V cache. Slow, so call it off the main thread.
     *
     * @return The result code, matching the losslessDllResults array.
     */
    fun prepareLosslessDll(): Int {
        try {
            return Backend.stub.NativeLibrary_prepareLosslessDll()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Deletes the installed Lossless Scaling library.
     *
     * @return Whether the library is gone after the call.
     */
    fun removeLosslessDll(): Boolean {
        try {
            return Backend.stub.NativeLibrary_removeLosslessDll()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * Checks the PatchManager for any addons that are available
     *
     * @param path Path to game file. Can be a [Uri].
     * @param programId String representation of a game's program ID
     * @return Array of available patches
     */
    fun getPatchesForFile(path: String, programId: String): Array<Patch> {
        try {
            return Backend.stub.NativeLibrary_getPatchesForFile(path, programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return emptyArray()
        }
    }

    /**
     * The build ID a game's cheats are keyed by (its main executable's, with the installed update),
     * as the 16 hex digits cheat files are named after; empty if it can't be read. The running
     * game's when [programId] is running.
     */
    fun getCheatBuildId(path: String, programId: String): String {
        try {
            return Backend.stub.NativeLibrary_getCheatBuildId(path, programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * The Atmosphere cheats loaded for [buildId], one string per cheat: mod folder ("" for a loose
     * cheat_*.txt file), name, enabled (1/0) and master code (1/0), separated by .
     */
    fun getCheats(programId: String, buildId: String): Array<String> {
        try {
            return Backend.stub.NativeLibrary_getCheats(programId, buildId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return emptyArray()
        }
    }

    /**
     * Switches one cheat of a mod folder on or off; applied at once when the game is running.
     * Returns 0 when saved, 1 when it could not be saved, 2 when switching it on would overflow the
     * cheat engine (it is left off).
     */
    fun setCheatEnabled(
        programId: String,
        buildId: String,
        folder: String,
        name: String,
        enabled: Boolean
    ): Int {
        try {
            return Backend.stub.NativeLibrary_setCheatEnabled(
                programId, buildId, folder, name, enabled
            )
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 1
        }
    }

    /** Reads the cheats again if [programId] is running (after a cheat folder was removed). */
    fun reloadCheats(programId: String) {
        try {
            Backend.stub.NativeLibrary_reloadCheats(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Saves pasted cheat codes for [buildId] in a new "Lemon cheats" mod folder. Returns how many
     * cheats the text holds; 0 if none and -1 if they could not be saved, and then nothing is.
     * With a [folder] (downloaded cheats), they replace that folder's cheats for [buildId] instead,
     * keeping the switches of the ones it had.
     */
    fun addCheats(
        programId: String,
        buildId: String,
        text: String,
        folder: String
    ): Int {
        try {
            return Backend.stub.NativeLibrary_addCheats(programId, buildId, text, folder)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return -1
        }
    }

    /**
     * Removes an update for a given [programId]
     * @param programId String representation of a game's program ID
     */
    fun removeUpdate(programId: String) {
        try {
            Backend.stub.NativeLibrary_removeUpdate(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Removes all DLC for a  [programId]
     * @param programId String representation of a game's program ID
     */
    fun removeDLC(programId: String) {
        try {
            Backend.stub.NativeLibrary_removeDLC(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Removes a mod installed for a given [programId]
     * @param programId String representation of a game's program ID
     * @param name The name of a mod as given by [getPatchesForFile]. This corresponds with the name
     * of the mod's directory in a game's load folder.
     */
    fun removeMod(programId: String, name: String) {
        try {
            Backend.stub.NativeLibrary_removeMod(programId, name)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Verifies all installed content
     * @return Array of content that failed verification. Successful if empty.
     */
    fun verifyInstalledContents(): Array<String> {
        try {
            return Backend.stub.NativeLibrary_verifyInstalledContents()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return emptyArray()
        }
    }

    /**
     * Verifies the contents of a game
     * @param path String path to a game
     * @return Int that is meant to be converted to a [GameVerificationResult]
     */
    fun verifyGameContents(path: String): Int {
        try {
            return Backend.stub.NativeLibrary_verifyGameContents(path)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Gets the save location for a specific game
     *
     * @param programId String representation of a game's program ID
     * @return Save data path that may not exist yet
     */
    fun getSavePath(programId: String): String {
        try {
            return Backend.stub.NativeLibrary_getSavePath(programId)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * Gets the root save directory for the default profile as either
     * /user/save/account/<user id raw string> or /user/save/000...000/<user id>
     *
     * @param future If true, returns the /user/save/account/... directory
     * @return Save data path that may not exist yet
     */
    fun getDefaultProfileSaveDataRoot(future: Boolean): String {
        try {
            return Backend.stub.NativeLibrary_getDefaultProfileSaveDataRoot(future)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ""
        }
    }

    /**
     * Adds a file to the manual filesystem provider in our EmulationSession instance
     * @param path Path to the file we're adding. Can be a string representation of a [Uri] or
     * a normal path
     */
    fun addFileToFilesystemProvider(path: String) {
        try {
            Backend.stub.NativeLibrary_addFileToFilesystemProvider(path)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Adds a game-folder file to the manual filesystem provider, respecting the internal gate for
     * game-folder external-content mounting.
     */
    fun addGameFolderFileToFilesystemProvider(path: String) {
        try {
            Backend.stub.NativeLibrary_addGameFolderFileToFilesystemProvider(path)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Clears all files added to the manual filesystem provider in our EmulationSession instance
     */
    fun clearFilesystemProvider() {
        try {
            Backend.stub.NativeLibrary_clearFilesystemProvider()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Gets the current virtual amiibo state reported by the core.
     *
     * @return Native enum value for the current amiibo state.
     */
    fun getVirtualAmiiboState(): Int {
        try {
            return Backend.stub.NativeLibrary_getVirtualAmiiboState()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    /**
     * Loads amiibo data into the currently running emulation session.
     *
     * @param data Raw amiibo file contents.
     * @return Native enum value representing the load result.
     */
    fun loadAmiibo(data: ByteArray): Int {
        try {
            return Backend.stub.NativeLibrary_loadAmiibo(data)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return -1
        }
    }

    /**
     * Checks if all necessary keys are present for decryption
     */
    fun areKeysPresent(): Boolean {
        try {
            return Backend.stub.NativeLibrary_areKeysPresent()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    /**
     * "name<TAB>bytes done<TAB>bytes total" for the solid .nsz/.xcz content being decompressed right
     * now, or null when nothing is.
     */
    fun getNczDecodeInfo(): String? {
        try {
            // The IPC reply uses an empty string for "nothing is being decoded".
            return Backend.stub.NativeLibrary_getNczDecodeInfo().ifEmpty { null }
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    /**
     * Updates the device power state to global variables
     */
    fun updatePowerState(percentage: Int, isCharging: Boolean, hasBattery: Boolean) {
        try {
            Backend.stub.NativeLibrary_updatePowerState(percentage, isCharging, hasBattery)
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    /**
     * Profile manager native calls
     */
    fun getAllUsers(): Array<String>? {
        try {
            return Backend.stub.NativeLibrary_getAllUsers()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    fun getUserUsername(uuid: String): String? {
        try {
            return Backend.stub.NativeLibrary_getUserUsername(uuid)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    fun getUserCount(): Long {
        try {
            return Backend.stub.NativeLibrary_getUserCount()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0L
        }
    }

    fun canCreateUser(): Boolean {
        try {
            return Backend.stub.NativeLibrary_canCreateUser()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun createUser(uuid: String, username: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_createUser(uuid, username)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun updateUserUsername(uuid: String, username: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_updateUserUsername(uuid, username)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun removeUser(uuid: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_removeUser(uuid)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun getCurrentUser(): String? {
        try {
            return Backend.stub.NativeLibrary_getCurrentUser()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    fun setCurrentUser(uuid: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_setCurrentUser(uuid)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun getUserImagePath(uuid: String): String? {
        try {
            return Backend.stub.NativeLibrary_getUserImagePath(uuid)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    fun saveUserImage(uuid: String, imagePath: String): Boolean {
        try {
            return Backend.stub.NativeLibrary_saveUserImage(uuid, imagePath)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return false
        }
    }

    fun reloadProfiles() {
        try {
            Backend.stub.NativeLibrary_reloadProfiles()
        } catch (e: RemoteException) {
            Backend.handleException(e)
        }
    }

    fun getFirmwareAvatarCount(): Int {
        try {
            return Backend.stub.NativeLibrary_getFirmwareAvatarCount()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return 0
        }
    }

    fun getFirmwareAvatarImage(index: Int): ByteArray? {
        try {
            return Backend.stub.NativeLibrary_getFirmwareAvatarImage(index)
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return null
        }
    }

    fun getDefaultAccountBackupJpeg(): ByteArray {
        try {
            return Backend.stub.NativeLibrary_getDefaultAccountBackupJpeg()
        } catch (e: RemoteException) {
            Backend.handleException(e)
            return ByteArray(0)
        }
    }
}
