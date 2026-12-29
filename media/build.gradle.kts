plugins {
    `java-library`
}

val isStandalone = rootProject.name == "natives"

group = "com.crystalgraphics"
// Embedded, the version of the build that includes it
version = if (isStandalone) "1.0.0-SNAPSHOT" else rootProject.version.toString()

java {
    sourceCompatibility = JavaVersion.VERSION_1_8
    targetCompatibility = JavaVersion.VERSION_1_8
}

repositories {
    mavenCentral()
}

dependencies {
    api(project(":loader"))
    testImplementation("junit:junit:4.13.2")
}

tasks.withType<JavaCompile> {
    options.encoding = "UTF-8"
}

tasks.test {
    // A native crash takes the worker with it: on CI, the last test started is the one that died
    if (System.getenv("CI") != null) testLogging.events("started")
}

apply(from = "../native-build.gradle.kts")
