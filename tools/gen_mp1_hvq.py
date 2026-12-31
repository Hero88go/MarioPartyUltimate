"""Writes src/RecompiledPatches/mp1_hvq.c (ROM-derived, not in git) for src/src/game/mp1_backgrounds.cpp: Mario Party's board
picture decoder, func_8007F54C and what it calls, out of its recompiled code (engines/mp1/RecompiledFuncs, build_mp1.cmd recompile)."""
import glob, os, re
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = {}
for f in glob.glob(os.path.join(ROOT, 'engines', 'mp1', 'RecompiledFuncs', '*.c')):
    for m in re.finditer(r'^RECOMP_FUNC void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{.*?^;\}', open(f, encoding='utf8').read(), re.M | re.S):
        src[m[1]] = m[0]
todo, seen = ['func_8007F54C', 'func_8007FAC0'], []
while todo:
    n = todo.pop()
    if n not in seen:
        seen.append(n)
        todo += re.findall(r'^\s+(\w+)\(rdram, ctx\);', src[n], re.M)
o = '#include "recomp.h"\n' + ''.join(f'static void mp1hvq_{n}(uint8_t* rdram, recomp_context* ctx);\n' for n in seen)
for n in seen:
    o += re.sub(r'\b(%s)\b' % '|'.join(seen), r'mp1hvq_\1', src[n].replace('RECOMP_FUNC void ', 'static void ', 1)) + '\n'
o += 'void mp1hvq_init(uint8_t* rdram, recomp_context* ctx) { mp1hvq_func_8007FAC0(rdram, ctx); }\nvoid mp1hvq_tile(uint8_t* rdram, recomp_context* ctx) { mp1hvq_func_8007F54C(rdram, ctx); }\n'
open(os.path.join(ROOT, 'src', 'RecompiledPatches', 'mp1_hvq.c'), 'w', encoding='utf8').write(o)
