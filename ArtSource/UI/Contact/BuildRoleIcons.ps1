# Build self-contained vector contact icons with the original untouched hull as a layer.
$ErrorActionPreference='Stop'
$dir=$PSScriptRoot
$marks=Get-Content "$dir/../../../Source/StarshatterWars/Actors/ContactRoleBadge.h" -Raw
$roles=[regex]::Matches($marks,'\{TEXT\("([a-zA-Z0-9]+)"\),TEXT\("(.)"\),FColor\((\d+),(\d+),(\d+)\),0b([01]{15})\}')
if(!$roles.Count){throw 'Role table missing'}
foreach($role in $roles){
    $m=$role.Groups
    $name=$m[1].Value
    $color=($m[3..5] | ForEach-Object {$_.Value}) -join ','
    $cells=foreach($i in 0..14){
        if($m[6].Value[$i] -eq '1'){
            $x=216+($i%3)*8
            $y=208+[math]::Floor($i/3)*8
            "<rect x='$x' y='$y' width='8' height='8'/>"
        }
    }
    foreach($prefix in @('','List_')){
        $stem=$prefix+$name
        $bits=[Convert]::ToBase64String([IO.File]::ReadAllBytes("$dir/$stem.png"))
        $svg=@"
<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="256" height="256" viewBox="0 0 256 256">
<title>$name ($($m[2].Value))</title>
<image width="256" height="256" xlink:href="data:image/png;base64,$bits"/>
<rect x="198" y="198" width="58" height="58" fill="#091320"/>
<rect x="200" y="200" width="56" height="56" fill="rgb($color)"/>
<g fill="white">$($cells -join '')</g>
</svg>
"@
        [IO.File]::WriteAllText("$dir/$stem.svg",$svg)
    }
}
