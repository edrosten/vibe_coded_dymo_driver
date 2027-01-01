import pefile, capstone, sys
D="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/Rhino/i386/"
pe=pefile.PE(D+sys.argv[1]); B=0x70000000
code=pe.get_data(0x24f7,0x29e9-0x24f7)
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
ins=list(md.disasm(code,B+0x24f7))
res=[]
for i,x in enumerate(ins):
    if x.mnemonic=="mov" and x.op_str.startswith("ecx, 0x7000"):
        a=int(x.op_str.split(",")[1],16)
        s=pe.get_data(a-B,40).split(b"\0")[0].decode()
        # first jne after
        for y in ins[i+1:]:
            if y.mnemonic=="jne":
                t=int(y.op_str,16); break
        res.append((x.address,a,s,t))
tg=sorted(set(r[3] for r in res))
for t in tg:
    print("target",hex(t))
    n=0
    for y in ins:
        if y.address>=t and n<7:
            print("    %x %s %s"%(y.address,y.mnemonic,y.op_str)); n+=1
for r in res: print("%x str@%x %-28s mismatch->%x"%r)
for y in ins:
    if 0x70002809<=y.address<0x70002815: print("%x %s %s"%(y.address,y.mnemonic,y.op_str))
