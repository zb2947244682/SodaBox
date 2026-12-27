package com.jdjy.rapidgba

import android.content.Context
import android.provider.Settings
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.*
import java.security.MessageDigest
import kotlin.random.Random

private val adjectives="勇敢 快乐 敏捷 安静 闪亮 幸运 温柔 坚定 神秘 迷糊 机智 可爱 自由 元气 热血 无畏 灵巧 悠闲 认真 顽皮 冷静 好奇 慵懒 友善 飞翔 追风 逐月 乘浪 冒泡 发光 酷酷 甜甜 软萌 晴朗 璀璨 轻快 活泼 大胆 沉稳 灵动 专注 幸福 爱笑 贪吃 清醒 傲娇 害羞 潇洒 灿烂 隐身".split(" ")
private val nouns="小熊 骑士 剑客 猫咪 兔子 海豚 飞龙 青蛙 企鹅 勇者 松鼠 船长 狐狸 猎人 星星 汽水 机甲 月亮 水母 熊猫".split(" ")
internal fun randomPlayerName()=adjectives.random()+nouns.random()

internal data class Player(val id:String,val name:String,val avatar:Int)
internal fun player(ctx:Context):Player {
    val prefs=ctx.getSharedPreferences("arcadePlayer",0)
    val source=Settings.Secure.getString(ctx.contentResolver,Settings.Secure.ANDROID_ID)
        ?.takeUnless { it.isBlank() || it=="9774d56d682e549c" }
        ?: prefs.getString("fallback",null) ?: java.util.UUID.randomUUID().toString().also {
            prefs.edit().putString("fallback",it).apply()
        }
    val hash=MessageDigest.getInstance("SHA-256").digest("soda-arcade/v1/$source".toByteArray())
    val id=hash.take(8).joinToString("") { "%02X".format(it) }
    val name=prefs.getString("name",null) ?: randomPlayerName().also {
        prefs.edit().putString("name",it).putInt("avatar",Random.nextInt(16)).apply()
    }
    return Player(id,name,prefs.getInt("avatar",0).coerceIn(0,15))
}

@Composable
internal fun PlayerPanel(about:()->Unit) {
    val ctx=LocalContext.current
    var profile by remember { mutableStateOf(player(ctx)) }
    var editing by remember { mutableStateOf(false) }
    Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)) {
        ArcadeImage("avatar"+profile.avatar,Modifier.size(58.dp).mintClick(panel){editing=true})
        Column(Modifier.weight(1f)) {
            Label(profile.name,18,ink,true,literal=true)
            Label("ID "+profile.id,12,sub,literal=true)
        }
        MintButton("编辑",fill=mint){ editing=true }
    }
    MenuAction("关于",onClick=about)
    if(editing) {
        var draft by remember { mutableStateOf(profile.name) }
        var selected by remember { mutableIntStateOf(profile.avatar) }
        ConsoleDialog({editing=false}) {
            ConsolePanel {
                Label("玩家档案",20,ink,true)
                Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)){
                    BasicTextField(draft,{ if(it.codePointCount(0,it.length)<=6 && it.none(Char::isISOControl))draft=it },
                        Modifier.weight(1f).plate().padding(12.dp),singleLine=true,
                        textStyle=TextStyle(fontFamily=mintFont,color=ink,fontSize=17.sp),cursorBrush=SolidColor(accent))
                    MintButton("随机"){draft=randomPlayerName()}
                }
                Label("昵称最多六个字 · 选择头像",13,sub)
                repeat(4){ row ->
                    Row(horizontalArrangement=Arrangement.spacedBy(8.dp)){
                        repeat(4){ col ->
                            val i=row*4+col
                            Box(Modifier.weight(1f).aspectRatio(1f).mintClick(if(i==selected) mint else panel){selected=i}.padding(5.dp)){
                                ArcadeImage("avatar$i",Modifier.fillMaxSize())
                                if(selected==i) Box(Modifier.align(Alignment.BottomEnd).background(mint).padding(2.dp)){MintIcon("star",deep,16)}
                            }
                        }
                    }
                }
                MenuRow {
                    MenuTile("取消"){editing=false}
                    MenuTile("保存",true){
                        if(draft.isNotBlank()){
                            profile=profile.copy(name=draft.trim(),avatar=selected)
                            ctx.getSharedPreferences("arcadePlayer",0).edit().putString("name",profile.name).putInt("avatar",selected).apply()
                            editing=false
                        }
                    }
                }
            }
        }
    }
}
