"""Print each thread of a process: CPU time, and its instruction pointer sampled a few times
with the module it falls in. usage: python -I tools/host_threads.py <pid> (Windows; a hung or busy game)"""
import ctypes as C, ctypes.wintypes as W, sys, time

k = C.WinDLL("kernel32", use_last_error=True)
psapi = C.WinDLL("psapi")
pid = int(sys.argv[1])

class THREADENTRY32(C.Structure):
    _fields_ = [("dwSize", W.DWORD), ("cntUsage", W.DWORD), ("th32ThreadID", W.DWORD),
                ("th32OwnerProcessID", W.DWORD), ("tpBasePri", W.LONG), ("tpDeltaPri", W.LONG),
                ("dwFlags", W.DWORD)]

class M128(C.Structure):
    _fields_ = [("lo", C.c_uint64), ("hi", C.c_int64)]

class CONTEXT(C.Structure):                     # x64 CONTEXT, 16-byte aligned by the caller
    _fields_ = [("P", C.c_uint64 * 6), ("ContextFlags", W.DWORD), ("MxCsr", W.DWORD),
                ("Seg", C.c_uint16 * 6), ("EFlags", W.DWORD), ("Dr", C.c_uint64 * 6),
                ("Rax", C.c_uint64), ("Rcx", C.c_uint64), ("Rdx", C.c_uint64), ("Rbx", C.c_uint64),
                ("Rsp", C.c_uint64), ("Rbp", C.c_uint64), ("Rsi", C.c_uint64), ("Rdi", C.c_uint64),
                ("R", C.c_uint64 * 8), ("Rip", C.c_uint64), ("Flt", C.c_byte * 512),
                ("V", M128 * 26), ("Dbg", C.c_uint64 * 6)]

class MI(C.Structure):
    _fields_ = [("base", C.c_void_p), ("size", W.DWORD), ("entry", C.c_void_p)]

CONTEXT_CONTROL_INT = 0x100001 | 0x100002
hp = k.OpenProcess(0x0410, False, pid)          # QUERY_INFORMATION | VM_READ
mods = (C.c_void_p * 512)(); need = W.DWORD()
psapi.EnumProcessModules(hp, mods, C.sizeof(mods), C.byref(need))
modinfo = []
for m in mods[: need.value // 8]:
    name = C.create_unicode_buffer(260); psapi.GetModuleBaseNameW(hp, C.c_void_p(m), name, 260)
    mi = MI(); psapi.GetModuleInformation(hp, C.c_void_p(m), C.byref(mi), C.sizeof(mi))
    modinfo.append((mi.base or 0, mi.size, name.value))

def where(a):
    for base, size, name in modinfo:
        if base <= a < base + size:
            return f"{name}+0x{a - base:X}"
    return f"0x{a:X}"

snap = k.CreateToolhelp32Snapshot(4, 0)
te = THREADENTRY32(); te.dwSize = C.sizeof(te)
tids = []
ok = k.Thread32First(snap, C.byref(te))
while ok:
    if te.th32OwnerProcessID == pid: tids.append(te.th32ThreadID)
    ok = k.Thread32Next(snap, C.byref(te))

buf = C.create_string_buffer(C.sizeof(CONTEXT) + 16)
ctx = CONTEXT.from_address((C.addressof(buf) + 15) & ~15)
for tid in tids:
    ht = k.OpenThread(0x0002 | 0x0008 | 0x0040, False, tid)   # SUSPEND | GET_CONTEXT | QUERY
    ft = [W.FILETIME() for _ in range(4)]
    k.GetThreadTimes(ht, *[C.byref(f) for f in ft])
    cpu = sum((f.dwHighDateTime << 32 | f.dwLowDateTime) for f in ft[2:]) / 1e7
    rips = []
    for _ in range(5):
        k.SuspendThread(ht)
        ctx.ContextFlags = CONTEXT_CONTROL_INT
        if k.GetThreadContext(ht, C.byref(ctx)):    # on failure ctx still holds the last thread's
            rips.append(ctx.Rip)
        k.ResumeThread(ht)
        time.sleep(0.05)
    print(f"tid {tid:6} cpu {cpu:9.1f}s  " + "  ".join(sorted({where(r) for r in rips})))
