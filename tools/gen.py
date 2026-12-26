import gzip
from PIL import Image,ImageDraw,ImageFont
f=ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',9)
ch=[chr(c) for c in range(32,127)]+[chr(c) for c in range(0x410,0x450)]+['Ё','ё','°']
pos=[0];col=[]
for c in ch:
    i=Image.new('1',(20,14));d=ImageDraw.Draw(i);d.fontmode='1';d.text((4,1),c,font=f,fill=1);p=i.load()
    cs=[sum((1<<y) for y in range(12) if p[x,y]) for x in range(20)]
    if c==' ': cs=[0,0]
    else:
        while cs and cs[0]==0: cs.pop(0)
        while cs and cs[-1]==0: cs.pop()
    col+=cs;pos.append(len(col))
def arr(t,n,v,w=24): return f'const {t} {n}[{len(v)}] PROGMEM = {{\n'+',\n'.join(','.join(map(str,v[i:i+w])) for i in range(0,len(v),w))+'};\n'
pg=gzip.compress(open('page.html','rb').read(),9,mtime=0)
data='// Шрифт: латиница и кириллица\n'+arr('uint16_t','FPOS',pos)+arr('uint16_t','FCOL',col)+'// Страница настроек, сжатая\n'+arr('uint8_t','PAGE',list(pg),32)
s=open('src10.ino').read().replace('//@DATA@',data)
open('fen.ino','w').write(s); print(len(ch),len(col),len(pg),len(s))
