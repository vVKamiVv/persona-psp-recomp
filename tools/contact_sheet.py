# usage: python -I tools/contact_sheet.py out.png a.ppm b.ppm ...  -> half-size contact sheet, 5 per row
import zlib,struct,pathlib,sys
out,files=sys.argv[1],sys.argv[2:]
def rd(p):
    d=pathlib.Path(p).read_bytes(); m,dims,mx,px=d.split(b'\n',3); w,h=map(int,dims.split()); return w,h,px
imgs=[rd(f) for f in files]; per=5; w,h=240,136
nrow=(len(imgs)+per-1)//per; W=w*per
rows=[]
for r in range(nrow):
    for y in range(h):
        row=bytearray(b'\0')
        for c in range(per):
            i=r*per+c
            if i<len(imgs):
                iw,ih,px=imgs[i]
                for x in range(w):
                    o=((y*2)*iw+x*2)*3; row+=px[o:o+3]
            else: row+=b'\0'*(w*3)
        rows.append(bytes(row))
ch=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',W,h*nrow,8,2,0,0,0))+ch(b'IDAT',zlib.compress(b''.join(rows)))+ch(b'IEND',b''))
