from pathlib import Path
import json,hashlib
from PIL import Image
root=Path(__file__).resolve().parents[1]
src=Image.open(root/'assets/flower-source.png').convert('RGBA')
cells=[]
for y in range(2):
    for x in range(2):
        cell=src.crop((x*src.width//2,y*src.height//2,(x+1)*src.width//2,(y+1)*src.height//2))
        box=cell.getchannel('A').point(lambda alpha:255 if alpha>32 else 0).getbbox()
        assert box
        cells.append(cell.crop(box))
scale=min(96/max(c.width for c in cells),120/max(c.height for c in cells))
blob=bytearray(); tiles=[]
for i,c in enumerate(cells):
    c=c.resize((round(c.width*scale),round(c.height*scale)),Image.Resampling.LANCZOS)
    tile=Image.new('RGB',(120,136),'#f5f3ee')
    tile.paste(c,((120-c.width)//2,132-c.height),c)
    raw=bytearray()
    for r,g,b in tile.get_flattened_data():
        raw.extend((((r>>3)<<11)|((g>>2)<<5)|(b>>3)).to_bytes(2,'big'))
    # Preview the actual RGB565 conversion, not the original high-resolution art.
    pixels=[]
    for n in range(0,len(raw),2):
        v=int.from_bytes(raw[n:n+2],'big')
        pixels.append((((v>>11)&31)*255//31,((v>>5)&63)*255//63,(v&31)*255//31))
    tile.putdata(pixels);tile.save(root/f'assets/flower-frame-{i}.png')
    tiles.append(tile);blob.extend(raw)
assert len(blob)==4*120*136*2
(root/'assets/flower.bin').write_bytes(blob)
frames=[]
# Same phase schedule as firmware; includes periodic blink, sway and send response.
for step in range(40):
    base=Image.open(root/'assets/home.png').convert('RGB')
    frame=1 if step%30==29 else 2 if step%16<4 else 3 if 8<=step%16<12 else 0
    dy=[0,1,2,1,0,-1,-2,-1][step%8]
    base.paste(tiles[frame],(60,70+dy));frames.append(base)
frames[6].save(root/'assets/companion-home.png')
frames[0].save(root/'assets/companion-preview.gif',save_all=True,append_images=frames[1:],duration=200,loop=0,disposal=2)
win=Image.open(root/'assets/win_home.png').convert('RGB');win.paste(tiles[0],(60,70));win.save(root/'assets/companion-win-home.png')
contact=Image.open(root/'assets/onboarding-preview.png').convert('RGB')
report=json.loads((root/'evidence/assets-verification.json').read_text())
for i,screen in enumerate(report['screens']):
    if screen['screen'] in ['HOME','WIN_HOME','OFFLINE','WIN_OFFLINE','SENT']:
        page=Image.open(root/'assets'/(screen['screen'].lower()+'.png')).convert('RGB')
        page.paste(tiles[0],(60,70))
        contact.paste(page,((i%3)*240,(i//3)*320))
contact.save(root/'assets/onboarding-preview.png')
(root/'evidence/flower-verification.json').write_text(json.dumps({'frames':4,'width':120,'height':136,'bytes':len(blob),'sha256':hashlib.sha256(blob).hexdigest(),'runtime_region':[60,66,120,144]},indent=2))
print('Packed four flower frames:',len(blob),'bytes')
