import io.github.nbjelanovic.trailbuild.AppBuildLabel

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// A failed Git command must never turn a known HEAD into a guessed clean build.
fun gitOutput(vararg arguments: String): String? = runCatching {
    val result = providers.exec {
        workingDir(rootDir.parentFile)
        commandLine("git", "--no-optional-locks", *arguments)
        isIgnoreExitValue = true
    }
    if (result.result.get().exitValue == 0) result.standardOutput.asText.get().trim() else null
}.getOrNull()

val gitCommit = gitOutput("rev-parse", "--short=7", "HEAD")
val gitChanges = if (gitCommit != null) gitOutput("status", "--porcelain", "--untracked-files=normal") else null

android {
    namespace = "io.github.nbjelanovic.otclient"
    compileSdk = 36
    buildToolsVersion = "35.0.0"

    defaultConfig {
        applicationId = "io.github.nbjelanovic.otclient"
        minSdk = 26
        targetSdk = 36
        versionCode = 1
        versionName = "1.0.0"

        testInstrumentationRunner =
            "io.github.nbjelanovic.otclient.PublicLinkProbeInstrumentation"
    }

    buildTypes {
        getByName("debug") {
            versionNameSuffix = "-dev"
        }
        create("v1Test") {
            initWith(getByName("debug"))
            applicationIdSuffix = ".v1test"
            versionNameSuffix = "-v1test"
            matchingFallbacks += listOf("debug")
            resValue("string", "app_name", "MeshTrail V1-Test")
        }
        getByName("release") {
            isDebuggable = false
            isJniDebuggable = false
            isMinifyEnabled = false
            signingConfig = null
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    buildTypes.configureEach {
        val label = AppBuildLabel.format(
            defaultConfig.versionName + versionNameSuffix.orEmpty(),
            if (gitChanges != null) gitCommit else null,
            !gitChanges.isNullOrEmpty(),
            name,
        )
        buildConfigField("String", "APP_BUILD_LABEL", "\"$label\"")
        // D-426: private texts with a group's server. Off unless a bench build asks with -PserverDirect=true; a release
        // never has them.
        val serverDirect = name != "release" && providers.gradleProperty("serverDirect").orNull == "true"
        buildConfigField("boolean", "SERVER_DIRECT", "$serverDirect")
    }

    // Exercise the exact formatter used above, rather than a second implementation.
    sourceSets.getByName("test").java.srcDir(rootProject.file("buildSrc/src/main/java"))
    sourceSets.maybeCreate("testV1Test").java.srcDir("src/v1TestUnitTest/kotlin")

    val developmentFixtures = "src/developmentFixtures/kotlin"
    listOf("debug", "v1Test").forEach { variant ->
        sourceSets.getByName(variant).java.srcDirs("src/development/kotlin", developmentFixtures)
    }
    // Release unit tests still exercise the shared controllers with the exact same fakes.
    sourceSets.maybeCreate("testRelease").java.srcDir(developmentFixtures)

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    testOptions {
        unitTests.isIncludeAndroidResources = true
        unitTests.all {
            // Robolectric Activity/Compose state must not leak between independent test classes.
            it.forkEvery = 1
            it.systemProperty("robolectric.dependency.repo.url", "https://repo.maven.apache.org/maven2")
            it.systemProperty("user.home", System.getProperty("user.home"))
            // Every test class runs in its own JVM and leaves native libraries behind, so the temporary
            // files stay in the build output and are removed after the run, or before the next one.
            val testTemp = File(it.temporaryDir, "java")
            it.systemProperty("java.io.tmpdir", testTemp.absolutePath)
            it.doFirst {
                testTemp.deleteRecursively()
                check(testTemp.mkdirs()) { "Cannot empty the test folder $testTemp" }
            }
            it.doLast { testTemp.deleteRecursively() }
        }
    }

    packaging {
        resources.excludes += "/META-INF/{AL2.0,LGPL2.1}"
    }

    // D-192: the in-app language picker needs every language in the installed app,
    // so Play bundles must not split by language.
    bundle {
        language {
            enableSplit = false
        }
    }

    lint {
        warningsAsErrors = true
        // I-147 (D-219 O6) pins the accepted SDK-36/AGP-8.9 toolchain; upgrades are deliberate.
        disable += "GradleDependency"
        // Style suggestion added by the AGP 8.9 lint (prefer the KTX SharedPreferences.edit {}); not a defect.
        disable += "UseKtx"
    }
}

dependencies {
    implementation(project(":protocol"))
    implementation(platform("androidx.compose:compose-bom:2025.08.01"))
    implementation("androidx.activity:activity-compose:1.10.1")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-tooling-preview")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.9.2")
    // D-170 (c): group invite QR, open-source ZXing only (no Google Play services).
    // Exact pins; the scanner's own core 3.4.1 dependency is replaced by 3.5.3.
    implementation("com.google.zxing:core:3.5.3")
    implementation("com.journeyapps:zxing-android-embedded:4.3.0") { isTransitive = false }

    debugImplementation("androidx.compose.ui:ui-tooling")
    debugImplementation("androidx.compose.ui:ui-test-manifest")
    testImplementation("androidx.compose.ui:ui-test-junit4")
    testImplementation(kotlin("test"))
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.16")
}
