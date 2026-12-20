"""Compile licensed DM Sans and Barlow Condensed fonts into PS4 glyph masks."""
from pathlib import Path
from PIL import ImageFont
import sys, zlib, struct
root=Path(sys.argv[1] if len(sys.argv)>1 else '/usr/share/fonts/truetype/artifacts')
sans=root/'dm-sans/DMSans_700Bold.ttf'
heading=root/'barlow-condensed/BarlowCondensed_700Bold_Italic.ttf'
out=bytearray()
for font,size in [(sans,22),(sans,28),(sans,36),(heading,48),(heading,76),(heading,136)]:
    face=ImageFont.truetype(str(font),size)
    cap=-face.getbbox("H",anchor="ls")[1]
    for c in range(32,256):
        char=chr(c if c<127 or (c>=160 and size<136) else 63)
        mask,(x,y)=face.getmask2(char, mode="L",anchor="ls")
        out.extend(struct.pack('<BBbbB',*mask.size,x,y+cap//2,round(face.getlength(char))))
        out.extend(bytes(mask))
Path(__file__).with_name("letters.dat").write_bytes(zlib.compress(out,9))
