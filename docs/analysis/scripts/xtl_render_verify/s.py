import pefile,re
B="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
pe=pefile.PE(B+"i386/xtl300.dll")
for va in (0x700013bc,0x700013cc,0x700013d4,0x700013a0,0x700013b0,0x700013e4):
    print(hex(va),pe.get_data(va-0x70000000,32).split(b"\0")[0])
# GPD tables
for g in ("xtl300","xtl500"):
    t=open(g+".gpd.txt",encoding="latin-1").read()
    t=t[t.index("*Feature: PaperSize"):t.index("*Feature: Halftone")]
    for m in re.finditer(r"\*Option:\s*(\S+)\s*\{(.*?)\n\s*\}\s*(?=\*Option|\}|$)",t,re.S):
        n,b=m.groups()
        pd=re.search(r"PageDimensions: PAIR\(\s*(\d+)\s*,\s*(\d+)",b); pa=re.search(r"PrintableArea: PAIR\(\s*(\d+)\s*,\s*(\d+)",b); po=re.search(r"PrintableOrigin: PAIR\(\s*(\d+)\s*,\s*(\d+)",b)
        if pd: print(g,n,pd.groups(),pa.groups(),po.groups(),(int(pa.group(1))+7)//8)
        else: print(g,n," ".join(b.split()))
