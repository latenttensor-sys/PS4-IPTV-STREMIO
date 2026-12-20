# NATIVE5: same.py <w> <h> <step> <frames.yuv> <pair> <k> <x> <y> <size> <out.jpg> label=made.pgm ... : the same crop of A | real | made... | B
import sys
from PIL import Image, ImageDraw
w,h,step=map(int,sys.argv[1:4]); pair,k,x,y,S=map(int,sys.argv[5:10]); F=w*h*3//2
def fr(i):
    with open(sys.argv[4],'rb') as f: f.seek(F*i); return Image.frombytes('L',(w,h),f.read(w*h))
ims=[('A',fr(pair*step)),('real',fr(pair*step+k))]+[(a.split('=')[0],Image.open(a.split('=')[1])) for a in sys.argv[11:]]+[('B',fr(pair*step+step))]
o=Image.new('L',((S+4)*len(ims),S))
for i,(n,im) in enumerate(ims):
    p=im.crop((x,y,x+S,y+S)); ImageDraw.Draw(p).text((3,3),n,fill=255,stroke_width=1,stroke_fill=0); o.paste(p,(i*(S+4),0))
o.save(sys.argv[10],quality=88)
