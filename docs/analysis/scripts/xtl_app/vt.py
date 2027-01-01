import pefile,sys,struct
pe=pefile.PE(sys.argv[1]); base=pe.OPTIONAL_HEADER.ImageBase
va=int(sys.argv[2],16); n=int(sys.argv[3])
d=pe.get_data(va-base,8*n)
for i in range(n):
    print(hex(i*8), hex(struct.unpack_from('<Q',d,i*8)[0]))
