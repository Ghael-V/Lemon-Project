// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.lemon.lemon_emu.utils

import android.graphics.SurfaceTexture
import android.net.Uri
import android.os.Build
import android.view.Surface
import java.io.File
import java.io.IOException
import dev.lemon.lemon_emu.NativeLibrary
import dev.lemon.lemon_emu.LemonApplication
import dev.lemon.lemon_emu.features.settings.model.StringSetting
import java.io.FileNotFoundException
import java.util.zip.ZipException
import java.util.zip.ZipFile

object GpuDriverHelper {
    private const val META_JSON_FILENAME = "meta.json"
    private var fileRedirectionPath: String? = null
    var driverInstallationPath: String? = null
    internal var hookLibPath: String? = null

    val driverStoragePath get() = DirectoryInitialization.userDirectory!! + "/gpu_drivers/"

    fun initializeFreedrenoConfigEarly() {
        NativeFreedrenoConfig.setFreedrenoBasePath(LemonApplication.appContext.cacheDir.absolutePath)
        NativeFreedrenoConfig.initializeFreedrenoConfig()
        NativeFreedrenoConfig.reloadFreedrenoConfig()
    }

    @Volatile
    private var gpuDriverLoaded = false

    /**
     * The driver environment variables in effect when a custom driver was loaded in this process,
     * or null when none is loaded. Mesa drivers read their variables once per process (Turnip's
     * tu_env_init_once, PanVK's panvk_debug_init_once) and the driver stays loaded between games,
     * so a game whose variables differ needs a new process: see EmulationFragment.
     */
    @Volatile
    var driverEnvironmentInUse: String? = null
        private set

    /** The driver variables now set (the global ones or this game's), in a comparable form. */
    fun currentDriverEnvironment(): String =
        NativeFreedrenoConfig.getFreedrenoEnvNames().sorted()
            .joinToString("\n") { "$it=${NativeFreedrenoConfig.getFreedrenoEnv(it)}" }

    fun initializeDriverParameters() {
        try {
            // Initialize the file redirection directory.
            fileRedirectionPath = LemonApplication.appContext
                .getExternalFilesDir(null)!!.canonicalPath + "/gpu/vk_file_redirect/"

            // Initialize the driver installation directory.
            driverInstallationPath = LemonApplication.appContext
                .filesDir.canonicalPath + "/gpu_driver/"
        } catch (e: IOException) {
            throw RuntimeException(e)
        }

        initializeDirectories()
        hookLibPath = LemonApplication.appContext.applicationInfo.nativeLibraryDir + "/"
        NativeFreedrenoConfig.reloadFreedrenoConfig()

        // The actual adrenotools_open_libvulkan() call used to happen right here, at every
        // app cold start, before any UI is shown - reported to crash repeatedly (no ANR, no
        // log output, self-resolves after a few attempts) on a Snapdragon 888/Adreno 660
        // device. That pattern points at a driver-load race that's orthogonal to device
        // performance, not something waiting helps with - just something that shouldn't be
        // gating app startup for every single launch when no game is even running yet. Moved
        // to ensureGpuDriverLoaded(), called once lazily right before emulation actually
        // starts (see EmulationFragment.runWithValidSurface()).
    }

    // Actually opens the Vulkan driver via adrenotools - the one call in this file that can
    // crash on flaky driver/KGSL combinations. Guarded to run at most once per process: by
    // design this only needs to happen before the first game starts, not on every launch of a
    // new game within the same app session.
    fun ensureGpuDriverLoaded() {
        if (gpuDriverLoaded) {
            return
        }
        synchronized(this) {
            if (gpuDriverLoaded) {
                return
            }
            reloadGpuDriver()
        }
    }

    // Unconditionally (re)opens the Vulkan driver. Unlike ensureGpuDriverLoaded(), this is
    // meant to be called from installDefaultDriver()/installCustomDriver() - a deliberate,
    // infrequent, user-initiated action in the driver manager UI, not app cold start - so if
    // the driver was already loaded once this session (the user is switching drivers mid-
    // session, after already having played), the new selection needs to take effect right
    // away instead of silently waiting for the next app restart.
    // Synchronized with ensureGpuDriverLoaded() (same monitor): installCustomDriver() runs this
    // from DriverViewModel's IO coroutine while emulation start calls ensureGpuDriverLoaded() on
    // the main thread, and both replace the native side's driver library handle.
    @Synchronized
    private fun reloadGpuDriver() {
        NativeLibrary.initializeGpuDriver(
            hookLibPath,
            driverInstallationPath,
            installedCustomDriverData.libraryName,
            fileRedirectionPath
        )
        gpuDriverLoaded = true
        // Only a custom driver is a Mesa driver that reads them; the system driver ignores them.
        driverEnvironmentInUse = try {
            if (installedCustomDriverData.libraryName != null) currentDriverEnvironment() else null
        } catch (e: Throwable) {
            null
        }
    }

    fun getDrivers(): MutableList<Pair<String, GpuDriverMetadata>> {
        val driverZips = File(driverStoragePath).listFiles()
        val drivers: MutableList<Pair<String, GpuDriverMetadata>> =
            driverZips
                ?.mapNotNull {
                    val metadata = getMetadataFromZip(it)
                    metadata.name?.let { _ -> Pair(it.path, metadata) }
                }
                ?.sortedByDescending { it: Pair<String, GpuDriverMetadata> -> it.second.name }
                ?.distinct()
                ?.toMutableList() ?: mutableListOf()
        return drivers
    }

    fun installDefaultDriver() {
        removeInstalledDriver()
        reloadGpuDriver()
    }

    // Removing the installed driver will result in the backend using the default system driver -
    // but doesn't load it, unlike installDefaultDriver().
    private fun removeInstalledDriver() {
        File(driverInstallationPath!!).deleteRecursively()
        initializeDriverParameters()
    }

    fun copyDriverToInternalStorage(driverUri: Uri): Boolean {
        // Ensure we have directories.
        initializeDirectories()

        // Copy the zip file URI to user data
        val copiedFile =
            FileUtil.copyUriToInternalStorage(driverUri, driverStoragePath) ?: return false

        // Validate driver
        val metadata = getMetadataFromZip(copiedFile)
        if (metadata.name == null) {
            copiedFile.delete()
            return false
        }

        if (metadata.minApi > Build.VERSION.SDK_INT) {
            copiedFile.delete()
            return false
        }
        return true
    }

    /**
     * Copies driver zip into user data directory so that it can be exported along with
     * other user data and also unzipped into the installation directory
     */
    fun installCustomDriver(driverUri: Uri): Boolean {
        // Remove the current driver first so a bad new one leaves the system default behind.
        // The driver is loaded exactly once, in the finally block: this used to go through
        // installDefaultDriver(), loading the system driver only to replace it moments later -
        // doubling the driver load/unload cycles per install, and on some older Adreno devices
        // that system driver is itself the unsuitable one.
        removeInstalledDriver()
        try {
            // Ensure we have directories.
            initializeDirectories()

            // Copy the zip file URI to user data
            val copiedFile =
                FileUtil.copyUriToInternalStorage(driverUri, driverStoragePath) ?: return false

            // Validate driver
            val metadata = getMetadataFromZip(copiedFile)
            if (metadata.name == null) {
                copiedFile.delete()
                return false
            }

            if (metadata.minApi > Build.VERSION.SDK_INT) {
                copiedFile.delete()
                return false
            }

            // Unzip the driver.
            try {
                FileUtil.unzipToInternalStorage(
                    copiedFile.path,
                    File(driverInstallationPath!!)
                )
            } catch (e: SecurityException) {
                return false
            }

            // Initialize the driver parameters.
            initializeDriverParameters()
            return true
        } finally {
            reloadGpuDriver()
        }
    }

    /**
     * Unzips driver into installation directory
     */
    fun installCustomDriver(driver: File): Boolean {
        // See installCustomDriver(Uri) for why the driver is only loaded once, at the end.
        removeInstalledDriver()
        try {
            // Ensure we have directories.
            initializeDirectories()

            // Validate driver
            val metadata = getMetadataFromZip(driver)
            if (metadata.name == null) {
                driver.delete()
                return false
            }

            // Unzip the driver to the private installation directory
            try {
                FileUtil.unzipToInternalStorage(
                    driver.path,
                    File(driverInstallationPath!!)
                )
            } catch (e: SecurityException) {
                return false
            }

            // Initialize the driver parameters.
            initializeDriverParameters()
            return true
        } finally {
            reloadGpuDriver()
        }
    }

    /**
     * Takes in a zip file and reads the meta.json file for presentation to the UI
     *
     * @param driver Zip containing driver and meta.json file
     * @return A non-null [GpuDriverMetadata] instance that may have null members
     */
    fun getMetadataFromZip(driver: File): GpuDriverMetadata {
        if (!driver.exists()) {
            return GpuDriverMetadata()
        }

        try {
            ZipFile(driver).use { zf ->
                val entries = zf.entries()
                while (entries.hasMoreElements()) {
                    val entry = entries.nextElement()
                    if (!entry.isDirectory && entry.name.lowercase().contains(".json")) {
                        zf.getInputStream(entry).use {
                            return GpuDriverMetadata(it, entry.size)
                        }
                    }
                }
            }
        } catch (_: ZipException) {
        } catch (_: FileNotFoundException) {
        }
        return GpuDriverMetadata()
    }

    /** Custom drivers: Adreno (KGSL), plus Mali (mali_kbase) in Lemon Lite. */
    external fun supportsCustomDriverLoading(): Boolean

    private external fun hasKgslDevice(): Boolean

    external fun getSystemDriverInfo(
        surface: Surface = Surface(SurfaceTexture(true)),
        hookLibPath: String = GpuDriverHelper.hookLibPath!!
    ): Array<String>?

    external fun getGpuModel(
        surface: Surface = Surface(SurfaceTexture(true)),
        hookLibPath: String
    ): String?

    /** Adreno only (the Freedreno/Turnip options); custom drivers in general: supportsCustomDriverLoading(). */
    fun isAdrenoGpu(): Boolean {
        return try {
            hasKgslDevice() && supportsCustomDriverLoading()
        } catch (e: Throwable) {
            // Catches Throwable (not just Exception): a call before the native library is
            // fully linked throws UnsatisfiedLinkError, which is an Error and was previously
            // escaping this uncaught.
            false
        }
    }

    /** Mali (mali_kbase): the other GPU custom drivers load on (Mesa PanVK). */
    fun isMaliGpu(): Boolean {
        return try {
            supportsCustomDriverLoading() && !hasKgslDevice()
        } catch (e: Throwable) {
            false
        }
    }

    /**
     * The driver environment variables screen: on every GPU custom drivers load on, since the
     * variables are read by those Mesa drivers (Turnip on Adreno, PanVK on Mali).
     */
    fun supportsDriverEnvironment(): Boolean = isAdrenoGpu() || isMaliGpu()

    // Parse the custom driver metadata to retrieve the name.
    val installedCustomDriverData: GpuDriverMetadata
        get() = GpuDriverMetadata(File(driverInstallationPath + META_JSON_FILENAME))

    val customDriverSettingData: GpuDriverMetadata
        get() = getMetadataFromZip(File(StringSetting.DRIVER_PATH.getString()))

    fun initializeDirectories() {
        // Ensure the file redirection directory exists.
        val fileRedirectionDir = File(fileRedirectionPath!!)
        if (!fileRedirectionDir.exists()) {
            fileRedirectionDir.mkdirs()
        }
        // Ensure the driver installation directory exists.
        val driverInstallationDir = File(driverInstallationPath!!)
        if (!driverInstallationDir.exists()) {
            driverInstallationDir.mkdirs()
        }
        // Ensure the driver storage directory exists
        val driverStorageDirectory = File(driverStoragePath)
        if (!driverStorageDirectory.exists()) {
            driverStorageDirectory.mkdirs()
        }
    }

    /**
     * Checks if a driver zip with the given filename is already present and valid in the
     * internal driver storage directory. Validation requires a readable meta.json with a name.
     */
    fun isDriverZipInstalledByName(fileName: String): Boolean {
        // Normalize separators in case upstream sent a path
        val baseName = fileName.substringAfterLast('/')
            .substringAfterLast('\\')
        val candidate = File("$driverStoragePath$baseName")
        if (!candidate.exists() || candidate.length() == 0L) return false
        val metadata = getMetadataFromZip(candidate)
        return metadata.name != null
    }
}
