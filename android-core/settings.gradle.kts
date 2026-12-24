pluginManagement {
    repositories {
        google {
            content {
                includeGroupByRegex("com\\.android.*")
                includeGroupByRegex("com\\.google.*")
                includeGroupByRegex("androidx.*")
            }
        }
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        exclusiveContent {
            forRepository { maven { url = uri("../android-gba/vendor/zui") } }
            filter { includeModule("com.zui", "zui-compose") }
        }
        google()
        mavenCentral()
    }
}

rootProject.name = "SodaBox"
include(":app", ":ndscore")
project(":ndscore").projectDir = file("../android-nds/ndscore")

include(":soda")
project(":soda").projectDir = file("../android-nds/app")
