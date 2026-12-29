plugins {
    `java-library`
}

group = "com.crystalgraphics"
version = if (rootProject.name == "natives") "1.0.0-SNAPSHOT" else rootProject.version.toString()

apply(from = "../native-build.gradle.kts")
