# model of rhino6000mon WritePort as read from i386 0x70001ab7 / 0x700017d1 (independent re-derivation)
def run(bufs,status=0x40):
    out=[];first=True;pending=0;bpl=0
    def scan(b):
        nonlocal pending,bpl
        i=0;n=len(b)
        while i<n:
            c=b[i]
            if c==0x16:
                pending = 0 if i+bpl<n else bpl-n+1+i
                i+=bpl
            elif c==0x1b: pending-=1
            elif c in(0x41,0x45,0x50): pending=0
            elif c in(0x42,0x43):
                i+=1; pending=1 if i==n else 0
            elif c==0x44:
                i+=1
                if i==n: pending=1;bpl=-1
                else: pending=0;bpl=b[i]
            i+=1
    for buf in bufs:
        buf=bytes(buf)
        if first:
            first=False; buf=buf[1:]; out.append(("W",bytes(16)))
        if bpl==-1 and buf: bpl=buf[0]
        if pending>0:
            out.append(("W",buf[:pending])); n=min(pending,len(buf)); buf=buf[n:]; pending-=n
        if pending==0:
            out.append(("W",b"\x1b\x41")); out.append(("R",bytes([status])))
        out.append(("W",buf)); scan(buf)
    return out
h=bytes.fromhex
W=h("AA")  # placeholder width code, real value defined by render plug-in
S=h("1B4300 1B4400 1616 1B4402 16 0180 16 FFFF 1B4400 1616 1B45")
def show(t,bufs):
    print(t)
    for d,b in run(bufs): print("  %s (%d): %s"%(d,len(b),b.hex(" ").upper()))
show("A one write",[W+S])
show("B split mid-line after '16 01'",[W+S[:13],S[13:]])
show("C split after 1B 44",[W+S[:10],S[10:]])
show("D split after lone 1B",[W+S[:9],S[9:]])
