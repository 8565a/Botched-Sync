plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Testing build with Zune syncing over USB: gradle -PzuneUsb=true (the android-testing
// workflow). It installs next to the regular app ("Botched Sync testing") and needs
// Android 9 or newer. The regular build has none of the native part.
val zuneUsb = (project.findProperty("zuneUsb") as String?) == "true"

android {
    namespace = "app.botchedsync"
    compileSdk = 35

    defaultConfig {
        applicationId = "app.botchedsync"
        minSdk = 26
        targetSdk = 35
        versionCode = (System.getenv("GITHUB_RUN_NUMBER") ?: "1").toInt()
        versionName = "1.0-alpha." + (System.getenv("GITHUB_RUN_NUMBER") ?: "0")
        buildConfigField("boolean", "ZUNE_USB", zuneUsb.toString())
        // where this build updates itself from (Updater.kt): the repo it was built in, and its release
        buildConfigField("String", "UPDATE_REPO", "\"" + (System.getenv("GITHUB_REPOSITORY") ?: "") + "\"")
        buildConfigField("String", "UPDATE_TAG", if (System.getenv("GITHUB_REPOSITORY") == null) "\"\"" else if (zuneUsb) "\"android-testing\"" else "\"android-latest\"")
        manifestPlaceholders["zuneUsb"] = zuneUsb.toString()
        manifestPlaceholders["appLabel"] = if (zuneUsb) "Botched Sync testing" else "Botched Sync"
        if (zuneUsb) {
            applicationId = "app.botchedsync.testing"
            minSdk = 28   // libzune needs posix_spawn
            versionName += "-zune"
            ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
            externalNativeBuild {
                cmake {
                    arguments += "-DZUNE_JNI_CLASS=" + namespace!!.replace('.', '/') + "/ZuneNative"
                }
            }
        }
    }
    if (zuneUsb) {
        externalNativeBuild {
            cmake {
                path = file("src/main/cpp/CMakeLists.txt")
                version = "3.22.1"
            }
        }
    }

    // Signed with the key in BOTCHED_KEYSTORE (made by the build if it's missing).
    // Keep using the same key so each new build installs over the last one.
    val ks = System.getenv("BOTCHED_KEYSTORE")?.let { file(it) }
    signingConfigs {
        if (ks != null && ks.exists()) {
            create("botched") {
                storeFile = ks
                storePassword = System.getenv("BOTCHED_KEYSTORE_PASSWORD")
                keyAlias = "botched"
                keyPassword = System.getenv("BOTCHED_KEYSTORE_PASSWORD")
            }
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("botched") ?: signingConfigs.getByName("debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
    buildFeatures {
        compose = true
        buildConfig = true
    }
    lint {
        checkReleaseBuilds = false
        abortOnError = false
    }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.12.01")
    implementation(composeBom)
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.9.0")
    implementation("androidx.media3:media3-exoplayer:1.5.1")
    implementation("androidx.media3:media3-session:1.5.1")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("com.google.android.gms:play-services-code-scanner:16.1.0")
}
