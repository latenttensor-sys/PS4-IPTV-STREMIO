# NATIVE5: fields.py <outdir> <out.jpg> clip... : source A | source B | F (A->B) | -G at B | chosen | made
import sys
from PIL import Image, ImageDraw
d=sys.argv[1]; rows=[]
for c in sys.argv[3:]:
    t=open(f'{d}/{c}.txt').read().split()
    ims=[]
    for k in ['a','b','made']: ims.append((k,Image.open(f'{d}/{c}-{k}.pgm').convert('RGB')))
    for k in ['F','G','O']: ims.append((k,Image.open(f'{d}/{c}-{k}.ppm')))
    W=640; r=Image.new('RGB',(3*W,2*360))
    w,h=ims[0][1].size
    for i,(k,im) in enumerate(ims):
        im=im.resize((W,360),Image.NEAREST if k in 'FGO' else Image.BILINEAR); q=ImageDraw.Draw(im); q.text((4,4),c+' '+k,fill=(255,0,0))
        x,y=int(t[2])*W//w,int(t[3])*360//h; q.rectangle((x,y,x+64*W//w,y+64*360//h),outline=(0,0,0)); r.paste(im,((i%3)*W,(i//3)*360))
    rows.append(r)
o=Image.new('RGB',(rows[0].width,sum(r.height for r in rows))); y=0
for r in rows: o.paste(r,(0,y)); y+=r.height
o.save(sys.argv[2],quality=85)
