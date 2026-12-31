"""Make source-only patches for named vessels, flight groups and career guilds."""
import csv, hashlib, json, math, re
from functools import lru_cache
from PIL import Image, ImageDraw, ImageFont
import numpy as np
from SquadronRoll import PROJECT,BASE,roll

ROOT=BASE/'Insignia'
DATA=PROJECT/'Content/GameData'
COLORS={'Alliance':('#111d36','#598dc2'),'Marakan':('#360e18','#cf4d2b'),
        'Dantari':('#302118','#c59140'),'Pirate':('#1c1c27','#ad3233'),
        'Solus':('#0e3036','#4ebba2'),'Zolons':('#261a36','#bb75ca'),
        'Haiche':('#242222','#ba8f5a'),'Silessia':('#242b30','#7fa19a')}
CLASS={'Carrier':'CV','Cruiser':'CA','Destroyer':'DD','Frigate':'FF','Freighter':'AK','Cargo':'AK'}
def read(path):return json.loads(path.read_text(encoding='utf-8-sig'))
def stem(s):return re.sub('[^A-Za-z0-9]+','_',s).strip('_')
@lru_cache(None)
def font(n):return ImageFont.truetype('arialbd.ttf',n)
@lru_cache(512)
def glyph(n,ch,a):
    t=Image.new('RGBA',(76,76))
    ImageDraw.Draw(t).text((38,38),ch,fill='#fff0ca',font=font(n),anchor='mm')
    return t.rotate(a,Image.Resampling.BICUBIC)
y,x=np.mgrid[-256:256,-256:256].astype('f')
r=np.hypot(x,y)
rim=(r>224)&(r<=251)
thread=(1+.075*np.sin(x*1.41+y*.85)*np.cos(y*1.31-x*.76))
thread[rim]=.9+.19*np.cos(np.arctan2(y,x)[rim]*177)
MARAKAN={'Carrier':'FC','Cruiser':'BC','Destroyer':'WC','Frigate':'ES'}
def pennant(side,role):
    return MARAKAN.get(role,CLASS[role]) if side in ('Marakan','Dantari') else CLASS[role]

def badge(side,upper,lower,role,key):
    bg,accent=COLORS[side]
    cream='#fce2ac'
    im=Image.new('RGB',(512,512),bg)
    d=ImageDraw.Draw(im)
    def circle(radius,fill,outline=None,width=3):
        d.ellipse((256-radius,256-radius,256+radius,256+radius),fill,outline,width)
    def poly(points,c):d.polygon([(256+a,256+b) for a,b in points],fill=c)
    def pair(points,c):
        for sign in [-1,1]:poly([(a*sign,b) for a,b in points],c)
    def stripe(points,w,c):d.line([(256+a,256+b) for a,b in points],width=w,fill=c,joint='curve')
    def mark(n,a,b,angle,c):
        poly([(t*math.cos(i*math.pi/n+angle),t*math.sin(i*math.pi/n+angle)) for i,t in enumerate([a,b]*n)],c)
    circle(251,accent);circle(221,bg,cream);circle(162,bg,accent,6)
    for bottom,s in enumerate([upper.upper(),lower.upper()]):
        spacing=min(.205,2.72/len(s))
        for i,ch in enumerate(s):
            a=(i-(len(s)-1)/2)*spacing
            t=glyph(min(39,714//len(s)),ch,round(math.degrees(a)*(1 if bottom else -1)))
            im.paste(t,(218+round(192*math.sin(a)),218+round(192*math.cos(a))*(1 if bottom else -1)),t)
    seed=int(hashlib.sha256(key.encode()).hexdigest()[:8],16)
    for sign in [-1,1]:
        xx=256+sign*192
        d.ellipse((xx-7,249,xx+7,263),fill=cream)
    if role in CLASS or role in ('Attack','Fighter','LCA'):
        # Class silhouette against a ship-specific star field.
        for k in range(7):
            a=k*2.399+seed%37
            xx,yy=256+round(138*math.cos(a)),256+round(138*math.sin(a))
            q=2+((seed>>(k*3))&5)
            d.ellipse((xx-q,yy-q,xx+q,yy+q),fill=cream)
        mark(4+seed%5,131,64,(seed%97)*.064,accent)
        circle(79,bg,accent)
        d.arc((107,201,405,311),188,354,fill=cream,width=4)
        if role in ('Fighter','Attack','LCA'):
            pair([(0,-105),(25,-21),(128,47),(26,38),(47,83),(0,63)],cream)
        else:
            width={'Carrier':47,'Destroyer':25,'Frigate':17,'Cruiser':36,'Cargo':53,'Freighter':53}[role]
            pair([(0,-116),(width,-70),(width,65),(12,90),(0,90)],cream)
            if role in ('Cargo','Freighter'):
                for h in range(-45,60,28):stripe([(-50,h),(50,h)],8,bg)
            elif role=='Carrier':pair([(60,-88),(93,-54),(93,67),(59,83)],cream)
            else:pair([(14,-31),(32,-15),(89,62),(44,48)],cream)
        poly([(0,-84),(10,-35),(10,60),(-10,60),(-10,-35)],bg)
        if role not in CLASS: d.text((256,373),role.upper(),font=font(21),anchor='mm',fill=cream)
        # Each hull has its own embroidered field and registry monogram.
        if role in CLASS:
            circle(111,bg,accent,5)
            tilt=(seed%13-6)*.085
            for i in range(3+seed%6):
                a=math.tau*i/(3+seed%6)+tilt
                poly([(q*math.cos(a+t),q*math.sin(a+t)) for q,t in [(44,-.12),(103,-.07),(103,.07),(44,.12)]],accent)
            circle(78,bg,cream,2)
            if side=='Marakan':
                pair([(0,91),(114,-47),(68,-32),(33,8),(0,19)],accent)
            elif side=='Dantari':
                mark(6,90,78,0,accent);mark(6,80,71,0,bg)
            else:
                for h in (-18,1,20):pair([(54,h),(133,h-20),(114,h-2),(54,h+9)],cream)
            if role=='Carrier':
                if upper in ('Dragon','Serpent','Manticore','Blackwing','Leviathan'):
                    if upper=='Serpent':
                        linepts=[(round(math.sin(t/22)*43),t) for t in range(-77,83)]
                        stripe(linepts,22,cream)
                        poly([(-14,-66),(15,-100),(71,-76),(23,-52)],cream)
                    elif upper=='Leviathan':
                        pair([(0,98),(25,14),(103,-50),(43,-60),(0,-20)],cream)
                        stripe([(-93,59),(-42,42),(0,61),(42,42),(93,59)],10,accent)
                    else:
                        if upper=='Manticore':
                            d.arc((163,144,357,360),100,301,fill=cream,width=10)
                            poly([(34,-118),(82,-85),(43,-75)],cream)
                        pair([(0,-49),(83,-78),(60,0),(0,78)],cream)
                        pair([(7,-7),(52,-30),(27,4)],bg)
                        if upper=='Dragon':pair([(8,-40),(58,-111),(46,-28)],accent)
                        if upper=='Blackwing':pair([(0,72),(108,-64),(29,-18)],bg)
                elif upper in ('Argus','Cyclops'):
                    pair([(0,-46),(99,0),(0,46)],cream);circle(41,accent);circle(23,bg)
                    if upper=='Argus':
                        for x0 in [-47,0,47]:d.ellipse((x0+245,174,x0+267,196),fill=cream)
                elif upper=='Chronos':
                    poly([(-56,-70),(56,-70),(-56,70),(56,70)],cream)
                    stripe([(-68,-78),(68,-78)],8,accent);stripe([(-68,78),(68,78)],8,accent)
                elif upper in ('Hyperion','Antares','Titan'):
                    mark({'Hyperion':12,'Antares':4,'Titan':6}[upper],101,41,0,cream)
                    circle(34,accent)
                    if upper=='Titan':d.arc((155,234,357,278),0,180,fill=cream,width=9)
                elif upper=='Atlas':
                    circle(66,None,cream,9);d.ellipse((228,190,284,322),outline=cream,width=6)
                    stripe([(-66,0),(66,0)],6,cream)
                elif upper=='Gryphon':
                    poly([(-91,-41),(4,-79),(83,-23),(98,23),(54,7),(-43,93),(-21,43),(-87,53)],cream)
                    poly([(-31,-44),(36,-20),(0,-17)],bg)
                else:
                    pair([(0,-75),(72,-43),(62,39),(0,89)],cream)
                    d.text((256,256),upper[0],font=font(88),anchor='mm',fill=bg)
            else:
                letters=re.sub('[^A-Za-z0-9]','',upper.split()[-1]).upper()[:2]
                d.text((256,246),letters,font=font(70),anchor='mm',fill=cream,stroke_width=3,stroke_fill=bg)
                d.text((256,297),pennant(side,role),font=font(23),anchor='mm',fill=cream)
            registry=key.split('_')[-1][:10]
            d.text((256,385),registry,font=font(22),anchor='mm',fill=cream,stroke_width=2,stroke_fill=bg)

    elif role=='Pilot':
        pair([(0,97),(140,-55),(34,-11),(0,-91)],cream);mark(5,37,15,-1.57,accent)
    elif role=='Miner':
        for sign in [-1,1]:
            stripe([(-85*sign,94),(65*sign,-71)],19,accent)
            poly([(sign*a,b) for a,b in [(-12,-126),(74,-90),(124,-9),(57,-68)]],cream)
    elif role=='Industrialist':
        mark(12,131,96,0,accent);circle(74,bg,cream,9);mark(6,47,40,0,cream)
    elif role=='Trader':
        for s in (-1,1):poly([(s*a,s*b) for a,b in [(-111,-50),(39,-50),(39,-96),(122,-30),(39,0),(39,-13),(-111,-13)]],cream if s==1 else accent)
    elif role=='Hauler':
        pair([(0,-126),(108,-62),(108,54),(0,122)],cream)
        pair([(0,5),(101,-54),(101,47),(0,109)],accent)
        stripe([(0,-2),(0,119)],9,bg)
    elif role=='Explorer':circle(94,None,accent,8);mark(8,145,29,-1.57,cream);mark(4,74,17,0,accent)
    elif role=='Security':pair([(0,-123),(96,-74),(75,42),(0,130)],accent);mark(5,73,30,-1.57,cream)
    else:circle(93,None,cream,9);mark(6,129,49,0,accent);circle(22,cream)
    rgb=np.clip(np.asarray(im)*thread[:,:,None],0,255).astype('uint8')
    result=Image.fromarray(rgb)
    result.putalpha(Image.fromarray(np.clip((252-r)*255,0,255).astype('uint8')))
    return result

def save_index(name,items):
    directory=ROOT/name
    directory.mkdir(exist_ok=True)
    with (directory/'Index.csv').open('w',newline='',encoding='utf8') as f:
        w=csv.writer(f,lineterminator='\n')
        w.writerow(['Side','Name','Role','Registry or charter','Design','PNG','OOB record'])
        for rec in items:w.writerow(rec)
    print(name,len(items),flush=True)

def sheet(paths,label,cols=8):
    result=Image.new('RGB',(198*cols,198*((len(paths)+cols-1)//cols)),'#22252c')
    for i,path in enumerate(paths):
        with Image.open(path) as im:
            t=im.convert('RGBA').resize((192,192),Image.Resampling.LANCZOS)
            result.paste(t,(3+i%cols*198,3+i//cols*198),t)
    result.save(ROOT/(label+'Roll.jpg'),quality=95)

def main():
    for sub in ('Guilds','Ships','FlightGroups'):(ROOT/sub).mkdir(exist_ok=True)
    guilds=[]
    for g in read(DATA/'Guilds/guilds.json'):
        side=g['Empire'].replace('Terellian','Alliance')
        job=g['Career'] if g['Kind']=='Career' else 'Charter'
        name=g['DisplayName']
        file=g['Name']+'.png'
        badge(side,name.split(' ',1)[0],name.split(' ',1)[1],job,g['Name']).save(ROOT/'Guilds'/file,compress_level=2)
        guilds.append((side,name,job,g['Name'],'',file,'guilds.json'))
    save_index('Guilds',guilds)
    sheet([ROOT/'Guilds'/g[5] for g in guilds],'Guilds')
    for side in ('Marakan','Dantari','Pirate'):
        sheet([ROOT/('Squadron_'+k+'.png') for s,row,_,k,_,_ in roll() if s==side and row],side)
    from LightCarrierCrests import ships as light_groups, bake
    custom={row[5]:(row,reg) for row,reg in light_groups()}
    ships=[];groups=[];used=set();carriers=[]
    for src in sorted((DATA/'Campaigns/OOB').glob('*.json')):
        side={'Hegemony':'Marakan','Pirates':'Pirate'}.get(src.stem,src.stem)
        for row in read(src):
            for unit in row.get('Unit',[]):
                name=unit['UnitName'].strip()
                role=unit['UnitClass']
                if not name or name.lower()=='unknown':continue
                if role in CLASS:sub='Ships'
                elif role in ('Fighter','Attack','LCA'):sub='FlightGroups'
                else:continue
                ident=str(unit['UnitRegnum'])
                key=side+'_'+stem(name)+'_'+stem(ident)
                if key.lower() in used:key+='_'+str(len(used))
                used.add(key.lower())
                if side=='Alliance' and name=='Orion':
                    path=BASE.parent/'SquadronIcons/CV6-Orion-Patch.png'
                    file='../../../SquadronIcons/'+path.name
                    assert ident=='6', 'Orion carrier patch requires CV-6'
                else:
                    file=key+'.png'
                    path=ROOT/sub/file
                    if file in custom:
                        bake(*custom[file])
                    elif 'Mothball' in row['Row'] and role in CLASS:
                        prefix=('CVL' if side=='Alliance' else 'FCL') if role=='Carrier' else pennant(side,role)
                        badge(side,name,side+' '+prefix+'-'+ident,role,key).save(path,compress_level=2)
                    else:
                        badge(side,name,side+' '+role+(' '+ident if ident not in ('','0') else ''),role,key).save(path,compress_level=2)
                if role=='Carrier':carriers.append(path)
                (ships if sub=='Ships' else groups).append((side,name,role,ident,unit['UnitDesign'],file,row['Row']))
    save_index('Ships',ships);save_index('FlightGroups',groups)
    sheet(carriers,'Carriers',6)

if __name__=='__main__':main()
