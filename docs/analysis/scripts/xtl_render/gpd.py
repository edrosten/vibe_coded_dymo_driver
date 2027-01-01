import sys,re
def parse(p):
    t=open(p,encoding='latin-1').read()
    i=t.index('*Feature: PaperSize'); j=t.index('*Feature: Halftone')
    s=t[i:j]; res=[]
    for m in re.finditer(r'\*Option:\s*(\S+)(.*?)(?=\*Option:|\Z)',s,re.S):
        n,b=m.group(1),m.group(2)
        g=lambda k:tuple(int(x) for x in re.search(k+r':\s*PAIR\(\s*(\d+)\s*,\s*(\d+)\s*\)',b).groups()) if re.search(k+r':\s*PAIR',b) else None
        res.append((n,g(r'\*PageDimensions'),g(r'\*PrintableArea'),g(r'\*PrintableOrigin'),g(r'\*MinSize'),g(r'\*MaxSize'),re.search(r'MaxPrintableWidth:\s*(\d+)',b)))
    return res
a=parse(sys.argv[1]); b=parse(sys.argv[2])
da={x[0]:x for x in a}; db={x[0]:x for x in b}
print("| Option | page WxL | printable WxL | origin X,Y | bytes/line | in 300 | in 500 |")
seen=[]
for x in b+a:
    if x[0] in seen: continue
    seen.append(x[0])
    if x[1] is None:
        print("CUSTOM",x[0], 'xtl300' if x[0] in da else '', da.get(x[0]) and (da[x[0]][4],da[x[0]][5],da[x[0]][6].group(1)), db.get(x[0]) and (db[x[0]][4],db[x[0]][5],db[x[0]][6].group(1))); continue
    same = (x[0] in da and x[0] in db and da[x[0]][1:4]==db[x[0]][1:4])
    for src,d in (('300',da),('500',db)):
        if x[0] in d:
            y=d[x[0]]
            if src=='500' and same: continue
            print(f"| {y[0]} | {y[1][0]}x{y[1][1]} | {y[2][0]}x{y[2][1]} | {y[3][0]},{y[3][1]} | {(y[2][0]+7)//8} | {'both' if same else src} |")
