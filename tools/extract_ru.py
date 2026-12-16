# lists Russian u8"..." literals of src/ (for the English table in src/ui/lang.cpp)
import re, io, glob, json, sys
tot = {}
for f in sorted(glob.glob('src/**/*.cpp', recursive=True) + glob.glob('src/**/*.h', recursive=True)):
    if f.endswith('lang.cpp'):
        continue
    s = io.open(f, encoding='utf-8').read()
    for m in re.findall(r'u8"((?:[^"\\]|\\.)*)"', s):
        if re.search('[Ѐ-ӿ]', m):
            tot.setdefault(m, f)
print(len(tot), sum(len(x) for x in tot), file=sys.stderr)
io.open(sys.argv[1], 'w', encoding='utf-8').write(json.dumps(tot, ensure_ascii=False, indent=0))
