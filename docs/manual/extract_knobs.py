# builds knobs.json from AmpEffect.cpp (ranges, labels, sections, option names) + FxUiHelp.inl (help lines)
import re,json,sys
src=open(sys.argv[1],encoding='utf8').read(); hl=open(sys.argv[2],encoding='utf8').read()
rng={m[0]:(float(m[1].rstrip('f')),float(m[2].rstrip('f'))) for m in re.findall(r'\{"(\w+)",\s*&?\w+,\s*([-\d.]+f?),\s*([-\d.]+f?)',src)}
a=src.index('kAmpMeta[]'); b=src.index('};',a)
rows=[]
for m in re.finditer(r'\{"(\w+)",\s*"([^"]*)",\s*"([^"]*)"((?:,\s*"[^"]*")*)\s*(?:,\s*\{([^}]*)\})?\}',src[a:b]):
    opts=re.findall(r'"([^"]*)"',(m[4] or '')+(m[5] or ''))
    rows.append(dict(key=m[1],label=m[2],group=m[3],opts=opts,range=rng.get(m[1])))
help={m[0]:m[1] for m in re.findall(r'\{\s*"(\w+)",\s*"(.*)"\s*\},?\s*$',hl,re.M)}
sel={m[0]:re.findall(r'"([^"]*)"',m[1]) for m in re.findall(r'n == "(\w+)"\).*?Kind::Selector,\s*\{([^}]*)\}',src)}
for r in rows: r['help']=help.get(r['key']); r['opts']=sel.get(r['key'],r['opts'])
json.dump(rows,open(sys.argv[3],'w',encoding='utf8'),indent=0,ensure_ascii=False)
print(len(rows),sum(1 for r in rows if r['range']),sum(1 for r in rows if r['help']))