import pefile,capstone
B="/home/edrosten/projects/dymo_linux/third_party/dymo_id_1.6.180/x/attached/msi/PFiles64/DYMO/DYMO ID/Drivers/XTL/"
pe=pefile.PE(B+"amd64/xtl300.dll")
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
for i in md.disasm(pe.get_data(0x1ec0,0x40),0x70001ec0): print(hex(i.address),i.mnemonic,i.op_str)
