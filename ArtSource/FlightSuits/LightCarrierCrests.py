"""Procedural 512px embroidered unit textures for the four CVL groups."""
from pathlib import Path
import csv, json, math
base=Path(__file__).resolve().parent
root=base/'Insignia'
oob=base.parents[1]/'Content/GameData/Campaigns/OOB'
motifs={'Mentor':'book','Lodestar':'compass','Lantern':'lamp','Fairlead':'anchor',
        'Orison':'wings','Halberd':'axe','Shearwater':'bird','Northwake':'wake',
        'Varkesh':'crown','Tir Saren':'sword','Kesh Nar':'sun','Ves Kora':'moon',
        'Tir Varen':'eagle','Ish Var':'shield','Tal Venn':'spears','Sul Kareth':'eye'}
def ships():
    for file,side,labels in [('Alliance','Alliance',('CVL','CA','DD','FF')),('Hegemony','Marakan',('FCL','BC','WC','ES'))]:
        for group in json.loads((oob/(file+'.json')).read_bytes()):
            if group['Name'] not in ('Mentor','Orison','Varkesh','Tir Varen'):continue
            for u in group['Unit']:
                name,num,role=u['UnitName'],u['UnitRegnum'],u['UnitClass']
                prefix=labels[('Carrier','Cruiser','Destroyer','Frigate').index(role)]
                yield [side,name,role,num,u['UnitDesign'],side+'_'+name.replace(' ','_')+'_'+num+'.png',group['Row']],prefix+'-'+num

def bake(row,reg):
    import numpy as np
    from PIL import Image,ImageDraw,ImageFont
    side,name,role,num,design,path,group=row
    red=side=='Marakan'
    navy,field,edge,gold=('#27131e','#651f2c','#c86b38','#ffe2a4') if red else ('#0c1c33','#1e4365','#68a0ca','#ffedc4')
    im=Image.new('RGB',(512,512),navy)
    d=ImageDraw.Draw(im)
    def disc(x,y,r,c):d.ellipse((256+x-r,256+y-r,256+x+r,256+y+r),fill=c)
    def poly(pts,c=gold):d.polygon([(256+x,256+y) for x,y in pts],fill=c)
    def pair(pts,c=gold):
        for s in [-1,1]:poly([(s*x,y) for x,y in pts],c)
    def star(x,y,r,n=4,c=gold,rot=0):
        poly([(x+t*math.sin(rot+i*math.pi/n),y-t*math.cos(rot+i*math.pi/n)) for i in range(n*2) for t in [r if i%2==0 else r*.29]],c)
    for r,c in [(252,edge),(224,gold),(220,navy),(163,edge),(157,field),(141,navy)]:disc(0,0,r,c)
    for s in [-1,1]:star(s*192,0,14,4)
    def arc(text,top):
        count=len(text)
        step=min(.205,2.57/count)
        font=ImageFont.truetype('C:/Windows/Fonts/arialbd.ttf',min(38,int(206*step)))
        for j,ch in enumerate(text):
            a=(j-(count-1)/2)*step
            tile=Image.new('RGBA',(72,72))
            ImageDraw.Draw(tile).text((36,36),ch,font=font,fill=gold,anchor='mm')
            sign=1 if top else -1
            tile=tile.rotate(-sign*math.degrees(a),resample=Image.Resampling.BICUBIC)
            im.paste(tile,(round(220+192*math.sin(a)),round(220-sign*192*math.cos(a))),tile)
    arc(name.upper(),True);arc(side.upper()+'  '+reg,False)
    k=motifs[name]
    if k in ('book','wings','eagle','bird'):
        if k=='book':
            pair([(2,33),(47,11),(105,6),(105,65),(53,68),(2,89)])
            pair([(9,61),(57,43),(95,39),(95,45),(57,49),(9,68)],field)
            star(0,-48,61,5)
        else:
            for i in range(3):
                h=-101+34*i if k=='eagle' else -68+i*33
                pair([(6,15+i*17),(76,h+17),(121-i*12,h),(85-i*9,h+37),(8,40+i*17)],gold if i!=1 else edge)
            if k=='bird':pair([(0,-13),(32,71),(0,54)],gold)
            else:star(0,-37,59,6 if red else 4)
    elif k in ('compass','sun','moon','eye'):
        if k=='eye':
            pair([(0,-67),(122,0),(0,67)],edge);pair([(0,-43),(99,0),(0,43)],navy)
        if k!='moon':star(0,0,120 if k!='eye' else 42,12 if k=='sun' else 4)
        if k=='compass':star(0,0,86,4,edge,.7854)
        disc(0,0,83 if k=='moon' else 32,gold)
        if k=='moon':disc(32,-22,76,navy);star(39,-21,45,6,edge)
        else:disc(0,0,17,field)
    elif k=='lamp':
        for i in [-1,1]:poly([(-51,49*i),(51,49*i),(32,75*i),(-32,75*i)])
        star(0,0,44,6);pair([(52,0),(126,-29),(126,29)],edge)
    elif k=='anchor':
        disc(0,-77,28,gold);disc(0,-77,14,navy)
        pair([(0,-54),(11,-54),(11,59),(74,29),(60,21),(111,-9),(98,49),(89,40),(0,95)])
        d.rectangle((199,218,313,232),fill=edge)
    elif k=='wake':
        star(0,-45,73)
        for y in (12,49):pair([(0,y),(109,y+24),(81,y+40),(0,y+21)],edge if y==49 else gold)
    elif k in ('crown','shield'):
        pair([(0,-98),(37,-32),(103,-75),(77,45),(0,98 if k=='shield' else 45)])
        star(0,1,45,6,navy)
        if k=='crown':d.rectangle((181,312,331,327),fill=edge)
    else:
        for s in ([-1,1] if k=='spears' else [0]):
            poly([(x+s*y*.63,y) for x,y in [(0,-119),(22,-57),(9,-66),(9,99),(-9,99),(-9,-66),(-22,-57)]])
        if k=='axe':poly([(5,-70),(65,-64),(86,-94),(98,0),(57,-19),(5,-21)],edge)
        if k=='sword':pair([(0,17),(88,2),(69,30),(0,35)],edge)
    y,x=np.mgrid[-256:256,-256:256]
    r=np.hypot(x,y)
    grain=np.where((r>224)&(r<252),.17*np.sin(196*np.arctan2(y,x)),.068*np.sin(1.55*x+y)*np.cos(1.6*y-x))
    out=Image.fromarray((np.asarray(im)*(1+grain[:,:,None])).clip(0,255).astype('uint8'))
    out.putalpha(Image.fromarray((np.clip(252.5-r,0,1)*255).astype('uint8')))
    out.save(root/'Ships'/path)

if __name__=='__main__':
    rows=list(ships())
    assert len(rows)==len(motifs)==len({r[1] for r,_ in rows})
    for row,reg in rows:bake(row,reg)
    for target,items,col in [(root/'Ships/Index.csv',[r for r,_ in rows],1),
        (root/'HullNumbers.csv',[[r[0],r[6],r[1],r[2],r[4],'',r[3],reg] for r,reg in rows],2)]:
        existing={r[col] for r in csv.reader(target.read_text(encoding='utf-8-sig').splitlines())}
        with target.open('a',newline='',encoding='utf8') as f:
            csv.writer(f,lineterminator='\n').writerows(r for r in items if r[col] not in existing)
    print('Baked',len(rows),'ship emblems')
