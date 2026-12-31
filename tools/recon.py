#!/usr/bin/env python3
"""Dependency-free PE analyser for AI.exe recon.

Dumps architecture, sections, imports and DRM markers so we can choose a
proxy-DLL host and the correct build target (Win32 vs x64).
"""
import struct, sys, os, json

class PE:
    def __init__(self, path):
        with open(path, 'rb') as f:
            self.d = f.read()
        self.path = path
        self._parse()

    def u16(self, o): return struct.unpack_from('<H', self.d, o)[0]
    def u32(self, o): return struct.unpack_from('<I', self.d, o)[0]
    def u64(self, o): return struct.unpack_from('<Q', self.d, o)[0]

    def _parse(self):
        if self.d[:2] != b'MZ':
            raise ValueError('not a PE/MZ file')
        pe = self.u32(0x3C)
        if self.d[pe:pe+4] != b'PE\0\0':
            raise ValueError('bad PE signature')
        self.pe = pe
        coff = pe + 4
        self.machine = self.u16(coff)
        self.nsections = self.u16(coff + 2)
        self.timestamp = self.u32(coff + 4)
        self.opt_size = self.u16(coff + 16)
        self.characteristics = self.u16(coff + 18)
        opt = coff + 20
        self.opt = opt
        self.magic = self.u16(opt)
        self.pe32plus = (self.magic == 0x20b)
        self.entry = self.u32(opt + 16)
        if self.pe32plus:
            self.imagebase = self.u64(opt + 24)
            ddir = opt + 112
        else:
            self.imagebase = self.u32(opt + 28)
            ddir = opt + 96
        self.subsystem = self.u16(opt + (70 if self.pe32plus else 68))
        self.dllchar = self.u16(opt + (70 if self.pe32plus else 68) + 2)
        self.sizeofimage = self.u32(opt + 56)
        self.ndd = self.u32(opt + (108 if self.pe32plus else 92))
        self.datadir = [(self.u32(ddir + i*8), self.u32(ddir + i*8 + 4))
                        for i in range(min(self.ndd, 16))]
        # sections
        sh = opt + self.opt_size
        self.sections = []
        for i in range(self.nsections):
            o = sh + i*40
            name = self.d[o:o+8].rstrip(b'\0').decode('latin1')
            self.sections.append({
                'name': name,
                'vsize': self.u32(o+8), 'vaddr': self.u32(o+12),
                'rawsize': self.u32(o+16), 'rawptr': self.u32(o+20),
                'flags': self.u32(o+36),
            })

    def rva2off(self, rva):
        for s in self.sections:
            if s['vaddr'] <= rva < s['vaddr'] + max(s['vsize'], s['rawsize']):
                return s['rawptr'] + (rva - s['vaddr'])
        return None

    def cstr(self, off):
        if off is None or off >= len(self.d): return ''
        e = self.d.index(b'\0', off)
        return self.d[off:e].decode('latin1')

    def imports(self):
        rva, size = self.datadir[1]
        if not rva: return {}
        off = self.rva2off(rva)
        out = {}
        i = 0
        while True:
            o = off + i*20
            if o + 20 > len(self.d): break
            oft, _ts, _fc, nameRva, ft = struct.unpack_from('<IIIII', self.d, o)
            if not (oft or nameRva or ft): break
            dll = self.cstr(self.rva2off(nameRva))
            funcs = []
            thunk_rva = oft or ft
            to = self.rva2off(thunk_rva)
            if to is not None:
                step = 8 if self.pe32plus else 4
                j = 0
                while True:
                    v = self.u64(to + j*step) if self.pe32plus else self.u32(to + j*step)
                    if v == 0: break
                    ordbit = (1 << 63) if self.pe32plus else (1 << 31)
                    if v & ordbit:
                        funcs.append('#%d' % (v & 0xFFFF))
                    else:
                        funcs.append(self.cstr(self.rva2off(v) + 2 if self.rva2off(v) is not None else None))
                    j += 1
                    if j > 5000: break
            out[dll] = funcs
            i += 1
            if i > 500: break
        return out

MACHINE = {0x14c: 'x86 (32-bit)', 0x8664: 'x64 (64-bit)', 0x1c0: 'ARM', 0xaa64: 'ARM64'}
SUBSYS  = {2: 'WINDOWS_GUI', 3: 'WINDOWS_CUI'}

def main(path):
    pe = PE(path)
    print('=' * 70)
    print('FILE      :', path)
    print('SIZE      : %.2f MB' % (len(pe.d)/1024/1024))
    print('MACHINE   :', MACHINE.get(pe.machine, hex(pe.machine)))
    print('PE FORMAT :', 'PE32+' if pe.pe32plus else 'PE32')
    print('IMAGEBASE : 0x%08X' % pe.imagebase)
    print('ENTRY RVA : 0x%08X' % pe.entry)
    print('IMAGE SIZE: 0x%08X (%.2f MB)' % (pe.sizeofimage, pe.sizeofimage/1024/1024))
    print('SUBSYSTEM :', SUBSYS.get(pe.subsystem, pe.subsystem))
    aslr = bool(pe.dllchar & 0x40); nx = bool(pe.dllchar & 0x100)
    print('ASLR      :', aslr, '  DEP/NX:', nx, '  (DllChar=0x%04X)' % pe.dllchar)
    laa = bool(pe.characteristics & 0x20)
    print('LARGE_ADDR:', laa, '  (Characteristics=0x%04X)' % pe.characteristics)
    print()
    print('SECTIONS:')
    print('  %-10s %-10s %-10s %-10s %s' % ('name','vaddr','vsize','rawsize','flags'))
    for s in pe.sections:
        print('  %-10s 0x%08X 0x%08X 0x%08X 0x%08X' % (s['name'], s['vaddr'], s['vsize'], s['rawsize'], s['flags']))
    names = [s['name'] for s in pe.sections]
    drm = [n for n in names if n.lower() in ('.bind', '.steam', 'denuvo', '.arch')]
    print()
    print('DRM MARKER:', drm if drm else 'none obvious (no .bind Steam stub section)')
    print()
    imps = pe.imports()
    print('IMPORTS (%d DLLs):' % len(imps))
    for dll, fns in sorted(imps.items(), key=lambda kv: kv[0].lower()):
        print('  %-24s %3d funcs' % (dll, len(fns)))
    print()
    # proxy candidates: DLLs a mod can shadow from the game dir
    PROXY = ['dinput8.dll','winmm.dll','version.dll','dsound.dll','d3d11.dll',
             'dxgi.dll','xinput1_3.dll','xinput9_1_0.dll','wininet.dll','dbghelp.dll']
    low = {k.lower(): v for k, v in imps.items()}
    print('PROXY-DLL CANDIDATES (imported => shadowable from game dir):')
    for c in PROXY:
        if c in low:
            print('  [YES] %-18s (%d exports used: %s)' % (c, len(low[c]), ', '.join(low[c][:6])))
        else:
            print('  [ no] %s' % c)
    return pe

if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else r'C:\Program Files (x86)\Steam\steamapps\common\Alien Isolation\AI.exe')
