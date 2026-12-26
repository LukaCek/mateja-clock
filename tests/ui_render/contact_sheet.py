#!/usr/bin/env python3
"""Contact sheet of exact RGB565 framebuffer captures, scaled 2x nearest-neighbor."""
from pathlib import Path
import sys
from PIL import Image,ImageDraw,ImageFont
root=Path(sys.argv[1])
files=sorted(root.glob('*.ppm'))
if not files: raise RuntimeError('No framebuffer outputs')
font=ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf',16) if Path('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf').exists() else ImageFont.load_default()
for index in range(0,len(files),12):
    batch=files[index:index+12]
    sheet=Image.new('RGB',(3*340,((len(batch)+2)//3)*278),'#181818')
    draw=ImageDraw.Draw(sheet)
    for i,path in enumerate(batch):
        x=(i%3)*340+10;y=(i//3)*278+10
        with Image.open(path) as im: sheet.paste(im,(x,y))
        draw.text((x,y+242),path.stem.replace('_',' '),font=font,fill='white')
    sheet.save(root/f'contact-{index//12+1:02d}.png')
for path in files:
    with Image.open(path) as im: im.save(path.with_suffix('.png'))
