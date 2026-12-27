package com.jdjy.rapidgba

import android.content.Context
import android.graphics.BitmapFactory
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.pager.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.*
import org.json.JSONArray
import java.net.HttpURLConnection
import java.net.URL

private val artwork=android.util.LruCache<String,ImageBitmap>(24)
@Composable
internal fun ArcadeImage(key:String,modifier:Modifier) {
    val ctx=LocalContext.current
    val image=remember(key) { artwork.get(key) ?: ctx.assets.open("arcade/$key.webp").use {
        BitmapFactory.decodeStream(it).asImageBitmap().also { bmp -> if(key!="poster") artwork.put(key,bmp) }
    } }
    Image(image,null,modifier,contentScale=ContentScale.Crop,filterQuality=FilterQuality.Low)
}

internal data class Entry(val id:String,val system:String,val title:String,val genre:String,
    val story:String,val review:String,val score:Int,val downloads:Int,val likes:Int,val art:Int)
internal val systems=listOf("GBA","NDS","PSP","PS2","NES","PSX","SFC","PS3")

internal fun parseEntries(data:String):List<Entry> {
    val items=JSONArray(data)
    require(items.length() in 1..1000)
    return List(items.length()){ i ->
        val g=items.getJSONObject(i)
        fun text(key:String)=g.getString(key).also { require(it.length in 1..240) }
        Entry(text("id"),text("platform").uppercase(),text("title"),text("genre"),
            text("story"),text("review"),g.getInt("score"),g.getInt("downloads"),g.getInt("likes"),g.getInt("art"))
    }.also { list ->
        require(list.all { it.system in systems && it.art in 0..79 } && list.distinctBy { it.id }.size==list.size)
    }.sortedByDescending { it.score }
}

internal fun storeEntries(ctx:Context,offline:Boolean):List<Entry> {
    if(offline) return parseEntries(ctx.assets.open("arcade/catalog.json").bufferedReader().use { it.readText() })
    val http=URL("http://8.141.5.105/api/v1/arcade/games").openConnection() as HttpURLConnection
    return try {
        http.connectTimeout=5000
        http.readTimeout=8000
        http.instanceFollowRedirects=false
        check(http.responseCode==200)
        http.inputStream.bufferedReader().use { reader ->
            val buf=CharArray(8192)
            parseEntries(buildString {
                while(true) {
                    val n=reader.read(buf)
                    if(n<0) break
                    require(length+n<=524288)
                    append(buf,0,n)
                }
            })
        }
    } finally { http.disconnect() }
}

@Composable
internal fun Spotlight(entries:List<Entry>,open:(Entry)->Unit) {
    val banners=listOf(1,20,65,10,31).mapNotNull { art -> entries.find { it.art==art } }
    if(banners.isEmpty())return
    val pager=rememberPagerState { banners.size }
    LaunchedEffect(pager,banners.size) {
        while(true) {
            delay(5500)
            if(!pager.isScrollInProgress) pager.animateScrollToPage(if(pager.canScrollForward) (pager.currentPage+1)%banners.size else 0)
        }
    }
    BoxWithConstraints {
        val columns=when { maxWidth>=1400.dp -> 5; maxWidth>=1080.dp -> 4; maxWidth>=820.dp -> 3; maxWidth>=580.dp -> 2; else -> 1 }
        HorizontalPager(pager,Modifier.fillMaxWidth(),pageSpacing=12.dp,
            pageSize=if(columns>1) PageSize.Fixed((maxWidth-12.dp*(columns-1))/columns) else PageSize.Fill) { page ->
            val e=banners[page]
            Box(Modifier.fillMaxWidth().aspectRatio(1.5f).mintClick(panel){open(e)}) {
                ArcadeImage("game"+e.art,Modifier.fillMaxSize())
                Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0f to Color.Transparent,
                    .45f to Color.Transparent,1f to Color(0xed0c122d))))
                Column(Modifier.align(Alignment.BottomStart).padding(14.dp)) {
                    PixelText(e.system+"  /  "+e.genre,13,Color(0xffffda6a),strong=true)
                    PixelText(e.title,19,Color.White,strong=true,lines=2,literal=true)
                }
                PixelText("${page+1} / ${banners.size}",12,Color.White,
                    Modifier.align(Alignment.TopEnd).padding(9.dp).background(Color(0x99070a20)).padding(6.dp))
            }
        }
    }
}

@Composable
internal fun SystemTiles(select:(String)->Unit) {

    val columns = if (androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp >= 840) 8 else 4
    Column(verticalArrangement=Arrangement.spacedBy(8.dp)) {
        repeat(8 / columns){ row ->
            Row(horizontalArrangement=Arrangement.spacedBy(8.dp)) {
                repeat(columns){ col ->
                    val i=row*columns+col
                    Column(Modifier.weight(1f).mintClick(if(i==7) butter else panel){select(if(i==7) "" else systems[i])}
                        .padding(vertical=8.dp),horizontalAlignment=Alignment.CenterHorizontally) {
                        if(i==7) { if(!com.jdjy.theme.Art("wand",Modifier.size(30.dp))) MintIcon("find",deep,27) } else HardwareIcon(i)
                        if(i!=7 || !com.jdjy.theme.WordArt("更多",19)) PixelText(if(i==7)"更多" else systems[i],15,if(i==7) deep else ink,strong=true)
                    }
                }
            }
        }
    }
}

@Composable
internal fun StoreCard(game:Entry,single:Boolean=false,open:()->Unit) {
    GameCardFrame(Modifier.mintClick(panel,action=open),game.system,single,{
        ArcadeImage("game"+game.art,Modifier.fillMaxWidth().aspectRatio(1.5f))
    }) {
        PixelText(game.title,15,ink,if(single) Modifier else Modifier.heightIn(min=42.dp),true,2,literal=true)
        if(single) PixelText(game.story,13,sub,lines=2,literal=true)
        Row(verticalAlignment=Alignment.CenterVertically) {
            Box(Modifier.weight(1f)) { CardTag(game.genre) }
            MintIcon("star",accent,13)
            PixelText(game.score.toString(),12,accent,strong=true)
        }
    }
}

internal fun recommendations(game:Entry,entries:List<Entry>,likes:Set<String>):Pair<List<Entry>,List<Entry>> {
    val preferred=entries.filter { it.id in likes }.map { it.genre }.toSet()
    val other=entries.filterNot { it.id==game.id }
    val personal=other.sortedByDescending {
        it.score + (if(it.genre==game.genre) 110 else 0) +
            (if(it.system==game.system) 50 else 0) + (if(it.genre in preferred) 45 else 0)
    }.take(6)
    val hot=(other-personal.toSet()).sortedByDescending { it.downloads.toLong()+10L*it.likes }.take(6)
    return personal to hot
}

@Composable
internal fun GameDetailPage(title:String,close:()->Unit,footer:@Composable ()->Unit,body:@Composable ColumnScope.()->Unit) {
    val scroll=rememberScrollState()
    val showTitle by remember { derivedStateOf { scroll.value>80 } }
    Column(Modifier.fillMaxSize().padding(horizontal=14.dp),verticalArrangement=Arrangement.spacedBy(10.dp)) {
        val inlineAction = androidx.compose.ui.platform.LocalConfiguration.current.screenWidthDp >= 840
        Row(Modifier.fillMaxWidth().padding(top=6.dp),verticalAlignment=Alignment.CenterVertically,
            horizontalArrangement=Arrangement.spacedBy(12.dp)) {
            MintButton("返回",action=close)
            PixelText(if(showTitle)title else mintText("游戏详情"),18,ink,Modifier.weight(1f),strong=true,literal=true)
            if (inlineAction) Box(Modifier.width(252.dp)) { footer() }
        }
        Column(Modifier.weight(1f).fillMaxWidth().verticalScroll(scroll),
            verticalArrangement=Arrangement.spacedBy(14.dp),content=body)
        if (!inlineAction) Box(Modifier.fillMaxWidth().padding(bottom=10.dp)){footer()}
    }
}

@Composable
internal fun Picks(title:String, games:List<Entry>,open:(Entry)->Unit) {
    if(games.isEmpty())return
    Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(8.dp)){
        MintIcon("star",accent,18)
        if(!com.jdjy.theme.WordArt(title,27)) PixelText(title,18,ink,strong=true)
    }
    BoxWithConstraints(Modifier.fillMaxWidth()) {
        val cardWidth = ((maxWidth - 50.dp) / 6).coerceIn(144.dp, 300.dp)
        androidx.compose.foundation.lazy.LazyRow(horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            items(games.size,key={games[it].id}) { i ->
                Box(Modifier.width(cardWidth)){ StoreCard(games[i]){ open(games[i]) } }
            }
        }
    }
}

@Composable
internal fun StoreDetail(game:Entry,entries:List<Entry>,likes:Set<String>,toggle:()->Unit,
                         open:(Entry)->Unit,close:()->Unit) {
    val liked=game.id in likes
    val picks=remember(game,entries,likes) { recommendations(game,entries,likes) }
    GameDetailPage(game.title,close,{
        Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)) {
            MintButton(if(liked)"已点赞" else "点赞",icon="star",fill=if(liked)mint else panel,action=toggle)
            Box(Modifier.weight(1f).plate(butter).height(48.dp),contentAlignment=Alignment.Center){
                PixelText("敬请期待",16,deep,strong=true)
            }
        }
    }) {
        BoxWithConstraints(Modifier.fillMaxWidth()){
            val wide=maxWidth>=600.dp
            val cover:@Composable ()->Unit={
                Box(Modifier.plate(panel).padding(3.dp)){
                    ArcadeImage("game"+game.art,Modifier.fillMaxWidth().aspectRatio(1.5f))
                }
            }
            val metadata:@Composable ()->Unit={
                Column(verticalArrangement=Arrangement.spacedBy(9.dp)){
                    Label(game.title,22,ink,true,literal=true)
                    Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(10.dp)){
                        PixelText(game.system,14,deep,Modifier.plate(mint).padding(horizontal=10.dp,vertical=5.dp),true)
                        PixelText(game.genre,15,sub,Modifier.weight(1f))
                        PixelText(mintText("推荐")+" "+game.score,16,accent,strong=true)
                    }
                    Label(mintText("演示数据")+"  ·  "+mintText("下载")+" ${game.downloads}  ·  ♥ ${game.likes+if(liked)1 else 0}",13,sub)
                    Spacer(Modifier.height(3.dp))
                    Label("游戏介绍",18,ink,true)
                    Label(game.story,16,ink,literal=true)
                    ConsolePanel {
                        Label("小编点评",16,accent,true)
                        Label(game.review,15,ink,literal=true)
                    }
                }
            }
            if(wide) Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(22.dp)){
                Box(Modifier.weight(.42f)){cover()}
                Box(Modifier.weight(.58f)){metadata()}
            } else Column(verticalArrangement=Arrangement.spacedBy(12.dp)){cover();metadata()}
        }
        Picks("猜你喜欢",picks.first,open)
        Picks("热门游戏",picks.second,open)
        Spacer(Modifier.height(4.dp))
    }
}

@Composable
private fun HardwareIcon(i:Int) {
    if(com.jdjy.theme.Art(systems[i].lowercase(),Modifier.size(46.dp,30.dp))) return
    val edge=Color(0xff192b42)
    val body=listOf(0xffaf91ff,0xffeafbff,0xff657991,0xff4658a0,0xffed6968,0xffc5cfd9,0xffaaa7d4)[i].let { Color(it) }
    val style=palette
    val paper=if(style.pixel) Color(0xffe9ebe4) else style.trim
    val red=Color(0xffff546a)
    val glass=style.key
    Canvas(Modifier.size(42.dp,27.dp)) {
        val u=size.width/28f
        fun block(x:Int,y:Int,w:Int,h:Int,c:Color=edge) {
            val xy=androidx.compose.ui.geometry.Offset(x*u,y*u)
            val sz=androidx.compose.ui.geometry.Size(w*u,h*u)
            if(!style.pixel && c==red && w==h) drawCircle(style.key,w*u/2,xy+androidx.compose.ui.geometry.Offset(w*u/2,h*u/2))
            else if(style.pixel) drawRect(c,xy,sz)
            else drawRoundRect(if(c==body) style.trim else c,xy,sz,androidx.compose.ui.geometry.CornerRadius(minOf(w,h)*u*.18f))
        }
        fun case(x:Int,y:Int,w:Int,h:Int,c:Color) {
            if(!style.pixel) {
                val r=minOf(w,h)*u*.24f
                val xy=androidx.compose.ui.geometry.Offset(x*u,y*u)
                drawRoundRect(style.frame,xy,androidx.compose.ui.geometry.Size(w*u,h*u),androidx.compose.ui.geometry.CornerRadius(r))
                drawRoundRect(androidx.compose.ui.graphics.Brush.verticalGradient(listOf(Color.White,style.trim,Color(0xff76808c)),
                    startY=y*u,endY=(y+h)*u),xy+androidx.compose.ui.geometry.Offset(u,u),
                    androidx.compose.ui.geometry.Size((w-2)*u,(h-2)*u),androidx.compose.ui.geometry.CornerRadius(r-u))
                return
            }
            block(x+1,y,w-2,h);block(x,y+1,w,h-2);block(x+1,y+1,w-2,h-2,c)
        }
        fun pad(x:Int,y:Int){block(x+1,y,2,4);block(x,y+1,4,2)}
        when(i) {
            0,2 -> {
                case(1,3,26,12,body)
                block(7,4,14,10);block(8,5,12,8,glass);block(9,6,6,1,paper)
                pad(2,7);block(22,9,2,2,red);block(24,7,2,2,red)
                if(i==0) block(6,15,16,1)
                else block(3,12,3,1,paper)
            }
            1 -> {
                case(5,0,18,9,paper);case(4,8,20,10,paper)
                for(y in listOf(2,10)){ block(10,y-1,8,8);block(11,y,6,6,glass) }
                pad(5,11);block(19,13,2,2,red);block(21,11,2,2,red)
            }
            3 -> {
                case(2,5,24,10,body);block(1,11,26,3);block(4,7,14,2);block(21,7,3,1,glass)
                for(x in 4..18 step 2)block(x,12,1,1,body)
                block(21,12,2,1,red)
            }
            4 -> {
                case(2,3,24,13,paper);block(3,10,22,4,body);block(7,4,14,5);block(8,5,12,2,body)
                block(7,11,3,2);block(18,11,3,2)
            }
            5 -> {
                case(3,2,22,14,body);case(8,3,12,11,paper)
                block(5,10,2,2);block(21,10,2,2);block(5,6,2,2,glass)
                block(12,7,4,3,red)
            }
            else -> {
                case(2,3,24,12,paper);block(8,4,12,10,body);block(9,5,10,2)
                block(5,8,2,4,body);block(21,8,2,4,body);block(10,11,8,2)
                block(21,5,2,2,red)
            }
        }
    }
}
