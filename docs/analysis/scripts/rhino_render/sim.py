# Re-implementation of the rhino6000/6500 OEM plug-in encoder as read from the decompilation.
import sys
T={ "6000":dict(NL=75,ML=55,AT=7,MINC=0,MINA=0,MINLEN=125,HEAD=128,CONT=6,
      A=[42,33,21,0,0],B=[46,40,32,16,0],autocut=0,f8d=1,f8e=1,f8f=0,f90=1,f91=1,f92=1,f93=0),
    "6500":dict(NL=75,ML=55,AT=14,MINC=0,MINA=0,MINLEN=105,HEAD=128,CONT=6,
      A=[42,32,21,0,0],B=[49,39,28,14,0],autocut=1,f8d=1,f8e=1,f8f=0,f90=0,f91=1,f92=1,f93=1)}
W={"6":0,"9":1,"12":2,"18":3,"24":4}
CHAIN={0:{5:0xC0,6:0x01,9:0x80,10:0x03},1:{4:0x80,5:0x03,10:0x70},2:{4:0x07,11:0xE0},3:{2:0x07,13:0xE0},4:{0:0x0E,15:0xE0}}
def bitrev(b): return int('{:08b}'.format(b)[::-1],2)
class Enc:
    def __init__(s,model,width,wpix,custom=False,align="Centered",continuous=False,cut="CutAtPageEnd",tape=0):
        s.c=T[model]; s.wi=W[width]; s.wpix=wpix; s.custom=custom; s.align=align; s.cont=continuous
        s.cut=cut if model=="6500" else None   # 6000 GPD has no CutOptions feature
        s.out=[]; s.page=1; s.pending=0; s.tab=0xffff; s.buf=[]; s.lines=0; s.lablen=0; s.tape=tape
    def w(s,b,note): s.out.append((bytes(b),note))
    def feed(s,n,note):
        if n==0: return
        s.w([0x1b,0x44,0],note+": ESC D 0")
        s.w([0x16]*n,"%d x SYN (written one byte per call)"%n)
    def pad(s): r=s.wpix&7; return (8-r) if r else 0
    def chain(s):
        n=s.c["HEAD"]//8; d=[0]*n if s.c["f91"] else [0x99]*n
        if s.c["f91"]:
            for k,v in CHAIN[s.wi].items(): d[k]=v
        s.w([0x1b,0x42,0,0x1b,0x44,n,0x16]+d,"chain mark")
    def startdoc(s):
        s.lines=0; s.w([s.wi+1],"PRIVATE width code (for language monitor)")
        s.w([0x1b,0x43,s.tape],"Unidrv: GPD TapeCassetteColor CmdSelect (position is INFERENCE)")
    def startpage(s):
        c=s.c
        if s.page<2:
            if c["f8f"] and s.cont: s.chain()
        else:
            if (not c["autocut"]) or s.cut!="CutAtPageEnd": s.chain()
            else:
                if s.lablen<c["MINLEN"]: s.feed(c["MINLEN"]-s.lablen,"pad to min label length")
                s.feed(c["ML"],"feed to cutter"); s.w([0x1b,0x45],"ESC E cut"); s.lablen=0
            s.tab=0xffff
        if s.cont:
            if c["CONT"]: s.feed(c["CONT"],"continuous gap"); s.lablen+=c["CONT"]
            return
        n=c["NL"]-c["ML"] if (s.page==1 or (c["autocut"] and s.cut=="CutAtPageEnd")) else c["NL"]
        s.feed(n,"leader"); s.lablen+=n
    def shift(s):
        v=(s.c["A"] if s.custom else s.c["B"])[s.wi]
        if s.align!="RightAligned": v-=s.pad()
        return v
    def line(s,src):
        n=s.c["HEAD"]//8
        bits=int.from_bytes(bytes(src),"big"); L=len(src)*8; sh=s.shift()
        # MSB-first bit stream shifted towards higher bit positions by sh, truncated to n bytes
        tot=n*8
        if sh>=0: v=(bits<<(tot-L))>>sh if tot>=L else (bits>>(L-tot))>>sh
        else: v=((bits<<(tot-L)) if tot>=L else (bits>>(L-tot)))<<(-sh)
        v&=(1<<tot)-1
        d=list(v.to_bytes(n,"big"))
        if not any(d): s.pending+=1; return
        s.feed(s.pending,"blank run"); s.pending=0
        if s.c["f92"]:
            d=d[::-1]
            if n%2==1: d[n//2]=bitrev(d[n//2])
        first=next(i for i,b in enumerate(d) if b); trail=next(i for i,b in enumerate(d[::-1]) if b)
        if first!=s.tab: s.tab=first; s.w([0x1b,0x42,first],"ESC B dot tab")
        k=n-trail-first
        s.w([0x1b,0x44,k,0x16],"ESC D n, SYN"); s.w(d[first:first+k],"line data")
    def filtergraphics(s,src):
        s.lines+=1; s.lablen+=1
        src=list(src); src[-1]&=(0xff<<s.pad())&0xff
        buffered = (s.align=="LeftAligned") if s.c["f8d"] else (s.align!="RightAligned")
        if buffered: s.buf.append(src)
        else: s.line(src)
    def sendpage(s):
        c=s.c
        buffered = (s.align=="LeftAligned") if c["f8d"] else (s.align!="RightAligned")
        if buffered:
            m=c["MINA"] if s.align=="LeftAligned" else c["MINC"]
            if s.lines<m: s.feed(m-s.lines,"min page")
            for l in s.buf[::-1]: s.line([bitrev(b) for b in l[::-1]])
            s.buf=[]
        if s.cont:
            if c["f8e"]: s.feed(s.pending,"blank run"); s.pending=0
            else: s.lablen-=s.pending
            if c["CONT"]: s.lablen+=c["CONT"]; s.feed(c["CONT"],"continuous gap")
        else:
            s.feed(s.pending,"blank run"); s.pending=0
            n=c["NL"] if s.align=="Centered" else c["AT"]
            if s.align=="RightAligned" and s.lines<c["MINA"]: n+=c["MINA"]-s.lines
            s.feed(n,"trailer"); s.lablen+=n
        s.page+=1; s.lines=0; s.pending=0
    def enddoc(s):
        c=s.c
        if c["f8e"] or not s.cont: s.feed(s.pending,"blank run"); s.pending=0
        if s.lablen<c["MINLEN"]:
            if c["f90"] and s.cont: s.chain()
            s.feed(c["MINLEN"]-s.lablen,"pad to min label length")
        s.feed(c["ML"],"feed to cutter")
        if c["autocut"] and not (c["f93"] and s.cut!="CutAtPageEnd"): s.w([0x1b,0x45],"ESC E cut")
    def dump(s):
        tot=0
        for b,n in s.out:
            h=b.hex(" ") if len(set(b))>1 or len(b)<4 else "%02x x%d"%(b[0],len(b))
            print("  %-52s ; %s"%(h,n)); tot+=len(b)
        print("  total %d bytes"%tot)
def job(pages,**kw):
    e=Enc(**kw); e.startdoc()
    for p in pages:
        e.startpage()
        for l in p: e.filtergraphics(l)
        e.sendpage()
    e.enddoc(); return e
def col(wpix,dots):
    n=(wpix+7)//8; b=[0]*n
    for p in dots: b[p//8]|=0x80>>(p%8)
    return b
if __name__=="__main__":
    for title,kw,wp in (("6000 12mmLabel std size W=68 Centered",dict(model="6000",width="12",wpix=68),68),
                        ("6000 12mm RightAligned",dict(model="6000",width="12",wpix=68,align="RightAligned"),68),
                        ("6000 12mm LeftAligned",dict(model="6000",width="12",wpix=68,align="LeftAligned"),68),
                        ("6000 12mm CUSTOM size assumed W=86",dict(model="6000",width="12",wpix=86,custom=True),86),
                        ("6500 12mm std Centered",dict(model="6500",width="12",wpix=68),68)):
        img=[col(wp,range(wp)),col(wp,[]),col(wp,[0]),col(wp,[wp-1])]
        print("==",title); job([img],**kw).dump()
    print("== 6000 two pages 12mm"); job([[col(68,range(68))],[col(68,range(68))]],model="6000",width="12",wpix=68).dump()
    print("== 6500 two pages 12mm cut"); job([[col(68,range(68))],[col(68,range(68))]],model="6500",width="12",wpix=68).dump()
    print("== 6500 two pages 12mm chain"); job([[col(68,range(68))],[col(68,range(68))]],model="6500",width="12",wpix=68,cut="ChainMarksAtPageEnd").dump()
    # dot ranges
    for m in ("6000","6500"):
      for wn,wp in (("6",38),("9",50),("12",68),("18",112),("24",128)):
        for al in ("Centered","RightAligned","LeftAligned"):
            e=Enc(m,wn,wp,align=al); e.filtergraphics(col(wp,range(wp))); e.sendpage()
            data=[(b,n) for b,n in e.out]
            tab=[b for b,n in data if n.startswith("ESC B")][0][2]; d=[b for b,n in data if n=="line data"][0]
            dots=[(tab+i)*8+j for i,x in enumerate(d) for j in range(8) if x>>j&1]
            e2=Enc(m,wn,wp,align=al); e2.filtergraphics(col(wp,[0])); e2.sendpage()
            tab2=[b for b,n in e2.out if n.startswith("ESC B")][0][2]; d2=[b for b,n in e2.out if n=="line data"][0]
            p0=[(tab2+i)*8+j for i,x in enumerate(d2) for j in range(8) if x>>j&1]
            print(m,wn,"mm",al,"shift",e.shift(),"dots %d..%d (n=%d)"%(min(dots),max(dots),len(dots)),"ESC B",tab,"ESC D",len(d),"pixel0->dot",p0)
