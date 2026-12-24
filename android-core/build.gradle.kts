// 顶层构建文件：声明各模块共用的插件版本。
// 注意：AGP 9.x 内置 Kotlin 支持（会注册 kotlin 扩展），不能再叠加 org.jetbrains.kotlin.android，
// 只需 kotlin.compose 插件启用 Compose 编译器。
plugins {
    alias(libs.plugins.android.library) apply false
    alias(libs.plugins.android.application) apply false
    alias(libs.plugins.kotlin.compose) apply false
}
