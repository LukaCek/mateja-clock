#!/usr/bin/env python3
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
import sys
before,after,out=map(Path,sys.argv[1:4])
noto=Path('/usr/share/fonts/noto/NotoSans-Regular.ttf')
font=ImageFont.truetype(str(noto),20) if noto.exists() else ImageFont.load_default(size=20)
small=ImageFont.truetype(str(noto),16) if noto.exists() else ImageFont.load_default(size=16)
cases=[
 ('Album: prazen izbirnik je bil viden pred prvim prenosom',
  'width-320-photos-initial.png',(0,390,320,660)),
 ('Wi-Fi: po neuspešni zahtevi je gumb videti aktiven, a ne deluje',
  'failure-wifi-before-recovery.png',(0,0,320,355)),
 ('Počasna zahteva: druge akcije morajo biti jasno onemogočene',
  'slow-service-busy.png',(0,380,390,844))]
canvas=Image.new('RGB',(840,1390),'#171615');d=ImageDraw.Draw(canvas)
d.text((20,12),'Mateja Clock · dejanski prikaz Chromium, testni podatki',font=font,fill='white')
y=48
for label,name,crop in cases:
 d.text((20,y),label,font=small,fill='white');h=0
 for i,base in enumerate((before,after)):
  with Image.open(base/name) as image:
   pic=image.crop(crop);x=20+i*410
   d.text((x,y+26),('Pred popravkom','Po popravku')[i],font=small,fill='white')
   canvas.paste(pic,(x,y+48));h=max(h,pic.height)
 y+=h+65
canvas.crop((0,0,840,y)).save(out)
