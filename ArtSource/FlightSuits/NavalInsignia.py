"""Thread shapes for the Alliance flight suit badges. Coordinates in the central 320 px."""
from PIL import ImageFont

def embroider(d,name,num,kind,seed,poly,star,circle):
    ink='#09182b'
    ivory='#ffedbb'
    gold='#ffb32e'
    hot='#da392c'
    sky='#69cee5'
    flag=[hot,sky,'#40b982','#ed7536','#8b91e5',gold][seed%6]
    def both(pts,c):
        for sign in [-1,1]:poly([(x*sign,y) for x,y in pts],c)
    def oval(x,y,w,h,c):
        d.ellipse((256+x-w,256+y-h,256+x+w,256+y+h),c)
    def line(pts,w,c):
        d.line([(256+x,256+y) for x,y in pts],fill=c,width=w,joint='curve')
    def text(x,y,label,size,c):
        d.text((256+x,256+y),label,font=ImageFont.truetype('arialbd.ttf',size),anchor='mm',fill=c)
    circle(157,['#174675','#1a3150','#20283a','#154b56'][seed%4],ivory,4)
    # Diagonal recognition stripe and a pair of swept wings.
    sign=1 if seed%2 else -1
    poly([(x,y*sign) for x,y in [(-151,23),(116,-98),(148,-28),(-115,99)]],flag)
    circle(106,ink,gold,4)
    for i in range(3):
        x=151-i*12
        y=-26+i*23
        both([(64,y+14),(x,y),(x-13,y+17),(64,y+29)],ivory if i!=1 else gold)
    if name=='Razorbacks':
        if num==45:
            # Twin stores hanging from the wings.
            for x in [-107,-66,66,107]:
                oval(x,61,10,25,ivory)
                line([(x,32),(x,57)],6,ink)
                line([(x,69),(x,80)],7,hot)
        both([(0,-85),(29,-73),(90,-98),(71,-43),(87,-8),(57,45),(0,70)],'#be573c' if num==45 else '#8ca9be')
        both([(11,-19),(73,-41),(46,-10),(20,-6)],ink)
        both([(20,-15),(47,-26),(35,-15)],ivory)
        both([(22,37),(63,13),(83,-19),(79,24),(42,56)],ivory)
        oval(0,22,42,25,ink)
        oval(0,21,37,19,gold)
        for x in (-15,15):oval(x,21,6,10,ink)
        if num==75:
            poly([(-60,-59),(0,-104),(60,-59)],gold)
            text(0,80,'75',31,ivory)
    elif name in ('Tigers','Bearcats','Wolfhounds','Bear','Hunters','Taurus','Rhinos','Capricorn'):
        both([(0,-68),(60,-88),(63,-42),(87,-6),(62,50),(0,88)],gold if name in ('Tigers','Taurus') else ivory)
        both([(6,-8),(64,-33),(43,1),(17,5)],ink)
        both([(18,-9),(38,-14),(26,-6)],hot)
        if name in ('Taurus','Capricorn','Rhinos'):
            both([(35,-48),(94,-102),(72,-33),(46,-14)],ivory)
        else:
            for i in range(3):both([(7+i*17,-66),(20+i*17,-66),(8+i*17,-29-i*6)],ink)
        poly([(-25,28),(25,28),(0,52)],ink)
        if name=='Rhinos':poly([(-18,31),(0,-78),(17,31)],sky)
    elif name in ('Stallions','Broncos','Mustangs','Nightmare','Chargers'):
        if name=='Chargers' and num==53:star(8,101,39,hot)
        poly([(-98,50),(-66,-20),(-91,-7),(-40,-71),(3,-72),(16,-100),(26,-65),(80,4),(68,35),(17,8),(1,71),(-54,89),(-32,18)],ivory if name!='Nightmare' else flag)
        poly([(-75,-3),(-28,-61),(-8,-57),(-61,42),(-36,-17)],hot)
        poly([(3,-41),(36,-33),(22,-24)],ink)
        oval(62,8,5,4,ink)
        if name=='Chargers':poly([(-89,72),(-26,17),(-41,57),(39,28),(-46,96),(-32,68)],gold)
    elif name in ('Nighthawks','Warbirds','Black Angels','Windriders'):
        if num==133 or name=='Black Angels':
            both([(0,87),(92,-75),(21,-35),(0,-61)],ivory)
            both([(4,12),(43,-14),(25,11)],ink)
            oval(0,-82,39,10,gold)
            oval(0,-82,30,5,ink)
        else:
            poly([(-93,-44),(-19,-83),(54,-46),(92,-2),(78,41),(59,13),(-18,89),(-8,51),(-64,65),(-43,26),(-87,0)],ivory)
            poly([(30,-20),(90,-3),(78,41),(59,13),(-4,31)],gold)
            poly([(-52,-53),(43,-26),(0,-13)],ink)
            oval(7,-28,7,5,hot)
    elif name in ('Diamondbacks','Hydra','Vipers'):
        both([(0,89),(82,-26),(43,-76),(0,-49)],'#42bc83')
        both([(7,0),(57,-32),(29,4)],gold)
        poly([(-46,17),(46,17),(0,79)],ink)
        both([(13,20),(31,20),(20,54)],ivory)
        line([(0,52),(0,90),(20,103)],5,hot)
        if name=='Diamondbacks':poly([(0,-67),(22,-39),(0,-14),(-22,-39)],ivory)
    elif name in ('Pirates','Spectre','Morlock','Demon','Phantom','Shadow','Wraith','Ogre'):
        both([(75,-76),(88,-55),(-75,79),(-85,58)],gold)
        oval(0,-16,61,59,ivory)
        d.rectangle((221,256,291,320),fill=ivory)
        both([(6,-13),(46,-28),(36,5),(12,5)],ink)
        for i in (-20,0,20):line([(i,43),(i,67)],7,ink)
        if name=='Pirates':
            line([(-62,-42),(57,0)],13,ink)
            oval(26,-11,22,21,ink)
        if name in ('Demon','Ogre'):both([(25,-51),(80,-92),(56,-12)],hot)
    elif name in ('Kings','Warriors','Starknights','Perseus','Lancers','Sabres','Gunfighters','Rangers'):
        both([(-75,86),(-79,65),(82,-84),(67,-45)],ivory)
        both([(0,58),(55,49),(71,-46),(31,-16),(0,-77)],gold)
        both([(6,10),(43,-7),(41,8),(6,23)],ink)
        if name=='Kings':oval(0,-69,9,9,ivory)
        else:poly([(-8,-95),(8,-95),(0,85)],hot)
    elif name in ('Artemis','Selene'):
        circle(84,ivory)
        oval(32 if num!=113 else -32,-29,73,73,ink)
        star(5,48,20,gold)
    elif name.endswith('EW Escort'):
        for r in (48,69,90):
            for a in (0,180):d.arc((256-r,256-r,256+r,256+r),a-44,a+44,fill=sky,width=7)
        poly([(49,-96),(-46,16),(-4,16),(-41,98),(42,-17),(6,-17)],gold)
        text(0,122,str(num),26,ivory)
    elif name=='Aces':
        for x in [-29,29]:oval(x,1,38,39,ivory)
        poly([(0,-82),(-61,-19),(61,-19),(0,-1),(25,62),(-25,62)],ivory)
    elif name in ('Wizards','Warlock'):
        poly([(-84,20),(-54,4),(-2,-92),(61,-76),(24,-65),(59,6),(88,20)],sky)
        poly([(-43,34),(0,93),(43,34)],ivory)
        star(5,31,12,gold)
    else:
        star(5,94,40,flag)
        both([(0,-95),(11,-37),(86,23),(86,40),(19,22),(34,75),(0,60)],ivory)
        poly([(0,-53),(-7,-21),(7,-21)],ink)
        if name in ('Starlifters','Avengers'):star(5,35,15,hot)
        else:text(0,5,name[0],31,ink)
    # Lower tab separates sister units using the same heraldic family.
    if num and not name.endswith('EW Escort') and name!='Razorbacks':
        poly([(-69,98),(69,98),(47,138),(-47,138)],ink)
        line([(-68,98),(-47,138),(47,138),(68,98)],4,gold)
        text(0,117,name[:3].upper(),29,ivory)
    if name=='Razorbacks' and num==45:
        return '45  RAZORBACKS','UGLY BUT WELL HUNG'
    code={'ATTACK_SQUADRON':'VA','FIGHTER_SQUADRON':'VF','INTERCEPT_SQUADRON':'VFI',
          'LCA_SQUADRON':'LCA','DESTROYER_SQUADRON':'DESRON'}.get(kind,'')
    return name.upper(),(f'{code}-{num}' if num else 'ALLIANCE')
