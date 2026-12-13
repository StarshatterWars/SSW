# Run from the SSW project root before importing the static MWR displays.
$root='ArtSource/UI/Orion/MWR'
New-Item -ItemType Directory -Path $root -Force | Out-Null
$i=0
foreach($title in 'BLACKJACK','VIDEO POKER','BINGO','DICE SLOTS','SLOTS'){
    $i++
    $id=$title.Replace(' ','')
    $motif=@('21','A K Q J','B  1  7','6  6  6','7  7  7')[$i-1]
    magick -size 1024x576 gradient:'#183853-#061424' -font Content/Font/SERPNTB.TTF -fill '#6bcced' -draw 'polygon 40,40 410,40 396,46 40,46 polygon 984,40 614,40 628,46 984,46 rectangle 40,516 984,520' -gravity Center -pointsize 42 -annotate +0-187 'ALLIANCE MWR' -fill '#97d8f7' -pointsize 138 -annotate +0-55 $motif -fill '#e7f6ff' -pointsize 94 -annotate +0+75 $title -fill '#84bad2' -pointsize 32 -annotate +0+179 "TCS ORION   /   CV-6      +      STATION 0$i" -depth 8 "PNG24:$root/T_MWR_$id.png"
    if($LASTEXITCODE){throw $title}
}
