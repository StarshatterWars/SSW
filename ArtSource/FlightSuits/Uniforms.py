"""Bake service, command and flight deck insignia on the fitted MD UV layouts."""
import cv2, numpy as np,json
from FlightImport import ROOT,prepare,FACTIONS,trouser_seam
cv2.setNumThreads(2)
N=1536
out=ROOT/'Uniforms'
out.mkdir(exist_ok=True)
deck=dict(Director='ffd120',Handler='3c93ff',Maintenance='39b568',Fuel='b86df2',Safety='ffffff',PlaneCaptain='ac6e44',Ordnance='f03f36')
service=dict(Command='213e65',DutyBlue='345577',DutyOlive='515c42',GROPOS='3e563e',Medical='b5ced6',Engineering='454e5e',Security='253649',Service='646f77')
def rgb(c):return list(bytes.fromhex(c))[::-1]
def coords(v,uv,faces):
    xyz=np.zeros((N,N,4),np.float32)
    for face in faces:
        pos=v[face[:,0]]
        q=uv[face[:,1]]*[N,-N]+[-.5,N-.5]
        for tri in ([0,1,2],[2,3,0]):
            p=q[tri]
            x,y=np.floor(p.min(axis=0)).astype(int)
            X,Y=np.ceil(p.max(axis=0)).astype(int)+1
            dx,dy=np.meshgrid(np.arange(x,X),np.arange(y,Y))
            u,w=(np.stack([dx,dy],-1)-p[0]).dot(np.linalg.inv(p[1:]-p[0])).transpose(2,0,1)
            inside=(u>=0)&(w>=0)&(u+w<=1)
            xyz[y:Y,x:X,:3][inside]=np.stack([1-u-w,u,w],-1)[inside]@pos[tri]
            xyz[y:Y,x:X,3][inside]=face[0,0]+1
    return xyz
def alliance_jacket(S,H,z,key,axial):
    # Positive X is the left sleeve. Only the front gets a leather placket.
    body=(key>0)&(key<=590)
    sleeve=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
    front=body&(z>0)&(H>1010)
    band=body&(H>955)&(H<1033)
    collar=(key>1985)&(H>1490)
    cuff=sleeve&(axial>266)
    tab=front&(S>=-115)&(S<1)
    trim=(front&(abs(S+115)<2.6)) | (band&(abs(abs(H-994)-35)<3)) | (cuff&(abs(axial-270)<2.4))
    return tab|band|collar|cuff,trim

def marakan_coat(X,H,z,key,axial):
    body=(key>0)&(key<=590)
    sleeve=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
    front=body&(z>0)&(H>1026)
    edge=X-92-.105*(H-1040)
    facing=front&(edge<0)
    band=body&(abs(H-994)<34)
    cuff=sleeve&(axial>224)
    trim=(front&(abs(edge)<3)) | (band&(abs(abs(H-994)-29)<3))
    trim|=cuff&((abs(axial-231)<3)|(abs(axial-245)<2))
    braid=cuff&(abs(axial-263-6*np.cos(z*.16))<2.8)
    stud=facing&(abs(H-1260)<205)&((edge+22)**2+((H-1035)%90-45)**2<102)
    return facing,band,cuff,trim,braid,stud

def bake(size):
    data=coords(*prepare(size))
    valid=data[:,:,3]>0
    x,h,z,key=data[valid].T
    H=h*(1 if size=='Pilot' else 1.033)
    S=x*(1 if size=='Pilot' else 1.082)
    X=abs(S)
    arm=((key>1001)&(key<=1289))|((key>1697)&(key<=1985))
    trunk=(key<=590)&(H<1555)
    leg=(key>590)&(key<=1985)&~arm
    axial=(X-305)*.6-(H-1325)*.8
    radial=(X-305)*.8+(H-1325)*.6
    u=.5-((z+16)*.88-radial*.475)/112
    w=.5+(axial+13)/118
    patch=arm&(x>0)&(radial*.88+(z+16)*.475>25)&((u-.5)**2+(w-.5)**2<.25)
    for faction,(badge,colors) in FACTIONS.items():
        emblem=cv2.imread(str(ROOT.parent/badge),cv2.IMREAD_UNCHANGED)
        logo=emblem[(w[patch]*emblem.shape[0]).astype(int),(u[patch]*emblem.shape[1]).astype(int)]
        alpha=logo[:,3:]/255.
        red=faction=='Marakan'
        for role,base in (service|deck).items():
            onDeck=role in deck
            command=role=='Command'
            if red:base=dict(Command='632821',DutyBlue='563438',Service='725853',Engineering='4a3b36',Security='36252a').get(role,base)
            dark,trim=('221d24','dba268') if red else ('152332','bbd1de')
            accent=dict(Medical='b92f34',Security='b64d39',Engineering='ffa139',GROPOS='a4ae79',Command='f4cf86').get(role,colors[3])
            pal=np.array(list(map(rgb,[base,dark,trim,accent,'593c32' if not red else '291e23','15171c',colors[2]])),np.uint8)
            C=np.zeros(len(x),np.uint8)
            C[(key>1985)|(H>1555)]=1
            C[trunk&(H<1013)]=5
            C[trunk&(H<1000)&(H>970)&(X<42)&(z>0)]=2
            C[trunk&(z>0)&(abs(S-(62 if command else 0))<5)]=1
            yoke=H-(1370 if command else 1430)-(S*.45 if command else X*(-.36 if red else .17))
            if command and not red:yoke=H-1370
            C[trunk&(yoke>0)]=4 if command else 1
            C[trunk&(abs(yoke)<5)]=2 if command else 3
            C[arm&(axial< -62)]=1
            C[arm&(axial>218)]=1
            C[arm&(axial>182)&(axial<215)&(axial%12<5)]=2 if command else 3
            C[trunk&(z>0)&(abs(S+94)<37)&(abs(H-1295)<13)]=1
            C[trunk&(z>0)&(abs(S+94)<31)&(abs(H-1295)<4)]=2
            if command:
                C[leg]=1
                C[trunk&(z>0)&(abs(S-98)<32)&(abs(H-1332)<13)&(S%16<10)]=3
            elif onDeck:
                C[leg]=1
                C[arm&(abs(axial-60)<13)]=2
                C[trunk&(abs(H-1110)<16)]=2
                C[trunk&(abs(X-114)<14)&(H>1110)]=2
                C[trunk&(abs(X-114)<6)&(H>1110)]=5
            else:
                C[arm&(x<0)&(abs(axial)<18)]=3
                if role=='Medical':C[trunk&(z>0)&(abs(S-93)<37)&(abs(H-1305)<37)&((abs(S-93)<11)|(abs(H-1305)<11))]=3
            if command and not red:
                hide,trim=alliance_jacket(S,H,z,key,axial)
                pal[0]=rgb('254857')
                C[trunk|leg]=0
                C[arm]=0
                C[hide]=4
                C[trim]=6
                pal[4]=rgb('482e29')
                pal[6]=rgb('812536')
                breast=trunk&(z>0)&(abs(S-92)<40)
                C[breast&(abs(H-1341)<6)]=3
                buckle=trunk&(z>0)&(X<47)&(abs(H-994)<20)
                C[buckle]=3
                C[buckle&(X<41)&(abs(H-994)<15)]=5
                C[buckle&(abs(H-994)+X*.55<11)]=3
            if command and red:
                facing,band,cuff,edging,braid,stud=marakan_coat(X,H,z,key,axial)
                C[trunk|arm]=0
                C[leg|band|cuff]=1
                C[facing]=4
                pal[4]=rgb('401d20')
                C[edging|braid]=2
                C[stud]=3
            outside,offset=trouser_seam(x,h,z,key,size)
            C[outside&(abs(offset)<14)]=5
            C[outside&(abs(offset)<9)]=2 if command else 0 if onDeck else 3
            pix=pal[C]
            pix[patch]=logo[:,:3]*alpha+pal[2]*(1-alpha)
            if command and not red:
                pin=breast&((S-92)**2+(H-1385)**2<33**2)
                mark=emblem[np.clip(((1418-H[pin])/66*emblem.shape[0]).astype(int),0,emblem.shape[0]-1),
                            np.clip(((S[pin]-59)/66*emblem.shape[1]).astype(int),0,emblem.shape[1]-1)]
                a=mark[:,3:]/255.
                pix[pin]=mark[:,:3]*a+pix[pin]*(1-a)
            image=np.zeros((N,N,3),np.uint8)
            image[valid]=pix
            for _ in range(5):
                blank=image.max(2)==0
                image[blank]=cv2.dilate(image,np.ones((3,3),np.uint8))[blank]
            name=f'{faction}_{size}_{role}'
            assert cv2.imwrite(str(out/(name+'.png')),image)
            yield dict(name=name,role=role,faction=faction,body=size,bridgeOnly=command,mesh=f'SKM_{faction}_{size}_Flight' if onDeck else f'SKM_{size}_Duty',boots=f'SKM_{size}_'+('Boots' if onDeck else 'DutyBoots'),gloves=f'SKM_{size}_Gloves' if onDeck else '')
if __name__=='__main__':
    records=[r for size in ('Pilot','Zuri') for r in bake(size)]
    (out/'Wardrobe.json').write_text(json.dumps(records,indent=2))
