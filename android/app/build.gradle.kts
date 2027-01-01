plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

android {
    namespace = "com.github.tenpandabnm.zlafplayer"
    compileSdk = 37
    compileSdkMinor = 2
    ndkVersion = "27.3.13750724"

    defaultConfig {
        applicationId = "com.github.tenpandabnm.zlafplayer"
        minSdk = 26
        targetSdk = 36
        versionCode = 10
        versionName = "0.0.0.8-a"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_PLATFORM=android-26",
                    "-DANDROID_STL=c++_static",
                )
            }
        }

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64", "x86")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    sourceSets {
        getByName("main") {
            jniLibs.directories.add(layout.buildDirectory.dir("generated/symphoniaJniLibs").get().asFile.absolutePath)
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

}

val buildSymphoniaJniLibs = tasks.register<org.gradle.api.tasks.Exec>("buildSymphoniaJniLibs") {
    group = "build"
    description = "Builds and API-26 ELF-verifies isolated MPL-2.0 libzlaf_symphonia_jni.so across 4 ABIs."

    val symphoniaCrateDir = rootProject.layout.projectDirectory.dir("rust/zlaf_symphonia_jni")
    val symphoniaJniOutDir = layout.buildDirectory.dir("generated/symphoniaJniLibs")
    val skipSymphoniaBuild = providers.gradleProperty("skipSymphoniaBuild")
        .map { it.equals("true", ignoreCase = true) }
        .orElse(false)
        .get()
    enabled = !skipSymphoniaBuild

    inputs.file(symphoniaCrateDir.file("Cargo.toml"))
    inputs.file(symphoniaCrateDir.file("Cargo.lock"))
    inputs.file(symphoniaCrateDir.file("build_android.py"))
    inputs.dir(symphoniaCrateDir.dir("src"))
    outputs.dir(symphoniaJniOutDir)

    val isWindows = System.getProperty("os.name").lowercase().contains("win")
    val winPython = file("F:/Python/python.exe")
    val pythonExe = when {
        isWindows && winPython.isFile -> winPython.absolutePath
        isWindows -> "python"
        else -> "python3"
    }

    if (isWindows && file("F:/").exists()) {
        environment("CARGO_TARGET_DIR", "F:\\zlaf-sym-tgt")
    }

    if (!skipSymphoniaBuild) {
        val envNdkRoot = providers.environmentVariable("ANDROID_NDK_ROOT").orNull
        if (!envNdkRoot.isNullOrBlank()) {
            environment("ANDROID_NDK_ROOT", envNdkRoot)
        } else {
            val sdkNdk = runCatching { androidComponents.sdkComponents.sdkDirectory.orNull }
                .getOrNull()
                ?.asFile
                ?.resolve("ndk/${android.ndkVersion}")
            if (sdkNdk != null && sdkNdk.isDirectory) {
                environment("ANDROID_NDK_ROOT", sdkNdk.absolutePath)
            }
        }
    }

    val scriptPath = symphoniaCrateDir.file("build_android.py").asFile.absolutePath
    val outDirPath = symphoniaJniOutDir.get().asFile.absolutePath
    commandLine(pythonExe, scriptPath, "--out-dir", outDirPath, "--verify-elf")
}

tasks.named("preBuild") {
    dependsOn(buildSymphoniaJniLibs)
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.ui.tooling.preview)
    implementation(libs.compose.material3)
    implementation(libs.compose.material.icons)
    implementation(libs.activity.compose)
    implementation(libs.lifecycle.runtime.compose)
    implementation(libs.lifecycle.viewmodel.compose)
    implementation(libs.media3.session)
    implementation(libs.media3.common)
    implementation(libs.xz)
    implementation(libs.coroutines)
    debugImplementation(libs.compose.ui.tooling)

    testImplementation("junit:junit:4.13.2")
    androidTestImplementation(libs.android.test.runner)
    androidTestImplementation(libs.android.test.junit)
}

tasks.withType<org.gradle.api.tasks.testing.Test>().configureEach {
    maxHeapSize = "8g"
}

tasks.register<org.gradle.api.tasks.Copy>("copyNamedDebugApk") {
    dependsOn("assembleDebug")
    from(layout.buildDirectory.file("outputs/apk/debug/app-debug.apk"))
    into(rootProject.layout.projectDirectory.dir("dist"))
    val safeVersionName = android.defaultConfig.versionName.orEmpty().replace("+", "-plus")
    rename { "7ZLAF-Player-V${safeVersionName}.apk" }
}
