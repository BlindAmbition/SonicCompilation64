"""Where each program lives inside the 3 MB compilation image."""
import analyze
import os
def numbers(name):
    f=os.path.join(os.path.dirname(os.path.abspath(__file__)),name)
    return [int(x,16) for x in open(f).read().split()] if os.path.exists(f) else []
def extras(g):
    """entry points seen at run time that static analysis cannot derive"""
    return numbers('entries_%s.txt'%g)
def places(g):
    """addresses where routines or data begin; they help the analysis to tell code from data"""
    return {a:'%06X'%a for a in numbers('places_%s.txt'%g)}
def load(rom, which):
    if which=='s1':
        return analyze.Program('s1',rom,[(0x200200,0x21D700),(0x271990,0x280000),(0x290000,0x290700)],[0x200200,0x200AC4,0x2010DA],places('s1'),extra=[0x2014C8,0x290000,0x290004,0x290008,0x29000C,0x290010,0x290014,0x290018,0x29001C,0x290020,0x290024]+extras(which))
    if which=='s2':
        return analyze.Program('s2',rom,[(0x200,0x42D50),(0xEC000,0xEC0E8)],[0x206,0x3CE,0xF1C],places('s2'),extra=[0x1566]+extras(which))
    if which=='mbm':
        return analyze.Program('mbm',rom,[(0x100200,0x123C24)],[0x100200,0x10054E,0x1007B4],places('mbm'),extra=[0x123862]+extras(which))
