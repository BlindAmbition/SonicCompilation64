"""mkscript.py SCRIPT.txt OUT.bin SEED EVERY [SHOT,SHOT,...] : packs a script for a ROM that was built with FLAVOR=test

SEED is for random input, checksums are printed EVERY so many frames, and the SHOTs are frames whose pictures are printed.
Lines of a script begin with a frame number:
    0 GAME G F       starts with game G (1: Sonic 1, 2: Sonic 2, 0: Mean Bean Machine); its first frame has the number F
    600 RA B         keys of both controllers from this frame on: U D L R A B C S, or - for none
    700 W FFFE10 0   writes a word to the memory of the Mega Drive; Y writes a byte
    800 RND 1        random input: 1 runs to the right and jumps, 2 anything, 3 many Spin Dashes, 4 beans, 0 stops it
    1 K 8            compares every eighth picture with that of a software renderer"""
import sys,struct
bits={'U':1,'D':2,'L':4,'R':8,'B':16,'C':32,'A':64,'S':128}
k=lambda s:sum(bits.get(c,0) for c in s)
R=[(0,struct.pack('>IBBBBII',0,5,0,0,0,0,int(sys.argv[4])))]
for l in open(sys.argv[1]):
    p=l.split()
    if len(p)<2 or l[0]=='#': continue
    f=int(p[0])
    if p[1]=='W': r=struct.pack('>IBBBBII',f,1,0,0,0,int(p[2],16),int(p[3],16))
    elif p[1]=='Y': r=struct.pack('>IBBBBII',f,2,0,0,0,int(p[2],16),int(p[3],16))
    elif p[1]=='RND': r=struct.pack('>IBBBBII',f,3,0,0,0,int(sys.argv[3]),int(p[2],16))
    elif p[1]=='E': r=struct.pack('>IBBBBII',f,5,0,0,0,0,int(p[2]))
    elif p[1]=='Q': r=struct.pack('>IBBBBII',f,8,0,0,0,int(p[2],16),0)
    elif p[1]=='T': r=struct.pack('>IBBBBII',f,9,0,0,0,0,0)
    elif p[1]=='K': r=struct.pack('>IBBBBII',f,10,0,0,0,0,int(p[2]))
    elif p[1]=='GAME': r=struct.pack('>IBBBBII',f,11,0,0,0,int(p[2]),int(p[3]))
    elif p[1]=='V': r=struct.pack('>IBBBBII',f,7,0,0,0,0,int(p[2]))
    elif p[1]=='M': r=struct.pack('>IBBBBII',f,6,0,0,0,int(p[2],16),int(p[3],16))
    else: r=struct.pack('>IBBBBII',f,0,k(p[1]),k(p[2]) if len(p)>2 else 0,0,0,0)
    R.append((f,r))
for s in sys.argv[5].split(',') if len(sys.argv)>5 and sys.argv[5] else []: R.append((int(s),struct.pack('>IBBBBII',int(s),4,0,0,0,0,0)))
R.sort(key=lambda x:x[0])
open(sys.argv[2],'wb').write(b''.join(r for _,r in R))
