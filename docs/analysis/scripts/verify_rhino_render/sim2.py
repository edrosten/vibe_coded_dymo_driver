# independent re-implementation from the i386 Ghidra C (FUN_70002ab3/2b3a/3193/21a6/1980/1afe/1d0d)
M={6000:dict(tr=7,minlen=125,std=[46,40,32,16,0],cus=[42,33,21,0,0],autocut=0),
   6500:dict(tr=14,minlen=105,std=[49,39,28,14,0],cus=[42,32,21,0,0],autocut=1)}
def place(src,shift,N=16):
    dst=bytearray(N); n=len(src)
    if shift>=0:
        s=shift&7; off=shift>>3; avail=N-off
        if avail>0 and n:
            dst[off]=src[0]>>s; i=1
            while i<n:
                if avail<=i: return dst
                dst[off+i]=((src[i-1]<<(8-s))|(src[i]>>s))&0xff; i+=1
            if i<avail: dst[off+n]=(src[n-1]<<(8-s))&0xff
    else:
        m=-shift; s=m&7; avail=N-(m>>3); i=0
        if avail>0 and n:
            while i<n-1:
                if avail<=i: return dst
                dst[i]=((src[i+1]>>(8-s))|(src[i]<<s))&0xff; i+=1
            if i<avail: dst[n-1]=(src[n-1]<<s)&0xff
    return dst
class Enc:
    def __init__(s,model,widx,W,align='Centered',custom=False):
        s.m=M[model]; s.out=bytearray(); s.pending=0; s.tab=0xffff; s.len=0; s.page=1
        s.pad=(8-W%8)%8; s.shift=(s.m['cus'] if custom else s.m['std'])[widx]-(0 if align=='RightAligned' else s.pad)
        s.align=align; s.widx=widx
    def feed(s,n):
        if n: s.out+=b'\x1b\x44\x00'+b'\x16'*n
    def startdoc(s,colour=0): s.out+=bytes([s.widx+1]); s.out+=bytes([0x1b,0x43,colour])
    def startpage(s):
        n=20 if s.page==1 else 75; s.feed(n); s.len+=n
    def line(s,src):
        s.len+=1; src=bytearray(src); src[-1]&=(0xff<<s.pad)&0xff
        l=place(src,s.shift)
        if not any(l): s.pending+=1; return
        s.feed(s.pending); s.pending=0
        l=l[::-1]
        first=next(i for i,b in enumerate(l) if b); trail=next(i for i,b in enumerate(l[::-1]) if b)
        if first!=s.tab: s.tab=first; s.out+=bytes([0x1b,0x42,first])
        n=16-trail-first; s.out+=bytes([0x1b,0x44,n,0x16])+l[first:first+n]
        s.dots=[i*8+b for i in range(16) for b in range(8) if l[i]>>b&1]
    def sendpage(s):
        s.feed(s.pending); s.pending=0; n=75 if s.align=='Centered' else s.m['tr']; s.feed(n); s.len+=n; s.page+=1
    def enddoc(s):
        s.feed(s.pending)
        if s.len<s.m['minlen']: s.feed(s.m['minlen']-s.len)
        s.feed(55)
        if s.m['autocut']: s.out+=b'\x1b\x45'
def bits(W,on):
    b=bytearray((W+7)//8)
    for p in on: b[p//8]|=0x80>>(p%8)
    return b
def job(model,widx,W,**k):
    e=Enc(model,widx,W,**k); e.startdoc(); e.startpage()
    for on in (range(W),[],[0],[W-1]):
        e.line(bits(W,on)); 
        if on: print("   dots",e.dots[0],"..",e.dots[-1],end=';')
    e.sendpage(); e.enddoc(); print(); return e.out
o=job(6000,2,68); print(len(o)); print(o.hex(' '))
o=job(6000,2,86,custom=True); print(len(o)); print(o[:60].hex(' '))
o=job(6000,2,86,custom=True,align='RightAligned'); print(len(o)); print(o[:60].hex(' '))
for model in (6000,6500):
  for al in ('Centered','RightAligned'):
    for widx,W in enumerate((38,50,68,112,128)):
        e=Enc(model,widx,W,align=al); e.line(bits(W,range(W))); print(model,al,W,'shift',e.shift,'dots',e.dots[0],e.dots[-1],e.out.hex(' ')[:23])
