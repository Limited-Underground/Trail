plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "io.github.nbjelanovic.walklogger"
    compileSdk = 36
    buildToolsVersion = "35.0.0"

    defaultConfig {
        applicationId = "io.github.nbjelanovic.walklogger"
        minSdk = 29
        targetSdk = 36
        versionCode = 4 // raise with every build that is handed over
        versionName = "0.4.0"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    testOptions {
        unitTests.isIncludeAndroidResources = true
    }
}

// A test tool: there is no release build of it.
androidComponents {
    beforeVariants(selector().withBuildType("release")) { it.enable = false }
}

// The app itself uses no library, only Android.
dependencies {
    testImplementation(kotlin("test"))
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.16")
}
