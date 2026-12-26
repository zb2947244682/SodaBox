param([string]$Source,[string]$Destination)
# Package the Android pixel vector into PNG-backed Windows icon frames.
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$xml = [xml](Get-Content -LiteralPath $Source -Raw -Encoding UTF8)
$frames=@(16,24,32,36,48,64,72,96,128,256)
$stream=[IO.MemoryStream]::new()
$writer=[IO.BinaryWriter]::new($stream)
$writer.Write([uint16]0)
$writer.Write([uint16]1)
$writer.Write([uint16]$frames.Count)
$offset=6+16*$frames.Count
foreach($size in $frames){
    $bitmap=[Drawing.Bitmap]::new($size,$size)
    $g=[Drawing.Graphics]::FromImage($bitmap)
    $g.ScaleTransform($size/36.0,$size/36.0)
    foreach($layer in $xml.vector.path){
        $brush=[Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml($layer.fillColor))
        $shape=[Drawing.Drawing2D.GraphicsPath]::new()
        foreach($token in [regex]::Matches($layer.pathData,'M\d+,\d+|[hv]-?\d+|z')){
            $arg=$token.Value.Substring(1)
            switch -CaseSensitive ($token.Value[0]){
                'M' { $shape.StartFigure();$x,$y=[int[]]($arg.Split(',')) }
                'h' { $shape.AddLine($x,$y,($x+[int]$arg),$y);$x+=[int]$arg }
                'v' { $shape.AddLine($x,$y,$x,($y+[int]$arg));$y+=[int]$arg }
                'z' { $shape.CloseFigure() }
            }
        }
        $g.FillPath($brush,$shape)
        $shape.Dispose()
        $brush.Dispose()
    }
    $g.Dispose()
    $png=[IO.MemoryStream]::new()
    $bitmap.Save($png,[Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
    $writer.Write([byte]($size%256))
    $writer.Write([byte]($size%256))
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]32)
    $writer.Write([uint32]$png.Length)
    $writer.Write([uint32]$offset)
    $table=$stream.Position
    $stream.Position=$offset
    $writer.Write($png.ToArray())
    $offset+=$png.Length
    $stream.Position=$table
    $png.Dispose()
}
[IO.File]::WriteAllBytes($Destination,$stream.ToArray())
$writer.Dispose()
$stream.Dispose()
