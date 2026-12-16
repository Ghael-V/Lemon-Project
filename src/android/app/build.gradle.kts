// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright yuzu/Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// import android.annotation.SuppressLint
import com.android.build.gradle.api.ApplicationVariant
import kotlin.collections.setOf
import org.jlleitschuh.gradle.ktlint.reporter.ReporterType
import com.github.triplet.gradle.androidpublisher.ReleaseStatus
import org.gradle.api.tasks.Copy

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("kotlin-parcelize")
    kotlin("plugin.serialization") version "1.9.20"
    id("androidx.navigation.safeargs.kotlin")
    id("org.jlleitschuh.gradle.ktlint") version "11.4.0"
    id("com.github.triplet.play") version "3.8.6"
    id("idea")
}

/**
 * Use the number of seconds/10 since Jan 1 2016 as the versionCode.
 * This lets us upload a new build at most every 10 seconds for the
 * next 680 years.
 */
val autoVersion = (((System.currentTimeMillis() / 1000) - 1451606400) / 10).toInt()

val coreDir = project(":Lemon").projectDir

@Suppress("UnstableApiUsage")
android {
    namespace = "dev.lemon.lemon_emu"

    compileSdkVersion = "android-36"
    ndkVersion = "28.2.13676358"

    val isNightly =
        providers.gradleProperty("nightly").orNull?.toBooleanStrictOrNull() ?: false
    val isExperimental =
        providers.gradleProperty("experimental").orNull?.toBooleanStrictOrNull() ?: false

    buildFeatures {
        viewBinding = true
        compose = true
    }

    composeOptions {
        // Compose compiler paired with the Kotlin 1.9.24 the build resolves.
        kotlinCompilerExtensionVersion = "1.5.14"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    packaging {
        // This is necessary for libadrenotools custom driver loading
        jniLibs.useLegacyPackaging = true
    }

    androidResources {
        generateLocaleConfig = true
    }

    defaultConfig {
        applicationId = "dev.lemon.lemon_emulator"
        minSdk = 24
        targetSdk = 36
        versionName = getGitVersion()
        versionCode = autoVersion
        // The last Lemon Lite sets it to true.
        buildConfigField("boolean", "LITE", "false")
        // Developer-only tools (the Lemon NEX dev session and server fields) in a local build:
        // -PdevTools=true, or DEV_TOOLS=true for .ci/android/build.sh. Never set by CI, so no
        // published build has them.
        buildConfigField(
            "boolean",
            "DEV_TOOLS",
            (providers.gradleProperty("devTools").orNull?.toBooleanStrictOrNull() ?: false).toString()
        )

        // Where the AI game config asks for suggestions (the Lemon server; it holds the AI key).
        // A test build can point it at a local mock with -PaiConfigUrl=http://...; only then is
        // cleartext HTTP allowed.
        val aiConfigUrl = (project.findProperty("aiConfigUrl") as String?)
            ?: "https://ai.lemon-emu.org/v1"
        buildConfigField("String", "AI_CONFIG_URL", "\"$aiConfigUrl\"")
        manifestPlaceholders["usesCleartextTraffic"] = aiConfigUrl.startsWith("http://").toString()

        externalNativeBuild {
            cmake {
                val extraCMakeArgs =
                    (project.findProperty("YUZU_ANDROID_ARGS") as String?)?.split("\\s+".toRegex())
                        ?: emptyList()

                arguments.addAll(
                    listOf(
                        "-DENABLE_QT=0", // Don't use QT
                        "-DENABLE_WEB_SERVICE=1", // Enable web service
                        "-DANDROID_ARM_NEON=true", // cryptopp requires Neon to work
                        "-DYUZU_USE_CPM=ON",
                        "-DCPMUTIL_FORCE_BUNDLED=ON",
                        "-DYUZU_USE_BUNDLED_FFMPEG=ON",
                        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                        "-DBUILD_TESTING=OFF",
                        "-DYUZU_TESTS=OFF",
                        "-DDYNARMIC_TESTS=OFF",
                        *extraCMakeArgs.toTypedArray()
                    )
                )

                // Unused by CMake itself - GenerateSCMRev.cmake queries git directly.
                // This exists purely so this argument LIST changes whenever HEAD moves,
                // which forces AGP to treat the CMake configure step as out-of-date and
                // rerun it (regenerating scm_rev.cpp) on every build with a new commit.
                // Without it, AGP's own up-to-date check for the native configure task
                // has no way to know the git commit changed (git state isn't a tracked
                // Gradle task input), so it silently reuses a stale cached configure -
                // this is exactly why About screen / g_build_version was found frozen at
                // an old commit across several "Release"-type builds.
                //
                // The price: AGP names its native build folder after a hash of these
                // arguments, so every commit gets a NEW folder and recompiles the whole
                // emulator (about 1,700 objects, ~20 minutes). A development build
                // (-PfastDev=true, build.sh --fast) leaves the argument out: the folder
                // stays the same, only the files that changed are rebuilt, and the version
                // the app reports may lag behind the commit. Never use it for a release.
                if ((project.findProperty("fastDev") as String?) != "true") {
                    arguments.add("-DYUZU_GIT_COMMIT_HASH=${getGitCommitHash()}")
                }

                if (isNightly) {
                    arguments.addAll(listOf(
                        "-DENABLE_UPDATE_CHECKER=ON",
                        "-DNIGHTLY_BUILD=ON",
                    ))
                } else {
                    // The mainline/standard build is what actually gets published to GitHub
                    // Releases - it needs the update checker too, not just nightly.
                    arguments.add("-DENABLE_UPDATE_CHECKER=ON")
                }

                abiFilters("arm64-v8a")
            }
        }
    }

    val keystoreFile = System.getenv("ANDROID_KEYSTORE_FILE")
    signingConfigs {
        if (keystoreFile != null) {
            create("release") {
                storeFile = file(keystoreFile)
                storePassword = System.getenv("ANDROID_KEYSTORE_PASS")
                keyAlias = System.getenv("ANDROID_KEY_ALIAS")
                keyPassword = System.getenv("ANDROID_KEYSTORE_PASS")
            }
        }
        create("default") {
            storeFile = file("$projectDir/debug.keystore")
            storePassword = "android"
            keyAlias = "androiddebugkey"
            keyPassword = "android"
        }
    }

    // The app name is constructed with the appNameSuffix and appNameBase manifest placeholders
    // suffix is used for build type--remember to include a space beforehand

    // Define build types, which are orthogonal to product flavors.
    buildTypes {
        // Signed by release key, allowing for upload to Play Store.
        release {
            signingConfig = if (keystoreFile != null) {
                signingConfigs.getByName("release")
            } else {
                signingConfigs.getByName("default")
            }

            if (isExperimental) {
                applicationIdSuffix = ".experimental"
                manifestPlaceholders += mapOf("appNameSuffix" to " Experimental")
            } else if (isNightly) {
                applicationIdSuffix = ".nightly"
                manifestPlaceholders += mapOf("appNameSuffix" to " Nightly")
            } else {
                manifestPlaceholders += mapOf("appNameSuffix" to "")
            }

            isMinifyEnabled = true
            isDebuggable = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )

            // Without this, AGP has no way to tell this variant's native CMake
            // configuration apart from "relWithDebInfo" below - neither block set an
            // explicit CMAKE_BUILD_TYPE, so both silently hashed to the same .cxx
            // configure slot and shared one compiled .so (confirmed via matching
            // SHA256). That meant "Release" builds were never actually built with
            // Release-level optimization/NDEBUG, and their embedded scm_rev.cpp
            // (build version/branch) went stale whenever a relWithDebInfo build was
            // the last one to trigger a real reconfigure.
            externalNativeBuild {
                cmake {
                    arguments.add("-DCMAKE_BUILD_TYPE=Release")
                }
            }
        }

        // builds a release build that doesn't need signing
        // Attaches 'debug' suffix to version and package name, allowing installation alongside the release build.
        register("relWithDebInfo") {
            isDefault = true
            signingConfig = signingConfigs.getByName("default")
            isDebuggable = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )

            manifestPlaceholders += mapOf("appNameSuffix" to " Debug Release")

            versionNameSuffix = "-relWithDebInfo"
            applicationIdSuffix = ".relWithDebInfo"
            isJniDebuggable = true
        }

        // Signed by debug key disallowing distribution on Play Store.
        // Attaches 'debug' suffix to version and package name, allowing installation alongside the release build.
        debug {
            signingConfig = signingConfigs.getByName("default")
            isDebuggable = true
            isJniDebuggable = true
            versionNameSuffix = "-debug"
            applicationIdSuffix = ".debug"

            manifestPlaceholders += mapOf("appNameSuffix" to " Debug")
        }
    }

    // appNameBase is used for the primary identifier
    // this should be "Lemon <flavorName>"
    flavorDimensions.add("version")
    productFlavors {
        create("mainline") {
            dimension = "version"
            isDefault = true
            // Android 12. Everything newer is guarded at runtime (SDK_INT checks, dlsym for
            // APerformanceHint).
            minSdk = 31

            manifestPlaceholders += mapOf("appNameBase" to "Lemon")
            resValue("string", "app_name_suffixed", "Lemon")

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        // Lemon Lite, its last release: Lite's lighter settings are Lemon's Speed mode now. It runs
        // Lemon's code with Lemon's defaults (it applies Speed once on its first start, so it doesn't
        // turn heavier), says goodbye, and its updater offers Lemon itself (LEMON_LITE only picks
        // the update asset). Own package, so it installs next to Lemon. No bundled Lemon-Ade.
        create("lite") {
            dimension = "version"
            minSdk = 31
            manifestPlaceholders += mapOf("appNameBase" to "Lemon Lite")
            resValue("string", "app_name_suffixed", "Lemon Lite")
            applicationId = "dev.lemon.lemon_emulator.lite"

            externalNativeBuild {
                cmake {
                    arguments.add("-DLEMON_LITE=ON")
                }
            }
            buildConfigField("boolean", "LITE", "true")
            sourceSets {
                getByName("lite") {
                    res.srcDirs("src/liteShared/res")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        // Lemon Spoofed: Lemon, nothing else changed, under AnTuTu's package name, which some phone
        // makers (MediaTek devices above all) give their full performance profile. It was Lemon
        // Lite & Spoofed under the same package, so those installs update into it, data kept.
        create("spoofed") {
            dimension = "version"
            minSdk = 31
            manifestPlaceholders += mapOf("appNameBase" to "Lemon Spoofed")
            resValue("string", "app_name_suffixed", "Lemon Spoofed")
            applicationId = "com.antutu.ABenchMark"

            externalNativeBuild {
                cmake {
                    arguments.add("-DLEMON_SPOOFED=ON")
                }
            }
            sourceSets {
                getByName("spoofed") {
                    // Lemon's bundled Lemon-Ade, like the standard build.
                    assets.srcDirs("src/mainline/assets")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("genshinSpoof") {
            dimension = "version"
            minSdk = 35
            manifestPlaceholders += mapOf("appNameBase" to "Lemon Optimized")
            resValue("string", "app_name_suffixed", "Lemon Optimized")
            applicationId = "com.miHoYo.Yuanshen"

            externalNativeBuild {
                cmake {
                    arguments.add("-DGENSHIN_SPOOF=ON")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

        create("legacy") {
            dimension = "version"
            minSdk = 29
            manifestPlaceholders += mapOf("appNameBase" to "Lemon Legacy")
            resValue("string", "app_name_suffixed", "Lemon Legacy")
            applicationId = "dev.legacy.lemon_emulator"

            externalNativeBuild {
                cmake {
                    arguments.add("-DYUZU_LEGACY=ON")
                }
            }

            sourceSets {
                getByName("legacy") {
                    res.srcDirs("src/main/legacy")
                }
            }

            ndk {
                abiFilters += listOf("arm64-v8a")
            }
        }

    }

    externalNativeBuild {
        cmake {
            version = "3.31.6"
            path = file("${coreDir}/CMakeLists.txt")
        }
    }

    productFlavors.all {
        val currentName = manifestPlaceholders["appNameBase"] as? String ?: "Lemon"
        val suffix = if (isExperimental) " Experimental" else if (isNightly) " Nightly" else ""

        // apply nightly/experimental suffix I/A
        resValue("string", "app_name_suffixed", "$currentName$suffix")
        resValue("string", "app_name", "Lemon$suffix")
    }

    sourceSets {
        named("main") {
            java.srcDir("${coreDir}/externals/generated/sdl/java")
            kotlin.srcDir("${coreDir}/externals/generated/sdl/java")
        }
    }

    lint {
        // "Instantiatable" false-positives on every AndroidX/Material widget and every
        // Activity in the manifest (NavigationView, MaterialCardView, MainActivity, etc.) -
        // lint can't see through the full classpath during the release lintVital pass to
        // confirm they extend View/Activity, even though they obviously do. Android's own
        // lint explanation for this check suggests disabling it when hitting this pattern.
        disable += "Instantiatable"
    }
}

idea {
    module {
        // Inclusion to exclude build/ dir from non-Android
        excludeDirs.add(file("${coreDir}/build"))

        // also exclude CPM cache from automatic indexing
        excludeDirs.add(file("${coreDir}/.cache"))
    }
}

tasks.register<Delete>("ktlintReset", fun Delete.() {
    delete(File(layout.buildDirectory.toString() + File.separator + "intermediates/ktLint"))
})

val showFormatHelp = {
    logger.lifecycle(
        "If this check fails, please try running \"gradlew ktlintFormat\" for automatic " +
                "codestyle fixes"
    )
}
tasks.getByPath("ktlintKotlinScriptCheck").doFirst { showFormatHelp.invoke() }
tasks.getByPath("ktlintMainSourceSetCheck").doFirst { showFormatHelp.invoke() }
tasks.getByPath("loadKtlintReporters").dependsOn("ktlintReset")

ktlint {
    version.set("0.47.1")
    android.set(true)
    ignoreFailures.set(false)
    disabledRules.set(
        setOf(
            "no-wildcard-imports",
            "package-name",
            "import-ordering"
        )
    )
    reporters {
        reporter(ReporterType.CHECKSTYLE)
    }
}

play {
    val keyPath = System.getenv("SERVICE_ACCOUNT_KEY_PATH")
    if (keyPath != null) {
        serviceAccountCredentials.set(File(keyPath))
    }
    track.set(System.getenv("STORE_TRACK") ?: "internal")
    releaseStatus.set(ReleaseStatus.COMPLETED)
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.recyclerview:recyclerview:1.4.0")
    implementation("androidx.constraintlayout:constraintlayout:2.2.1")
    implementation("androidx.fragment:fragment-ktx:1.8.6")
    implementation("androidx.documentfile:documentfile:1.0.1")
    implementation("com.google.android.material:material:1.12.0")
    implementation("androidx.preference:preference-ktx:1.2.1")
    implementation("androidx.lifecycle:lifecycle-viewmodel-ktx:2.8.7")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("io.coil-kt:coil:2.2.2")
    implementation("androidx.core:core-splashscreen:1.0.1")
    implementation("com.fasterxml.jackson.module:jackson-module-kotlin:2.17.2")
    implementation("androidx.window:window:1.3.0")
    implementation("androidx.swiperefreshlayout:swiperefreshlayout:1.1.0")
    implementation("org.commonmark:commonmark:0.22.0")
    implementation("androidx.navigation:navigation-fragment-ktx:2.8.9")
    implementation("androidx.navigation:navigation-ui-ktx:2.8.9")
    implementation("info.debatty:java-string-similarity:2.0.0")
    // Lemon Online identity: Argon2id.
    implementation("org.bouncycastle:bcprov-jdk18on:1.78.1")
    implementation("org.jetbrains.kotlinx:kotlinx-serialization-json:1.6.3")
    implementation("androidx.compose.ui:ui:1.7.8")
    implementation("androidx.compose.foundation:foundation:1.7.8")
    implementation("androidx.compose.ui:ui-graphics-android:1.7.8")
    implementation("androidx.compose.ui:ui-text-android:1.7.8")
    implementation("net.swiftzer.semver:semver:2.0.0")
}

fun runGitCommand(command: List<String>): String {
    return try {
        ProcessBuilder(command)
            .directory(project.rootDir)
            .redirectOutput(ProcessBuilder.Redirect.PIPE)
            .redirectError(ProcessBuilder.Redirect.PIPE)
            .start()
            .inputStream.bufferedReader()
            .use { it.readText() }
            .trim()
    } catch (e: Exception) {
        logger.error("Cannot find git")
        ""
    }
}

fun getGitCommitHash(): String {
    val hash = runGitCommand(listOf("git", "rev-parse", "HEAD"))
    return hash.ifEmpty { "unknown" }
}

fun getGitVersion(): String {
    val gitVersion = runGitCommand(
        listOf(
            "git",
            "describe",
            "--always",
            "--long"
        )
    ).replace(Regex("(-0)?-[^-]+$"), "")
    val versionName = if (System.getenv("GITHUB_ACTIONS") != null) {
        System.getenv("GIT_TAG_NAME") ?: gitVersion
    } else {
        gitVersion
    }
    return versionName.ifEmpty { "0.0" }
}

afterEvaluate {
    val artifactsDir = layout.projectDirectory.dir("${coreDir}/artifacts")
    val outputsDir = layout.buildDirectory.dir("outputs").get()

    android.applicationVariants.forEach { variant ->
        val variantName = variant.name
        val variantTask = variantName.replaceFirstChar { it.uppercaseChar() }

        val flavor = variant.flavorName
        val type = variant.buildType.name

        val baseName = "app-$flavor-$type"

        val apkFile = outputsDir.file("apk/$flavor/$type/$baseName.apk")
        val aabFile = outputsDir.file("bundle/$variantName/$baseName.aab")

        val taskName = "copy${variantTask}Outputs"

        tasks.register<Copy>(taskName) {
            group = "publishing"
            description = "Copy APK and AAB for $variantName to $artifactsDir"

            from(apkFile)
            from(aabFile)
            into(artifactsDir)

            dependsOn("assemble${variantTask}")
            dependsOn("bundle${variantTask}")
        }
    }
}
