plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Configurable ABI filter: default builds arm64-v8a (modern Android phones/tablets) and x86_64 (emulators).
// Pass -PfalconAbis=arm64-v8a for fast single-ABI device builds or -PfalconAbis=arm64-v8a,armeabi-v7a,x86_64 for universal APKs.
val falconAbis: List<String> = (findProperty("falconAbis") as String?)
    ?.split(",")
    ?.map { it.trim() }
    ?.filter { it.isNotEmpty() }
    ?: listOf("arm64-v8a", "x86_64")

val requireOwnership: String = (findProperty("falconRequireOwnership") as String?) ?: "OFF"

val signingKeystorePath: String? = (findProperty("silkKeystoreFile") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEYSTORE_FILE")?.takeIf { it.isNotBlank() }
val signingKeystorePassword: String? = (findProperty("silkKeystorePassword") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEYSTORE_PASSWORD")?.takeIf { it.isNotBlank() }
val signingKeyAlias: String? = (findProperty("silkKeyAlias") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEY_ALIAS")?.takeIf { it.isNotBlank() }
val signingKeyPassword: String? = (findProperty("silkKeyPassword") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEY_PASSWORD")?.takeIf { it.isNotBlank() }
    ?: signingKeystorePassword
val hasCustomSigning: Boolean = !signingKeystorePath.isNullOrBlank() &&
    file(signingKeystorePath).exists() &&
    !signingKeystorePassword.isNullOrBlank() &&
    !signingKeyAlias.isNullOrBlank() &&
    !signingKeyPassword.isNullOrBlank()

android {
    namespace = "com.falcon.launcher"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "sl.as.silklauncher"
        minSdk = 26
        targetSdk = 35
        versionCode = 10702
        versionName = "1.7.2"

        ndk {
            abiFilters += falconAbis
        }

        externalNativeBuild {
            cmake {
                targets += "falcon_android"
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DFALCON_BUILD_TESTS=OFF",
                    "-DFALCON_BUILD_LAUNCHER=OFF",
                    "-DFALCON_ANDROID_REQUIRE_OWNERSHIP=$requireOwnership",
                    "-DFALCON_WASM_MODS=ON",
                    "-DFALCON_VULKAN=ON"
                )
            }
        }
    }

    signingConfigs {
        if (hasCustomSigning) {
            create("custom") {
                storeFile = file(signingKeystorePath!!)
                storePassword = signingKeystorePassword
                keyAlias = signingKeyAlias
                keyPassword = signingKeyPassword
                enableV1Signing = true
                enableV2Signing = true
                enableV3Signing = true
            }
        }
    }

    buildTypes {
        debug {
            isMinifyEnabled = false
            isDebuggable = true
            if (hasCustomSigning) {
                signingConfig = signingConfigs.getByName("custom")
            }
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
            signingConfig = if (hasCustomSigning) {
                signingConfigs.getByName("custom")
            } else {
                // Fallback to debug keystore if no custom signing config is provided so local release APKs still build.
                signingConfigs.getByName("debug")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }
}

// Keep android/app/src/main/assets/launcher/index.html in sync whenever launcher/ui/dist/index.html is rebuilt.
val syncLauncherUi by tasks.registering(Copy::class) {
    val builtUi = file("../../launcher/ui/dist/index.html")
    onlyIf { builtUi.exists() }
    from(builtUi)
    into(file("src/main/assets/launcher"))
}

tasks.named("preBuild").configure {
    dependsOn(syncLauncherUi)
}

dependencies {
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.activity:activity-ktx:1.9.3")
    implementation("androidx.webkit:webkit:1.12.1")
}
