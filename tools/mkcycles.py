import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import m68k
o=bytearray(65536)
for op in range(65536):
    i=m68k.decode(bytes([op>>8,op&255,0,2,0,0,0,0,0,0]),0)
    if i is None: o[op]=10; continue
    c=(i.cyc+i.cyc2)//2 if i.cyc2 else i.cyc
    o[op]=min(255,c)
open(sys.argv[1],'wb').write(o)
