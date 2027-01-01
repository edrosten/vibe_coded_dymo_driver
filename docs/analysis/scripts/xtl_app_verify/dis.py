import sys,pefile,capstone
pe=pefile.PE(sys.argv[1]);base=pe.OPTIONAL_HEADER.ImageBase
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
for a in sys.argv[2:]:
    s,n=a.split(':');s=int(s,16);n=int(n,16)
    d=pe.get_data(s-base,n)
    for i in md.disasm(d,s): print('%x: %-24s %s %s'%(i.address,i.bytes.hex(),i.mnemonic,i.op_str))
    print('---')
