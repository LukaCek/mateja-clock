#!/usr/bin/env python3
"""Build a labeled sheet from archived actual renderer failure/fixed captures."""
import argparse
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
p=argparse.ArgumentParser()
p.add_argument('first',type=Path);p.add_argument('titles',type=Path)
p.add_argument('home',type=Path);p.add_argument('fixed',type=Path)
p.add_argument('output',type=Path);a=p.parse_args()
cases=[
 ("Volume: stale pixels after narrow fill",a.first/'seed_9_step_4_alarm_volume_partial_actual.png',a.fixed/'seed_9_step_4_alarm_volume_partial_fixed.png'),
 ("Catalog: page vanished after remote list shrank",a.first/'seed_7_step_22_sound_catalog_page_valid_expected.png',a.fixed/'seed_7_step_22_sound_catalog_page_valid_fixed.png'),
 ("Catalog: font-unsupported title appeared blank",a.titles/'seed_9_step_5_title_visible_emoji_only_expected.png',a.fixed/'seed_9_step_5_title_visible_emoji_only_fixed.png'),
 ("Installed melody: long version overlaps title",a.titles/'seed_9_step_100_title_version_overlap_actual.png',a.fixed/'seed_9_step_100_title_version_overlap_fixed.png'),
 ("Home: storage warning obscured Wi-Fi icon",a.home/'seed_0_step_0_home_storage_preserves_wifi_expected.png',a.fixed/'seed_0_step_0_home_storage_preserves_wifi_fixed.png')]
font=ImageFont.load_default(size=20)
small=ImageFont.load_default(size=16)
im=Image.new('RGB',(1010,410*len(cases)+48),'#181818');d=ImageDraw.Draw(im)
d.text((20,12),'Actual 320×240 RGB565 framebuffer captures · synthetic fixtures',font=font,fill='white')
for j,(label,before,after) in enumerate(cases):
    y=48+j*410;d.text((20,y),label,font=font,fill='white')
    for k,path in enumerate((before,after)):
        x=20+k*495;d.text((x,y+28),('Before fix','After fix')[k],font=small,fill='white')
        with Image.open(path) as frame:
            im.paste(frame.resize((480,360),Image.Resampling.NEAREST),(x,y+48))
im.save(a.output)
