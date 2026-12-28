#!/usr/bin/env python3
# draw_extra_flags.py -- the flags mod's own flags (bin/mods/flags/flags/): those GoSquared's set lacks.
#   python3 scripts/draw_extra_flags.py bin/mods/flags/flags   (writes 9 BMPs and a preview beside the folder)
# The flags GoSquared's set lacks, drawn here at the set's size: a 24x24 icon, white,
# with the flag in its 22x16 middle (x 1..22, y 4..19).
from PIL import Image
W,H=22,16
def icon(px):
    im=Image.new('RGB',(24,24),(255,255,255))
    for y in range(H):
        for x in range(W): im.putpixel((1+x,4+y),px[y][x])
    return im
def field(c): return [[c]*W for _ in range(H)]
def put(f,x,y,c):
    if 0<=x<W and 0<=y<H: f[y][x]=c
RED=(204,0,0); YEL=(255,216,0); BLK=(0,0,0); GOLD=(255,206,0)
# Soviet Union: red, gold hammer and sickle with a star above, in the hoist's top corner
su=field(RED)
for x,y in [(4,1),(3,2),(4,2),(5,2),(4,3),(3,3),(5,3)]: put(su,x,y,YEL)          # star
for x,y in [(5,5),(6,6),(5,7),(4,8),(3,8),(2,7),(2,6)]: put(su,x,y,YEL)            # sickle
for x,y in [(3,5),(3,6),(4,6),(4,7),(5,8),(6,9)]: put(su,x,y,YEL)                  # hammer
# East Germany: black, red, gold; the emblem (hammer and compass in a ring of rye) in the middle
dd=[[BLK]*W for _ in range(5)]+[[(221,0,0)]*W for _ in range(6)]+[[GOLD]*W for _ in range(5)]
for y in range(H):
    for x in range(W):
        d=(x-10.5)**2+(y-7.5)**2
        if 2.6**2<=d<=4.1**2: dd[y][x]=GOLD
        elif d<2.6**2: dd[y][x]=(221,0,0)
for x,y in [(10,6),(11,6),(10,7),(11,8),(10,9),(12,9),(9,9)]: put(dd,x,y,GOLD)       # hammer and compass
# Zaire (1971-97): green, a yellow disc with an arm holding a torch's red flame
GRN=(0,153,68); zr=field(GRN)
for y in range(H):
    for x in range(W):
        if (x-10.5)**2+(y-7.5)**2<=5.2**2: zr[y][x]=YEL
for x,y in [(9,11),(10,10),(10,9),(11,8),(11,7)]: put(zr,x,y,(150,90,40))           # arm, torch
for x,y in [(11,6),(12,5),(11,4),(12,4),(12,3),(11,5)]: put(zr,x,y,RED)              # flame
# C.I.S. (1992): its blue field and the Commonwealth's gold emblem, a ring in the middle
BLU=(0,57,166); cis=field(BLU)
for y in range(H):
    for x in range(W):
        d=(x-10.5)**2+(y-7.5)**2
        if 3.2**2<=d<=4.6**2: cis[y][x]=GOLD
for x,y in [(10,7),(11,7),(10,8),(11,8)]: put(cis,x,y,GOLD)
# Yugoslavia: GoSquared's draws a chequered shield on it (read as Croatia's: a player's report,
# 2026-11-25). 96/97's is FR Yugoslavia's (1992-2006): blue, white, red and nothing else;
# 1984-85's SFR Yugoslavia's: the same with the red star, edged in gold, across the stripes.
BLU=(0,56,147); WHT=(255,255,255); YRED=(206,17,38)
yu=[[BLU]*W for _ in range(5)]+[[WHT]*W for _ in range(6)]+[[YRED]*W for _ in range(5)]
yus=[row[:] for row in yu]
star=[(10,3),(11,3),(10,4),(11,4),(9,5),(10,5),(11,5),(12,5),(6,6),(7,6),(8,6),(9,6),(10,6),(11,6),(12,6),(13,6),(14,6),(15,6),
      (7,7),(8,7),(9,7),(10,7),(11,7),(12,7),(13,7),(14,7),(8,8),(9,8),(10,8),(11,8),(12,8),(13,8),
      (8,9),(9,9),(10,9),(11,9),(12,9),(13,9),(7,10),(8,10),(9,10),(12,10),(13,10),(14,10),(7,11),(8,11),(13,11),(14,11)]
for x,y in star: put(yus,x,y,YRED)
for x,y in star:                                        # (its gold edge, all round)
    for dx,dy in [(-1,0),(1,0),(0,-1),(0,1)]:
        if (x+dx,y+dy) not in star: put(yus,x+dx,y+dy,GOLD)
# The moon mod's planets (docs/MOON.md): MOON, MERCURY and VENUS, a disc on black space with a few
# stars -- the demo has no flags, so these are ours. flags.json's mods.moon gives them to the planets'
# clubs; the national teams find them by name.
SPACE=(8,8,32); STAR=(230,230,255)
def planet(body, shade, marks=()):
    f=field(SPACE)
    for x,y in [(2,2),(18,1),(20,12),(3,13),(16,14),(1,8),(21,5)]: put(f,x,y,STAR)
    for y in range(H):
        for x in range(W):
            d=(x-10.5)**2+(y-7.5)**2
            if d<=6.2**2: f[y][x]=shade if (x-8.5)**2+(y-5.5)**2>4.6**2 and d>4.4**2 else body
    for x,y in marks: put(f,x,y,shade)
    return f
moon=planet((205,205,210),(150,150,160),[(9,5),(13,8),(12,9),(8,10),(11,4)])
mercury=planet((176,150,128),(122,102,90),[(10,6),(13,9),(8,9)])
venus=planet((240,212,140),(196,160,90),[(7,7),(8,7),(12,10),(13,10),(14,10)])
import sys
out=sys.argv[1]
for name,f in [('Soviet-Union',su),('East-Germany',dd),('Zaire',zr),('CIS',cis),('Yugoslavia',yu),('Yugoslavia-SFR',yus),
               ('Moon',moon),('Mercury',mercury),('Venus',venus)]:
    icon(f).save(f'{out}/{name}.bmp')
big=Image.new('RGB',(6*22*8+50,16*8),(40,120,40))
for i,(name,f) in enumerate([('Soviet-Union',su),('East-Germany',dd),('Zaire',zr),('CIS',cis),('Yugoslavia',yu),('Yugoslavia-SFR',yus)]):
    big.paste(icon(f).crop((1,4,23,20)).resize((176,128),Image.NEAREST),(i*186,0))
big.save(out+'/../../extra_flags_preview.png') if '--preview' in sys.argv else None
