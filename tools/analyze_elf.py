"""Static analysis of a PSP (Allegrex MIPS) ELF: headers, module info, imports, opcode mix."""
import struct, sys, collections

path = sys.argv[1]
d = open(path, 'rb').read()
print('magic', d[:4], 'size', len(d))
if d[:4] != b'\x7fELF':
    sys.exit('not a plain ELF (encrypted ~PSP?)')

(e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags, e_ehsize,
 e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from('<HHIIIIIHHHHHH', d, 16)
print(f'type=0x{e_type:x} (2=EXEC,0xFFA0=PRX) machine={e_machine} entry=0x{e_entry:08x} flags=0x{e_flags:08x}')

phdrs = []
for i in range(e_phnum):
    p = struct.unpack_from('<8I', d, e_phoff + i * e_phentsize)
    phdrs.append(p)
    print('  PH type=0x%x off=0x%x vaddr=0x%08x paddr=0x%08x filesz=0x%x memsz=0x%x flags=%d align=%d' % p)

secs = []
for i in range(e_shnum):
    secs.append(struct.unpack_from('<10I', d, e_shoff + i * e_shentsize))
shstr = secs[e_shstrndx] if secs else None
def name(off):
    o = shstr[4] + off
    return d[o:d.index(b'\0', o)].decode()
S = {}
for s in secs:
    n = name(s[0]) if shstr else '?'
    S[n] = s
    print(f'  SEC {n:24s} type=0x{s[1]:x} addr=0x{s[3]:08x} off=0x{s[4]:x} size=0x{s[5]:x}')

base = phdrs[0][2]
foff0 = phdrs[0][1]
def v2o(va):
    for p in phdrs:
        if p[0] == 1 and p[2] <= va < p[2] + p[4]:
            return p[1] + va - p[2]
    raise ValueError(hex(va))
def cstr(va):
    o = v2o(va); return d[o:d.index(b'\0', o)].decode('ascii', 'replace')

# Module info: section .rodata.sceModuleInfo, or paddr of first PH for PRX
mi_va = S['.rodata.sceModuleInfo'][3] if '.rodata.sceModuleInfo' in S else None
if mi_va is None and e_type == 0xFFA0:
    mi_va = phdrs[0][3] & 0x7fffffff
if mi_va is not None:
    o = v2o(mi_va) if e_type != 0xFFA0 else foff0 + mi_va
    attr, ver, nm, gp, ent, ent_end, stub, stub_end = struct.unpack_from('<HH28sIIIII', d, o)
    print(f'module "{nm.rstrip(b"\0").decode()}" attr=0x{attr:x} ver=0x{ver:x} gp=0x{gp:08x}')
    print(f'  exports 0x{ent:08x}-0x{ent_end:08x} imports 0x{stub:08x}-0x{stub_end:08x}')

    libs = []
    a = stub
    while a < stub_end:
        o = v2o(a)
        lname, lver, lattr, esz, nvar, nfunc, nids, funcs = struct.unpack_from('<IHHBBHII', d, o)
        libs.append((cstr(lname) if lname else '?', nfunc, nvar, nids, funcs))
        a += esz * 4
    tot = 0
    print(f'imports: {len(libs)} libraries')
    for ln, nf, nv, nids, funcs in libs:
        tot += nf
        nidlist = struct.unpack_from(f'<{nf}I', d, v2o(nids)) if nf else ()
        print(f'  {ln:28s} funcs={nf:3d} vars={nv}  stubs@0x{funcs:08x}  nids={" ".join("%08X" % n for n in nidlist)}')
    print('total imported funcs', tot)

# Opcode mix across executable sections
text = [s for n, s in S.items() if s[2] & 4 and s[1] == 1]  # SHF_EXECINSTR, PROGBITS
cnt = collections.Counter(); total = 0
jr_ra = jr_other = jalr = 0
for s in text:
    for (w,) in struct.iter_unpack('<I', d[s[4]:s[4] + s[5] - s[5] % 4]):
        total += 1
        op = w >> 26
        if op == 0x11: cnt['FPU (COP1)'] += 1
        elif op in (0x31, 0x39): cnt['FPU load/store'] += 1
        elif op in (0x12, 0x18, 0x19, 0x1b, 0x34, 0x36, 0x37, 0x3c): cnt['VFPU arith'] += 1
        elif op in (0x32, 0x3a, 0x35, 0x3d, 0x3e): cnt['VFPU load/store'] += 1
        elif op == 0x1f: cnt['SPECIAL3 (ext/ins/seb/seh/wsbh)'] += 1
        elif op == 0x1c: cnt['SPECIAL2 (Allegrex: clz/madd/max/min)'] += 1
        elif op == 0 and (w & 0x3f) == 0x08:
            if (w >> 21) & 31 == 31: jr_ra += 1
            else: jr_other += 1
        elif op == 0 and (w & 0x3f) == 0x09: jalr += 1
        elif op == 0 and (w & 0x3f) == 0x0c: cnt['syscall'] += 1
print(f'instructions in exec sections: {total}')
for k, v in cnt.most_common():
    print(f'  {k:40s} {v:7d}  ({100*v/total:.2f}%)')
print(f'  jr $ra {jr_ra}, jr <other> (switch tables / tail calls) {jr_other}, jalr (indirect calls) {jalr}')

rel = [n for n in S if n.startswith('.rel')]
print('relocation sections:', rel or 'none')
