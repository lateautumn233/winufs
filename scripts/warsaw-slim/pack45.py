import sys,struct
M=1<<20
n=24576
idx=[0]*n
zero=bytes(M)
with open(r'\\.\PhysicalDrive'+sys.argv[1],'rb',buffering=0) as src,open(r'F:\Warsaw45\disk.ram45','xb') as dst:
 dst.write(zero)
 for i in range(n):
  b=src.read(M)
  if len(b)!=M: raise IOError(i)
  if not i: assert b[512:520]==b'EFI PART'
  if b!=zero:
   idx[i]=dst.tell()//M
   dst.write(b)
 print(dst.tell()//M)
 dst.seek(0)
 dst.write(b'RAM45GPT'+struct.pack('<24576I',*idx))
