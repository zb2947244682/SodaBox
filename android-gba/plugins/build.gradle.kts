import java.util.Properties

plugins { alias(libs.plugins.android.application) }

android {
    namespace = "com.jdjy.arcade.cores"
    compileSdk = 37
    defaultConfig {
        minSdk = 28
        targetSdk = 37
    }
    flavorDimensions += "system"
    productFlavors {
        for (id in listOf("psp","ps3")) {
            create(id) {
                dimension = "system"
                val version = Properties().apply {
                    file("src/$id/version.properties").inputStream().use { load(it) }
                }
                versionCode = version.getProperty("code").toInt()
                versionName = version.getProperty("name")
                applicationId = "com.jdjy.arcade.core.$id"
                manifestPlaceholders["coreLabel"] = "汽水游戏厅 · "+id.uppercase()+" 核心"
            }
        }
    }
}
