// Same pinned tools as the MeshTrail App (android/build.gradle.kts).
plugins {
    id("com.android.application") version "8.9.3" apply false
    id("org.jetbrains.kotlin.android") version "2.0.21" apply false
}

val externalBuildRoot = providers.environmentVariable("OT_ANDROID_BUILD_ROOT").orNull
if (externalBuildRoot != null) {
    allprojects {
        layout.buildDirectory.set(file("$externalBuildRoot/walk-logger/${project.name}"))
    }
}
