param([string]$ff='ffmpeg', [switch]$DayNight)
$ErrorActionPreference='Stop'
$folder=if ($DayNight) {'../Saved/JanekTwoDays'} else {'../Saved/JanekLinkedIn'}
$output=if ($DayNight) {'../Janek-Two-Days-LinkedIn.mp4'} else {'../Janek-LinkedIn.mp4'}
Push-Location (Join-Path $PSScriptRoot $folder)
try {
    $music='../../ArtSource/Audio/Music/Intro/SSW_Intro_FirstWatch.wav'
    if ((Get-ChildItem -Filter '????.png').Count -ne 864) {throw 'Expected 864 Unreal captures'}
    $font="drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf'"
    $vf=@(
        "scale=1080:1080:flags=lanczos,format=gbrp,colorchannelmixer=rr=1.01:gg=1.02:bb=1.03,pad=1080:1350:0:116:black"
        "drawbox=x=69:y=67:w=44:h=6:color=0x61d7fc:t=fill"
        "${font}:text='STARSHATTER WARS':fontsize=32:x=133:y=58:fontcolor=0x87daff"
        "${font}:text='UNREAL ENGINE 5':fontsize=27:x=w-tw-70:y=61:fontcolor=0xacc4d6"
        "${font}:text='48 hours on Janek':fontsize=76:x=65:y=114:fontcolor=0xf6faff"
        "drawtext=fontfile='C\:/Windows/Fonts/consolab.ttf':text='T+%{eif\:floor(n/18)\:d\:2}h %{eif\:floor(mod(n\,18)*60/18)\:d\:2}m':fontsize=39:x=w-tw-67:y=136:fontcolor=0x63d9ff"
        "drawbox=x=70:y=1139:w=940:h=3:color=0x263848:t=fill"
        "drawtext=fontfile='C\:/Windows/Fonts/consolab.ttf':text='|':fontsize=30:x=62+940*n/863:y=1126:fontcolor=0x66dfff"
    )
    $lines=@(
        'Watch the storm fronts move'
        'across a planet in Starshatter Wars.'
        'The camera and sunlight stay fixed.'
        'Only the weather changes.'
        'Pressure drives the wind.'
        'Planetary rotation bends its path.'
        'The wind carries moisture,'
        'shaping the cloud bands you see.'
        'The same storms affect pilots below.'
        'In heavy weather, visibility drops.'
        'Starshatter Wars'
        'starshatterwars.com'
    )
    if ($DayNight) {
        $vf[4]=$vf[4].Replace('48 hours on Janek','Two days on Janek').Replace('fontsize=76','fontsize=68')
        $vf[5]="drawtext=fontfile='C\:/Windows/Fonts/consolab.ttf':text='LOCAL  %{eif\:mod(12+floor(n/18)\,24)\:d\:2}\:%{eif\:floor(mod(n\,18)*60/18)\:d\:2}':fontsize=36:x=w-tw-68:y=133:fontcolor=0x63d9ff"
        $lines=@(
            'Watch two sunsets and two sunrises'
            'from the same point above Janek.'
            'A solar day on Janek lasts'
            'just over 20 Earth hours.'
            'As sunlight returns, watch how'
            'the storm fronts have shifted.'
            'With a 15-degree tilt, the north pole'
            'stays sunlit in northern summer.'
            'Below the clouds, pilots lose'
            'visibility in heavy weather.'
            'Starshatter Wars'
            'starshatterwars.com'
        )
    }
    for ($i=0; $i -lt 6; ++$i) {
        $a=$i*6
        $b=$a+6
        $alpha="min(1,min((t-$a)*5,($b-t)*5))"
        if ($i -eq 0) {$alpha="min(1,($b-t)*5)"}
        if ($i -eq 5) {$alpha="min(1,(t-$a)*5)"}
        foreach ($j in 0,1) {
            $label=$lines[2*$i+$j]
            $color=if ($i -eq 5 -and $j -eq 1) {'0x69daff'} else {'0xf1f6fc'}
            $vf+="${font}:text='$label':fontsize=46:x=(w-tw)/2:y=$(1175+57*$j):fontcolor=${color}:alpha='$alpha':enable='between(t,$a,$b)'"
        }
    }
    $vf+="scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709"
    $filter=($vf -join ',')
    & $ff -hide_banner -loglevel error -filter_threads 2 -y -framerate 24 -i '%04d.png' -i $music -t 36 -vf $filter -af 'atrim=duration=36,afade=t=in:d=0.6,afade=t=out:st=32.5:d=3.5,loudnorm=I=-16:TP=-1.8:LRA=10,aresample=48000' -c:a aac -b:a 192k -threads 3 -c:v libx264 -crf 16 -preset medium -color_primaries bt709 -color_trc bt709 -colorspace bt709 -movflags +faststart $output
    if ($LASTEXITCODE -ne 0) {throw 'FFmpeg failed'}
} finally { Pop-Location }
