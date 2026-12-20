from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter
art=Path(__file__).resolve().parent
bronze=(170,101,58,255); gold=(248,200,132,255); dark=(60,31,24,255); bevel=(99,50,34,255)

def canvas(): return Image.new('RGBA',(1024,1024))
def finish(im, name, dims=(512,512)):
 shadow=Image.new('RGBA',im.size,(14,5,4,255))
 shadow.putalpha(im.getchannel('A').filter(ImageFilter.GaussianBlur(14)).point(lambda p: p//3))
 shadow.alpha_composite(im)
 shadow.resize(dims,Image.Resampling.LANCZOS).save(art/f'{name}.png')

def make():
 im=canvas(); draw=ImageDraw.Draw(im)
 outline=[(512,145),(804,260),(751,682),(512,858),(273,682),(220,260)]
 draw.polygon(outline,fill=(48,25,25),outline=dark,width=25)
 inner=[(512,172),(772,276),(719,663),(512,817),(305,663),(252,276)]
 draw.polygon(inner,fill=(87,35,36),outline=bronze,width=15)
 draw.line(inner[:2],fill=gold,width=8)
 draw.polygon([(512,247),(595,307),(512,367),(429,307)],fill=gold,outline=bronze,width=10)
 for i in range(4):
  y=391+i*79
  stripe=[(337,y+52),(512,y),(687,y+52),(678,y+83),(512,y+37),(346,y+83)]
  draw.polygon(stripe,fill=bronze,outline=dark,width=7)
  draw.line(stripe[:3],fill=gold,width=8)
 finish(im,'Rank_04')

if __name__=='__main__':make()
