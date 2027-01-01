# independent model of xtl300.dll line emitter, written from the i386 objdump listing
def job(rows, size_bytes, jobid, presized=False, continuous=True, fcut=0):
    o=bytearray(b"\x01\x1e\x01\x08"+jobid.to_bytes(4,"little"))
    page=1; lines=0; blank=0; last=0xffff
    for r in rows:
        lines+=1
        if not any(r): blank+=1; continue
        if lines-1==blank:
            v=int(blank*25.4/3.0) if blank else 0
            if not presized: v+=600
            o+=bytes([1,3,v&255,(v>>8)&255,0,0]); o+=bytes([1,4,0x98,0,0,0])
            if page<2: o+=bytes([1,0xc,min(len(r),255),0])
        elif blank: o+=b"\x01\x0a\x00"+b"\x01\x01"*blank
        blank=0
        k=next(i for i,b in enumerate(r) if b); t=next(i for i,b in enumerate(reversed(r)) if b)
        if k!=last: last=k; o+=bytes([1,0xb,k])
        n=(len(r)-t-k)&255
        o+=bytes([1,0xa,n,1,1])+r[k:k+n]
    if continuous and blank: o+=b"\x01\x0a\x00"+b"\x01\x01"*blank
    o+=b"\x01\x02"
    if fcut: o+=b"\x01\x05"
    o+=b"\x01\x1f"; return bytes(o)
W=99; nb=13
def row(px):
    b=bytearray(nb)
    for p in px: b[p//8]|=0x80>>(p%8)
    return bytes(b)
A=[row(range(W)),row([]),row([W-1]),row([0])]
B=[row(range(W)),row([]),row([0]),row([W-1])]
for name,rows in (("top=last device pixel",A),("top=first device pixel",B)):
    s=job(rows,nb,5); print(name,len(s)); print(s.hex(" ").upper())
theirs="01 1E 01 08 05 00 00 00 01 03 58 02 00 00 01 04 98 00 00 00 01 0C 0D 00 01 0B 00 01 0A 0D 01 01 FF FF FF FF FF FF FF FF FF FF FF FF E0 01 0A 00 01 01 01 0B 0C 01 0A 01 01 01 20 01 0B 00 01 0A 01 01 01 80 01 02 01 1F"
print(job(A,nb,5).hex(" ").upper()==theirs, len(theirs.split()))
print(job(A,nb,5,presized=True,continuous=False).hex(" ").upper())
