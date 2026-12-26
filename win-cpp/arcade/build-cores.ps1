#requires -Version 7.3
param([string[]]$Platforms=@('NES','NDS','SFC','PSX','PSP','PS2','PS3'),[int]$Jobs=5,[switch]$NoPackage,[string]$Output='E:\Soda')
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
$r=[IO.Path]::GetFullPath("$PSScriptRoot/../build/cores").Replace('\','/')
New-Item -ItemType Directory -Force $r|Out-Null
$defs=Get-Content "$PSScriptRoot/sources.json" -Raw|ConvertFrom-Json -AsHashtable
function Get-PinnedSource($folder,$repo,$commit){
    if(!(Test-Path "$folder/.git")){
        git init $folder
        git -C $folder remote add origin $repo
        git -C $folder fetch --depth 1 origin $commit
        git -C $folder checkout --detach $commit
    }
    if((git -C $folder rev-parse HEAD) -ne $commit){throw "请先备份并移走旧源码目录 $folder"}
}
function Update-Source($path,$from,$to){
    $file=Get-Item $path
    $a=[IO.File]::ReadAllText($file.FullName)
    if($a.Contains($to)){return}
    if(!$a.Contains($from)){throw "无法应用补丁 $path"}
    [IO.File]::WriteAllText($file.FullName,$a.Replace($from,$to))
}
function Invoke-CoreBuild($id){
    $item=$defs[$id]
    if(!$item){throw "未知平台 $id"}
    $dir=$item.folder
    Get-PinnedSource $dir $item.repo $item.commit
    if($id -in 'PS2','PS3','PSP'){
        git -C $dir submodule update --init --recursive --depth 1 --jobs 4
    }
    if($id -eq 'SFC'){
        Update-Source bsnes/bsnes/gb/Core/gb.c 'vasprintf(&string, fmt, args);' 'va_list copy; va_copy(copy,args); int n=vsnprintf(NULL,0,fmt,copy); va_end(copy); if(n>=0 && (string=malloc((size_t)n+1))) vsnprintf(string,(size_t)n+1,fmt,args);'
    }
    $env:CHERE_INVOKING='1'
    if($id -in 'NES','SFC','NDS','PSX'){
        $env:MSYSTEM='MINGW64'
        $flag=if($id -in 'NES','PSX'){'-f Makefile.libretro'}else{''}
        & C:/msys64/usr/bin/bash.exe -lc ('export PATH="$PWD/usr/bin:$PATH"; cd '+$dir+' && make -j'+$Jobs+' '+$flag+' platform=win')
    }elseif($id -in 'PSP','PS2'){
        if($id -eq 'PSP'){
            Update-Source psp/Common/CMakeLists.txt 'Render/Text/draw_text_uwp.cpp' '# Desktop libretro target omits UWP text'
            $flags='-DLIBRETRO=ON -DUSE_SYSTEM_FFMPEG=OFF'
            $target='ppsspp_libretro'
        }else{
            Update-Source ps2/Source/gs/GSHandler.cpp 'Flip();' 'Flip(FLIP_FLAG_FORCE);'
            Update-Source ps2/deps/Framework/src/PathUtils.cpp '#if WINAPI_FAMILY_ONE_PARTITION(WINAPI_FAMILY, WINAPI_PARTITION_APP)' '#if 0 // desktop'
            $flags='-DBUILD_PLAY=OFF -DBUILD_LIBRETRO_CORE=ON -DBUILD_TESTS=OFF'
            $target='play_libretro'
        }
        $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        $tools="$vs/Common7/IDE/CommonExtensions/Microsoft/CMake"
        $env:Path="$tools/CMake/bin;$tools/Ninja;"+(($env:Path -split ';'|Where-Object {$_ -notmatch 'msys64'}) -join ';')
        $dev=Join-Path $vs 'Common7/Tools/VsDevCmd.bat'
        $command="call ""$dev"" -arch=x64 -host_arch=x64 && cmake --fresh -S $dir -B build-$dir -G Ninja -DCMAKE_BUILD_TYPE=Release $flags -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-$dir --target $target -j$Jobs"
        & cmd.exe /d /c $command
    }else{
        Get-PinnedSource ffmpeg-src https://github.com/FFmpeg/FFmpeg.git 186ab6ca57c2c0cde23160e25fe0abcd7b61e190
        if(!(Test-Path 'clang64/bin/clang.exe')){
            New-Item -ItemType Junction -Path clang64 -Target C:/msys64/clang64|Out-Null
        }
        $env:MSYSTEM='CLANG64'
        if(!(Test-Path 'ffmpeg-static/lib/libavcodec.a')){
            & C:/msys64/usr/bin/bash.exe -lc 'export PATH="$PWD/clang64/bin:$PWD/usr/bin:$PATH";cd ffmpeg-src && ./configure --prefix="$(cygpath -m "$PWD")/../ffmpeg-static" --cc=clang --cxx=clang++ --enable-static --disable-shared --disable-autodetect --disable-programs --disable-doc --disable-avdevice --disable-network --disable-encoders --disable-muxers --disable-filters --disable-avfilter --disable-debug --disable-x86asm && make -j4 && make install'
        }
        $env:Path="$r/clang64/bin;C:/Program Files/Git/cmd;C:/Windows/System32;C:/Windows"
        $env:CC='clang'
        $env:CXX='clang++'
        $p="$r/clang64"
        $ff="$r/ffmpeg-static"
        $libs="$ff/lib/libavformat.a;$ff/lib/libavcodec.a;$ff/lib/libswscale.a;$ff/lib/libswresample.a;$ff/lib/libavutil.a;ws2_32;bcrypt;secur32;mfuuid;strmiids;ole32;user32"; $env:PKG_CONFIG_PATH="$p/lib/pkgconfig"
        cmake -S ps3 -B build-ps3 -G Ninja -DBUILD_LIBRETRO_CORE_ONLY=ON -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$p" -DUSE_NATIVE_INSTRUCTIONS=OFF -DUSE_PRECOMPILED_HEADERS=OFF -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -DCMAKE_MODULE_LINKER_FLAGS=-fuse-ld=lld -DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld -DCMAKE_AR="$p/bin/llvm-ar.exe" -DCMAKE_RANLIB="$p/bin/llvm-ranlib.exe" -DUSE_SYSTEM_CURL=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -Dprotobuf_FORCE_FETCH_DEPENDENCIES=ON -DUSE_FAUDIO=OFF -DUSE_SDL=OFF -DUSE_SYSTEM_FFMPEG=ON -DFFMPEG_INCLUDE_DIR="$ff/include" "-DFFMPEG_LIBRARIES=$libs" -DUSE_SYSTEM_OPENCV=ON -DUSE_SYSTEM_OPENAL=OFF -DUSE_DISCORD_RPC=OFF -DUSE_LTO=OFF -DOpenGL_GL_PREFERENCE=LEGACY -DWITH_LLVM=ON -DBUILD_LLVM=OFF -DLLVM_DIR="$p/lib/cmake/llvm" -DVulkan_LIBRARY="$p/lib/libvulkan-1.dll.a" -DSTATIC_LINK_LLVM=ON "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
        ninja -C build-ps3 -j $Jobs rpcs3_libretro
        $ErrorActionPreference='Stop'
        $runtime='ps3-runtime'
        New-Item -ItemType Directory -Force $runtime|Out-Null
        $seen=@{'rpcs3_libretro.dll'=$true}
        function Copy-CoreDependencies($path){
            foreach($line in (& clang64/bin/llvm-objdump.exe -p $path|Select-String 'DLL Name:')){
                $dll=($line.Line -split ': ')[1].Trim()
                if($seen[$dll]){continue}
                $seen[$dll]=$true
                if(Test-Path "clang64/bin/$dll"){
                    Copy-Item "clang64/bin/$dll" $runtime
                    Copy-CoreDependencies "$runtime/$dll"
                }elseif(!(Test-Path "$env:windir/System32/$dll") -and $dll -notlike 'api-ms-*'){throw $dll}
            }
        }
        Copy-CoreDependencies build-ps3/bin/rpcs3_libretro.dll
        Get-ChildItem $runtime|Select-Object Name,Length
    }
    if(!(Test-Path $item.dll)){throw "未生成 $($item.dll)"}
}
$before=Get-ChildItem Env:
Push-Location $r
try {
    foreach($id in $Platforms){
        try{Invoke-CoreBuild $id}finally{
            foreach($name in 'PATH','CC','CXX','PKG_CONFIG_PATH','MSYSTEM','CHERE_INVOKING'){
                [Environment]::SetEnvironmentVariable($name,($before|Where-Object Name -eq $name).Value)
            }
        }
    }
}finally{Pop-Location}
if(!$NoPackage){& "$PSScriptRoot/pack-cores.ps1" -Platforms $Platforms -Output $Output}
