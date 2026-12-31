"""Procedural embroidered flight suit materials, shared cord normal and finish."""
import math
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from SquadronRoll import roll

def bake(out,twill,cord,rim,only=None):
    # Distinct heraldry for units which share callsigns, even without the lettering.
    glyphs={'Windriders':['wing','bolt'],'Chargers':['bolt','lance'],
            'Razorbacks':['fang','shield'],'Artemis':['star','moon'],
            'Dragons':['fang','wing'],'Demons':['lance','fang'],
            'Sharks':['fin'],'Vandals':['bolt'],'Wasp':['wing']}
    seen={}
    for side,row,name,key,kind,num in roll():

        if only and key not in only:continue
        red=side=='Marakan'
        index=seen.get((side,name),0)
        seen[side,name]=index+1
        seed=sum((i+1)*ord(c) for i,c in enumerate(key))
        styles=list(('lance','fang','shield','wing','bolt','star','moon','fin'))
        glyph=glyphs[name][index] if num and name in glyphs else styles[seed%8]
        dark,light,edge=('#27141b','#ffdc9a','#c57840') if red else ('#101f33','#e8f1ef','#93b6d2')
        field=(('#872d24','#63282c','#aa4921','#57192c') if red else
               ('#1b5071','#196365','#33416c','#245181'))[(seed+index)%4]
        if side=='Dantari':dark,light,edge,field='#24190f','#fff2ca','#cf942f','#745031'
        if side=='Pirate':dark,light,edge,field='#171b23','#f1e6cd','#ce412b','#612329'
        im=Image.new('RGB',(512,512),dark)
        d=ImageDraw.Draw(im)
        def circle(r,fill,outline=None,width=1):
            d.ellipse((256-r,256-r,256+r,256+r),fill,outline,width)
        def poly(points,color):
            d.polygon([(256+x,256+y) for x,y in points],color)
        def star(n,r,s,c,angle=0):
            poly([(a*math.sin(i*math.pi/n+angle),-a*math.cos(i*math.pi/n+angle))
                  for i,a in enumerate([r,s]*n)],c)
        circle(222,None,edge,4)
        circle(159,field,edge,4)
        # Unit-specific embroidered field divisions inside the legend.
        for i in range(2+seed%5):
            angle=(i/(2+seed%5)+(seed%41)/41)*math.tau
            pts=[(150*math.cos(angle+a),150*math.sin(angle+a)) for a in (-.058,.058)]
            poly([(0,0)]+pts,edge)
        star(6 if red else 5,150,87,dark,math.pi if red else 0)
        for sign in [-1,1]:
            for k in range(1+seed%3):
                y=15*k
                poly([(sign*x,z+y) for x,z in [(44,-9),(139,-55),(127,-36),(49,4)]],edge)
            d.ellipse((250+sign*191,250,262+sign*191,262),light)
        if name=='Dragons' and num==91:
            # Swept horns, open jaw and hooked neck in profile.
            poly([(-128,-104),(-34,-73),(-80,-119),(27,-79),(49,-39),(117,-11),
                  (101,26),(85,13),(78,31),(61,10),(18,7),(46,39),(93,43),
                  (57,65),(-6,43),(13,100),(-65,68),(-94,31),(-55,34),
                  (-111,-15),(-58,-13)],light)
            poly([(-24,-57),(38,-25),(3,-27)],dark)
            poly([(-69,-37),(-16,-11),(-29,38)],field)
            poly([(76,-11),(100,-6),(85,1)],dark)
        elif name=='Dragons':
            for s in (-1,1):
                for points,color in [
                    ([(0,-42),(44,-67),(89,-120),(69,-43),(125,-61),(70,6),
                      (86,35),(55,21),(23,88),(0,101)],light),
                    ([(9,0),(84,-40),(40,9),(22,23)],dark),
                    ([(20,0),(57,-18),(34,0)],edge),
                    ([(6,73),(26,53),(17,77)],dark),
                    ([(0,26),(23,-41),(0,-71)],field)]:
                    poly([(s*x,y) for x,y in points],color)
        elif glyph=='star':star(8,109,33,light);star(4,55,19,field)
        elif glyph=='moon':
            circle(84,light)
            d.ellipse((213,160,359,306),dark)
            star(4,48,13,edge)
        elif glyph=='shield':
            poly([(-77,-64),(0,-92),(77,-64),(62,40),(0,97),(-62,40)],light)
            star(5,57,24,field)
        elif glyph=='fin':
            poly([(-118,59),(-53,7),(-23,-88),(77,-119),(28,-62),(44,30),(108,59)],light)
            poly([(-91,75),(-31,50),(34,77),(105,62),(42,95)],edge)
        elif glyph=='bolt':
            poly([(63,-125),(-82,14),(-12,14),(-58,125),(82,-24),(9,-24)],light)
        else:
            pts={'wing':[(0,91),(107,-80),(33,-38),(0,14)],
                 'fang':[(0,26),(102,-101),(71,29),(19,104),(39,14)],
                 'lance':[(0,-129),(70,67),(16,33),(0,118)]}[glyph]
            for sign in [-1,1]:poly([(sign*x,y) for x,y in pts],light)
            star(4,32,12,edge)
        def arc(label,lower):
            size=min(40,700//len(label))
            font=ImageFont.truetype('arialbd.ttf',size)
            step=min(.205,2.56/len(label))
            for i,ch in enumerate(label):
                a=step*(i-(len(label)-1)/2)
                tile=Image.new('RGBA',(70,70))
                ImageDraw.Draw(tile).text((35,35),ch,font=font,anchor='mm',fill=light)
                tile=tile.rotate(math.degrees(a)*(1 if lower else -1),Image.Resampling.BICUBIC)
                im.paste(tile,(221+round(190*math.sin(a)),221+round(190*math.cos(a))*(1 if lower else -1)),tile)
        if name in ('Kestrels','Nightjars','Ash Talons','Ember Drakes'):
            circle(155,field)
            gold='#ffc35a'
            def pair(points,colour):
                for sign in (-1,1):poly([(sign*x,y) for x,y in points],colour)
            if name=='Kestrels':
                # Diving kestrel with swept primaries and a gold beak.
                pair([(0,6),(47,-61),(113,-92),(78,-42),(129,-64),(97,-16),(125,-29),(92,21),(33,49),(0,81)],light)
                pair([(13,32),(92,-41),(62,6)],field)
                poly([(-35,-8),(2,-47),(37,-18),(28,38),(0,66),(-27,43)],dark)
                pair([(4,-7),(29,-16),(14,5)],light)
                poly([(-13,15),(0,4),(15,14),(0,55)],gold)
            elif name=='Nightjars':
                circle(111,gold);d.ellipse((198,138,389,329),field)
                pair([(0,-29),(36,1),(121,-61),(143,-56),(59,34),(13,37),(38,102),(0,79)],dark)
                pair([(0,-28),(43,3),(118,-53),(49,15)],light)
                d.regular_polygon((322,185,17),4,fill=light)
            elif name=='Ash Talons':
                poly([(0,-132),(23,-58),(54,-82),(42,-12),(78,24),(0,122),(-63,44),(-48,-45),(-19,-24)],'#eb5637')
                for x in (-54,0,54):
                    poly([(x+40,-92),(x+53,-49),(x-11,57),(x-74,88),(x-32,38)],dark)
                    poly([(x+40,-82),(x+44,-48),(x-13,51),(x-54,72),(x-29,36)],light)
            else:
                pair([(0,-60),(40,-32),(111,-108),(86,-19),(134,-45),(86,32),(47,13),(0,103)],gold)
                pair([(0,-24),(76,-65),(46,27),(0,101)],dark)
                pair([(8,5),(49,-18),(28,11)],light)
                poly([(-9,70),(0,103),(12,65),(0,128)],'#ff6037')
            arc(name.upper(),False)
            arc('VT '+str(num) if side=='Alliance' else str(num)+' TRAINING',True)
        elif side=='Alliance':
            from NavalInsignia import embroider
            upper,lower=embroider(d,name,num,kind,seed,poly,star,circle)
            arc(upper,False)
            arc(lower,True)
        else:
            from FleetCrests import crest
            if side!='Marakan' or name!='Dragons':crest(side,name,num,d,poly,star,circle,dark,light,edge,field,seed)
            arc(name.upper(),False)
            arc((str(num)+' '+('EW' if name.endswith('EW Escort') else kind.split('_')[0])) if num else side.upper(),True)
        if side=='Pirate' and name=='Crossbones':
            im.convert('RGBA').save(out/'Brotherhood.png')
        a=np.array(im,dtype='f')
        a*=1+.105*twill[:,:,None]
        a[rim]=np.array([181,98,47] if red else [206,155,70] if side=="Dantari" else [138,129,120] if side=="Pirate" else [104,131,144])*(1+.19*cord[rim,None])
        Image.fromarray(a.clip(0,255).astype('uint8')).save(out/('Squadron_'+key+'.png'))
