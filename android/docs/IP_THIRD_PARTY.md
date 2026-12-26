# IP, licenses and third-party records

[Android reading path](../README.md) · [Source/build inputs](SOURCE_BUILD.md)

The repository is licensed under [Apache License 2.0](../../LICENSE).
[Contribution terms](../../CONTRIBUTING.md#pull-requests) and [security reporting](../../SECURITY.md)
remain authoritative. Only contribute material with appropriate rights. This
reading map is not attorney clearance, a new licensing decision or a complete
transitive distribution-notice audit.

Use the full current name **Limited Underground Trail Android App** in new prose.
Retain historical OpenTrail names, engineering IDs, namespaces, package IDs,
UUIDs, schemas, cache keys and artifact labels where they are technical/evidence
identifiers. Follow [brand safeguards](../../AGENTS.md#current-names-and-retained-identifiers);
no registered-mark or new product-name claim is introduced.

| Input | Declared version / role | Governing record |
| --- | --- | --- |
| Gradle wrapper/tool | 8.11.1 build orchestration | [Wrapper checksum](../gradle/wrapper/gradle-wrapper.properties), [Gradle source/license](https://github.com/gradle/gradle/blob/master/LICENSE) |
| Kotlin/Compose compiler plugins | 2.0.21 | [Root plugin declarations](../build.gradle.kts), [Kotlin license](https://github.com/JetBrains/kotlin/blob/master/license/LICENSE.txt) |
| AGP | 8.9.3 | [Root plugin declarations](../build.gradle.kts), [Android tools source](https://android.googlesource.com/platform/tools/base/) |
| AndroidX Compose/activity/lifecycle | BOM 2025.08.01; activity 1.10.1; lifecycle 2.9.2 | [App declarations](../app/build.gradle.kts), [AndroidX source/licenses](https://android.googlesource.com/platform/frameworks/support/) |
| Android SDK/build tools | Platform 36/build tools 35.0.0 | SDK package licenses and [SDK terms](https://developer.android.com/studio/terms) |
| JDK | JVM 17; qualified Microsoft 17.0.20.101 | Selected distribution's license/notice files and [OpenJDK license](https://openjdk.org/legal/gplv2+ce.html) |
| Qualified test tooling | Robolectric 4.16 and preserved instrumented Android JARs | Private qualified dependency manifest; [Robolectric source/license](https://github.com/robolectric/robolectric) |
| ZXing core (invite QR: draws and reads the code) | `com.google.zxing:core` 3.5.3, in the app | Apache License 2.0 (its published Maven record), [source](https://github.com/zxing/zxing); text shipped with the app in `app/src/main/assets/licenses/Apache-License-2.0.txt` |
| ZXing Android Embedded (invite QR: the scan screen) | `com.journeyapps:zxing-android-embedded` 4.3.0, in the app, without its own core 3.4.1 | Apache License 2.0 (its published Maven record), [source](https://github.com/journeyapps/zxing-android-embedded); same shipped text |
| Bundled fonts (D-274 Light look) | Atkinson Hyperlegible Regular and Bold (Braille Institute) and Atkinson Hyperlegible Mono (variable weight), from the official `google/fonts` repository at commits `5e5a3e04` and `3a0be2fd`; Git blob IDs checked against the repository listing | SIL Open Font License 1.1, shipped with the app in `app/src/main/assets/licenses/` |
| Unicode confusables data (D-271 name comparison) | `confusables.txt` of Unicode 18.0.0 (file date 2026-08-06, SHA-256 `6ed3ee96…5b92`) from the official `https://www.unicode.org/Public/security/latest/`, reduced to `protocol/src/main/resources/.../meshtrail_confusables.txt` by `tools/generate_meshtrail_confusables.py` (version, date and hash kept in its header) | Unicode License v3, shipped with the app in `app/src/main/assets/licenses/Unicode-License-v3.txt` |

These are declared direct families, not a complete bundled/transitive inventory.
The source packaging exclusion for `META-INF/AL2.0`/`LGPL2.1` is a build setting,
not a waiver of applicable license/notice obligations. Preserve upstream records
and candidate-bound release inspection. The [existing SDK inventory](../../docs/security/OT-209-SDK-LICENSE-INVENTORY-2026-09-12.md)
is scoped firmware/SDK evidence, not proof of every Android dependency's notices.

Original artwork and screenshots retain their existing provenance; no new asset
or external image is imported here. Architecture models are original source maps,
referencing [arc42](https://arc42.org/overview/) and [C4](https://c4model.com/diagrams).
No third-party example diagram is copied. Private captures, keys and recovery
payloads are excluded from repository/handbook publication.
