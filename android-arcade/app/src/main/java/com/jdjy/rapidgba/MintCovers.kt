package com.jdjy.rapidgba

import java.text.Normalizer
import java.util.Locale

// Preserve saved tile IDs and reuse catalog illustrations for matching local ROMs.
private val localCovers=listOf(
    "game1","extra0","extra13","extra2","game0","extra3","extra4","extra5","extra6","game9",
    "extra7","game3","extra8","game2","game7","game6","game4","game5","game43","game8"
)
internal fun localCoverKey(index:Int)=localCovers.getOrElse(index) { "extra1" }

private val pokemonAliases = "宝可梦|寶可夢|口袋妖怪|口袋怪兽|口袋怪獸|口袋精靈|口袋妖精|口袋怪物|口袋精灵|神奇宝贝|神奇寶貝|宠物小精灵|寵物小精靈|精灵宝可梦|ポケットモンスター|ポケモン|pokemon|精靈寶可夢".split('|').sortedByDescending { it.length }
private val titles = listOf(
    0 to "牧场物语|牧場物語|矿石镇|礦石鎮|ミネラルタウン|harvestmoon|friendsofmineraltown|bokujoumonogatari",
    9 to "光明之魂|光明之魄|光明灵魂|光明靈魂|シャイニングソウル|shiningsoul",
    12 to "圣魔之光石|圣魔的光石|聖魔之光石|聖魔の光石|聖魔的光石|sacredstones|seimanokouseki|fe8",
    11 to "烈火之剑|烈火之劍|烈火の剣|烈火之剣|blazingblade|blazingsword|rekkanoken|fe7",
    10 to "封印之剑|封印之劍|封印の剣|bindingblade|swordofseals|fuuinnotsurugi|fe6",
    13 to "黄金太阳|黃金太陽|黄金の太陽|goldensun|失落的时代|失われし時代",
    14 to "恶魔城|惡魔城|悪魔城|castlevania|晓月圆舞曲|晓月之圆舞曲|白夜协奏曲|月之轮回|dracula",
    15 to "密特罗德|密特羅德|银河战士|銀河戰士|银河战士融合|萨姆斯|メトロイド|metroid",
    16 to "塞尔达|薩爾達|萨尔达|薩爾达|塞爾達|缩小帽|縮小帽|ゼルダ|zelda|minishcap",
    17 to "马里奥赛车|马力欧赛车|玛丽赛车|瑪利歐賽車|马里奥卡丁车|マリオカート|mariokart",
    18 to "洛克人|ロックマン|megaman|rockman",
    19 to "高级战争|高級戰爭|高级大战|高級大戰|advancewars|gameboywars|ゲームボーイウォーズ",
    5 to "红宝石|紅寶石|ルビー|pokemonruby|pokemonredruby|pokeruby",
    6 to "蓝宝石|藍寶石|サファイア|pokemonsapphire|pokesapphire",
    7 to "火红|火紅|ファイアレッド|firered",
    8 to "叶绿|葉綠|リーフグリーン|leafgreen",
    4 to "绿宝石|綠寶石|漆黑的魅影|エメラルド|pokemonemerald",
    10 to "火焰纹章|火炎纹章|火焰紋章|火焰之纹章|火焰之紋章|火纹|火紋|圣火降魔录|聖火降魔錄|ファイアーエムブレム|fireemblem",
).map { (tile,names) -> tile to names.split('|') }

private fun cleanTitle(text:String):String {
    val key=Normalizer.normalize(text,Normalizer.Form.NFKC)
        .lowercase(Locale.ROOT).replace('é','e').filter { it.isLetterOrDigit() }
    val alias=pokemonAliases.firstOrNull { key.contains(it) } ?: return key
    return key.replace(alias,"pokemon")
}

internal fun matchesGame(game:MintGame,query:String):Boolean {
    val term=query.trim()
    if(term.isEmpty() || game.title.contains(term,true) ||
        game.file.contains(term,true) || game.category.contains(term,true)) return true
    val key=cleanTitle(term)
    return key.isNotEmpty() && (cleanTitle(game.title).contains(key) ||
        cleanTitle(game.file.substringBeforeLast('.')).contains(key))
}

internal fun mintCover(file:String,title:String="",fallback:Int?=null):Int {
    val original=cleanTitle(file.substringBeforeLast('.'))
    val display=cleanTitle(title)
    // A specific subtitle in either source beats a generic series match.
    for((tile,names) in titles) {
        if(names.any { display.contains(it) || original.contains(it) }) return tile
    }
    if("pokemon" in display || "pokemon" in original) return 4
    if(fallback!=null && fallback in 0..19) return fallback
    return when {
        original.contains("农场") -> 0
        original.contains("车") || original.contains("racing") -> 1
        original.contains("海") || original.contains("船") -> 2
        else -> 1+file.hashCode().ushr(1)%3
    }
}
