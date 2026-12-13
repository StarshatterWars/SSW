from pathlib import Path
import math,subprocess
root=Path(__file__).resolve().parents[1]/'ArtSource/UI/Orion'
root.mkdir(parents=True,exist_ok=True)
navy,steel,dark,gold='#3c6388','#d1e5ef','#142637','#f6ac48'
def badge(name):
    elements=['<svg xmlns="http://www.w3.org/2000/svg" width="2048" height="2048" viewBox="-2 -2 104 104">']
    def inlay(mat,pts):
        if len(elements)>4:pts=[(50+(x-50)*.84,50+(y-50)*.84) for x,y in pts]
        points=' '.join(f'{x:.3f},{y:.3f}' for x,y in pts)
        elements.append(f'<polygon fill="{mat}" points="{points}"/>')
    rim=[(50,0),(96,11),(94,52),(86,72),(70,89),(50,100),(30,89),(14,72),(6,52),(4,11)]
    for mat,scale in ((navy,1),(steel,.955),(navy,.915),(dark,.85)):
        inlay(mat,[(50+(x-50)*scale,50+(y-50)*scale) for x,y in rim])
    if name=='Stallions':
        inlay(gold,[(67,29),(44,19),(12,26),(39,30),(9,40),(33,39),(13,55),(41,47),(30,72),(61,55)])
        inlay(steel,[(20,80),(30,60),(52,35),(31,35),(56,25),(53,13),(65,25),(71,17),(70,32),(89,52),(84,62),(75,61),(64,52),(54,52),(43,67),(42,84)])
        inlay(dark,[(40,64),(51,43),(66,50),(54,49)])
        inlay(navy,[(63,33),(71,37),(68,40)])
        inlay(dark,[(80,52),(85,53),(82,56)])
    elif name=='Avengers':
        for a,b in [(26,148),(174,268),(286,353)]:
            inlay(steel,[(50+rad*math.cos(math.radians(i)),49+rad*math.sin(math.radians(i))) for rad,seq in ((33,range(a,b+1)),(29,range(b,a-1,-1))) for i in seq])
        inlay(steel,[(18,76),(50,10),(82,76),(65,69),(50,37),(35,69)])
        inlay(gold,[(12,43),(50,55),(88,43),(50,68)])
        inlay(steel,[(45,72),(50,75),(55,72),(50,90)])
    elif name=='Warbirds':
        for sign in (-1,1):
            inlay(steel,[(50+sign*x,y) for x,y in [(0,43),(20,28),(41,19),(35,34),(18,42),(34,38),(26,50),(14,52),(26,53),(9,68),(0,64)]])
        inlay(navy,[(30,46),(50,37),(70,46),(57,66),(50,71),(43,66)])
        inlay(steel,[(31,43),(49,49),(67,44),(59,58),(52,63),(46,61)])
        inlay(dark,[(35,49),(50,55),(63,48),(56,58),(45,58)])
        inlay(gold,[(43,64),(50,56),(57,64),(50,80),(51,67)])
    else:
        for sign in (-1,1):
            for k in range(3):
                inlay(steel,[(50+sign*x,y+k*11) for x,y in [(2,59),(27-k*5,40),(41-k*5,39),(9,65)]])
        inlay(gold,[(50+rad*math.sin(i*math.pi/5),35-rad*math.cos(i*math.pi/5)) for i in range(10) for rad in [24 if i%2==0 else 10.8]])
        inlay(gold,[(46,68),(50,63),(54,68),(50,88)])

    elements.append('</svg>')
    path=root/f'T_Orion{name}.svg'
    path.write_text(chr(10).join(elements)+chr(10),encoding='utf8')
    subprocess.run(['magick','-background','none',str(path),'PNG32:'+str(path.with_suffix('.png'))],check=True)
for squadron in ('Stallions','Avengers','Warbirds','Starlifters'):
    badge(squadron)
