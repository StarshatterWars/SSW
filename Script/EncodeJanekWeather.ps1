param([string]$ff='ffmpeg')
$ErrorActionPreference='Stop'
Push-Location (Join-Path $PSScriptRoot '../Saved/JanekWeather')
try {
if ((Get-ChildItem -Filter '????.png').Count -ne 192) {throw 'Expected 192 Unreal captures'}
$vf="pad=1706:960:746:0:black,drawbox=x=80:y=214:w=68:h=5:color=0x62d5ff:t=fill,drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf':text='SSW     /     PLANETARY WEATHER':x=80:y=250:fontsize=25:fontcolor=0x8fcbec,drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf':text='JANEK':x=75:y=323:fontsize=135:fontcolor=0xecf6ff,drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf':text='JANUS SYSTEM     /     CLASS M':x=80:y=484:fontsize=28:fontcolor=0x9daec0,drawbox=x=80:y=571:w=490:h=2:color=0x243544:t=fill,drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf':text='T + %{eif\:floor(n/4)\:d\:2}h  %{eif\:mod(n\,4)*15\:d\:2}m':x=80:y=611:fontsize=49:fontcolor=0x62d5ff,drawtext=fontfile='C\:/Windows/Fonts/bahnschrift.ttf':text='48 hours   /   21 600x   /   fixed sunlight':x=80:y=701:fontsize=24:fontcolor=0x9daec0"
& $ff -hide_banner -loglevel error -y -framerate 24 -i '%04d.png' -vf $vf -frames:v 192 -threads 3 -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart ../JanekWeather.mp4
if($LASTEXITCODE -eq 0){& $ff -hide_banner -loglevel error -y -ss 2 -i ../JanekWeather.mp4 -vf scale=854:480 -frames:v 1 ../JanekDemo.png}
if ($LASTEXITCODE -ne 0) {throw 'FFmpeg failed'}
} finally { Pop-Location }
