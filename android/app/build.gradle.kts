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

val releaseKeystorePath: String? = (findProperty("silkKeystoreFile") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEYSTORE_FILE")?.takeIf { it.isNotBlank() }
val releaseKeystorePassword: String? = (findProperty("silkKeystorePassword") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEYSTORE_PASSWORD")?.takeIf { it.isNotBlank() }
val releaseKeyAlias: String? = (findProperty("silkKeyAlias") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEY_ALIAS")?.takeIf { it.isNotBlank() }
val releaseKeyPassword: String? = (findProperty("silkKeyPassword") as String?)
    ?.takeIf { it.isNotBlank() }
    ?: System.getenv("KEY_PASSWORD")?.takeIf { it.isNotBlank() }
    ?: releaseKeystorePassword
val hasReleaseSigning: Boolean = !releaseKeystorePath.isNullOrBlank() &&
    file(releaseKeystorePath).exists() &&
    !releaseKeystorePassword.isNullOrBlank() &&
    !releaseKeyAlias.isNullOrBlank() &&
    !releaseKeyPassword.isNullOrBlank()

android {
    namespace = "com.falcon.launcher"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "sl.as.silklauncher"
        minSdk = 26
        targetSdk = 35
        versionCode = 10504
        versionName = "1.5.4"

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
        if (hasReleaseSigning) {
            create("release") {
                storeFile = file(releaseKeystorePath!!)
                storePassword = releaseKeystorePassword
                keyAlias = releaseKeyAlias
                keyPassword = releaseKeyPassword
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
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
            signingConfig = if (hasReleaseSigning) {
                signingConfigs.getByName("release")
            } else {
                // Fallback to debug keystore if no release signing config is provided so local release APKs still build.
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
