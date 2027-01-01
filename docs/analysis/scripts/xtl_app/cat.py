import re,sys
src=open(sys.argv[1]).read().split('// ===== ')
for blk in src[1:]:
    head=blk.split('\n',1)[0]
    if '0xc3;' not in blk: continue
    print('=====',head)
    for ln in blk.split('\n'):
        s=ln.strip()
        if re.search(r'L"[^"]+"',s) or re.search(r'= 0xc3;|\[1\] = (0x)?[0-9a-f]+;$|\+ 2\) = 0x|\+ 0x14\) = ',s) or re.match(r'local_\w+\[0\] = (0x[0-9a-f]+|\d+|\'.*\');',s) or '+ 0x100))' in s or '!= 0x' in s and '_to_object' in s or "!= '" in s or 'FUN_180014970' in s or 'FUN_180014780' in s or 'FUN_18000c590' in s or 'WaitForSingleObject' in s or 'Sleep' in s:
            print('   ',s[:170])
