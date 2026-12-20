"""Embroidered crest motifs in the central roundel, independent of text."""
from PIL import ImageFont

def crest(side,name,num,d,poly,star,circle,dark,light,edge,field,seed):
    def pair(points,c):
        for s in (-1,1):poly([(s*x,y) for x,y in points],c)
    def oval(x,y,w,h,c):
        d.ellipse((256+x-w,256+y-h,256+x+w,256+y+h),c)
    def line(pts,w,c):d.line([(256+x,256+y) for x,y in pts],fill=c,width=w,joint='curve')
    def blade(a):
        poly([(a*x,y) for x,y in [(-77,98),(-97,78),(69,-102),(101,-112),(95,-78)]],light)
        line([(-86*a,10),(-13*a,83)],11,edge)
    if side=='Pirate':
        circle(151,dark,edge,5)
        blade(1)
        if name not in ('Hook','Blades') and num!=5:blade(-1)
        if name=='Hook':
            line([(27,-112),(27,41),(0,87),(-53,75),(-78,16),(-39,38)],19,light)
            oval(27,-87,32,32,edge);oval(27,-87,19,19,dark)
        elif name in ('Thunder','Storm Bringers','Flaming Arrows','Daggers','Blades'):
            star(7,100,49,edge)
            poly([(65,-117),(-92,12),(-9,12),(-73,128),(89,-14),(14,-14)],dark)
            poly([(41,-87),(-62,3),(6,3),(-41,94),(61,-5),(-2,-5)],light)
        else:
            oval(0,-11,83,80,dark)
            oval(0,-13,71,66,light)
            poly([(-52,2),(52,2),(37,78),(-37,78)],light)
            pair([(8,-17),(55,-39),(46,-1),(20,6)],dark)
            for i in (-20,0,20):line([(i,50),(i,83)],9,dark)
            poly([(0,1),(-11,27),(11,27)],dark)
            if name=='Royals' or num==25:
                poly([(-63,-60),(-95,-122),(-34,-95),(0,-137),(34,-95),(95,-122),(63,-60)],edge)
            else:
                line([(-66,-45),(56,1)],14,edge)
                oval(31,-10,26,23,dark)
                if name in ('Terror','Hellforge','Spawn'):pair([(16,-58),(89,-113),(62,-35)],edge)
    elif name in ('Scorpions','Arachne','Black Widows','Hornets','Wasp'):
        for i in (-40,0,40):pair([(15,i),(83,i-47),(125,i+13),(80,i-25)],light)
        oval(0,25,43,61,edge);oval(0,-40,34,29,light)
        if name=='Scorpions':
            line([(0,69),(-46,91),(-90,49),(-117,-50),(-68,-106),(7,-104)],14,light)
            poly([(-18,-121),(41,-100),(4,-73)],light)
        elif name in ('Wasp','Hornets'):
            pair([(16,-40),(115,-92),(75,-10),(21,9)],light)
            for y in (11,34,57):line([(-36,y),(36,y)],10,dark)
        else:poly([(-21,-8),(21,-8),(-20,54),(20,54)],dark)
    elif name in ('Raptors','Vultures','Ravens','Osprey','Heron','Blood Hawks'):
        poly([(-112,-34),(-22,-98),(74,-51),(109,2),(85,40),(64,11),(-10,106),(-11,60),(-87,82),(-52,29),(-101,19)],light)
        poly([(19,-28),(91,-14),(109,2),(85,40),(64,11),(-8,45)],edge)
        poly([(-49,-61),(39,-37),(-7,-20)],dark)
        oval(2,-38,7,6,field)
    elif name in ('Wolf','Wolfpack','Lions','Warthogs','Panthers','Cougars','Werewolves','Kodiaks','Rhinos','Red Claws','Tarkis'):
        pair([(0,-74),(99,-100),(75,-31),(103,19),(55,15),(0,116)],light)
        pair([(9,-13),(70,-36),(31,13)],dark)
        poly([(-34,36),(34,36),(0,72)],dark)
        if name in ('Lions','Panthers','Red Claws'):star(4,33,11,edge)
        if name in ('Warthogs','Rhinos'):pair([(26,48),(99,5),(70,57)],edge)
    elif name in ('Vipers','Cobra Fangs','Rattlers','Vampires','Boneclaw','Demons'):
        pair([(0,-92),(102,-31),(58,49),(0,14)],light)
        pair([(8,-12),(76,-38),(35,-6)],dark)
        pair([(19,21),(57,34),(21,109)],edge)
        if num==94:pair([(10,-70),(97,-122),(58,-26)],edge)
    elif name in ('Broadsword','Rapiers','Sabers','Long Lance','Claymore','Scimitar','Longsword','Sabre','Assassins','Ironhelm','Warhammer','Battleaxe','Ares','Avengers','Vandals'):
        blade(1)
        if name not in ('Long Lance','Sabre','Scimitar'):blade(-1)
        pair([(0,-85),(60,-40),(50,52),(15,76),(15,6),(49,-14),(8,-4),(0,51)],edge)
        poly([(-17,-69),(0,-128),(17,-69)],light)
    elif side=='Dantari' or name.endswith('EW Escort'):
        circle(85,edge)
        pair([(0,104),(126,-64),(55,6),(0,21)],dark)
        pair([(0,115),(119,-48),(80,29)],light)
        poly([(0,-91),(23,1),(0,118),(-23,1)],light)
        if side=='Dantari' and name=='Dragons':pair([(0,-5),(81,-107),(64,-23)],dark)
    else:return
    # Embroidered house mark.
    d.text((256,380),name[:3].upper(),font=ImageFont.truetype('arialbd.ttf',24),anchor='mm',fill=light)
