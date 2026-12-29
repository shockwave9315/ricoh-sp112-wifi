"""Drukuje obrazek (albo strone probna) na SP 112 przez plytke ESP32.
  python drukuj.py [--sprawdz] [obraz.png]     adres: zmienna RICOH albo ricoh-sp112.local"""
import json,os,socket,struct,sys,time,urllib.request
import numpy as np
from PIL import Image,ImageDraw,ImageFont
W,H,DPI=4960,7016,600; HOST=os.environ.get('RICOH','ricoh-sp112.local')
def mm(v): return round(v*DPI/25.4)
def probna():
    im=Image.new('L',(W,H),255); d=ImageDraw.Draw(im); f=lambda s,n='arial': ImageFont.truetype(f'C:/Windows/Fonts/{n}.ttf',mm(s))
    d.rectangle((mm(6),mm(6),W-mm(6),H-mm(6)),outline=0,width=6)
    d.text((mm(15),mm(14)),'Ricoh SP 112 przez Wi-Fi',font=f(10,'arialbd'),fill=0)
    d.text((mm(15),mm(28)),'Pierwszy wydruk przez ESP32-S3. Zażółć gęślą jaźń 0123456789',font=f(4.5),fill=0)
    for i,s in enumerate((4,3,2.5,2,1.5)): d.text((mm(15),mm(38+i*5)),f'Tekst {s} mm: Pchnąć w tę łódź jeża lub ośm skrzyń fig.',font=f(s),fill=0)
    for i in range(11): d.rectangle((mm(15+i*16),mm(68),mm(29+i*16),mm(82)),fill=255-i*255//10); d.text((mm(16+i*16),mm(83)),f'{i*10}%',font=f(3),fill=0)
    for i,w in enumerate((1,2,3,4,6)): d.line((mm(15),mm(92+i*2),W-mm(15),mm(92+i*2)),fill=0,width=w)
    y,x=np.mgrid[0:mm(150),0:mm(180)]/mm(1); r=np.random.default_rng(1)
    z=128+70*np.sin(x/9)*np.cos(y/11)+50*np.sin(np.hypot(x-90,y-75)/4)+r.normal(0,18,x.shape)
    im.paste(Image.fromarray(np.clip(z,0,255).astype('uint8')),(mm(15),mm(108)))
    d.text((mm(15),mm(261)),'Obraz wyżej ma sięgać do końca, bez pasów i przesunięć.',font=f(4),fill=0)
    return im
def obraz(p):
    im=Image.open(p).convert('L'); im.thumbnail((W-2*mm(5),H-2*mm(5)),Image.LANCZOS) if im.width>W-2*mm(5) or im.height>H-2*mm(5) else None
    s=min((W-2*mm(5))/im.width,(H-2*mm(5))/im.height); im=im.resize((int(im.width*s),int(im.height*s)),Image.LANCZOS)
    o=Image.new('L',(W,H),255); o.paste(im,((W-im.width)//2,(H-im.height)//2)); return o
def urf(im):
    a=np.asarray(im); o=bytearray(b'UNIRAST\0'+struct.pack('>I',1)+bytes([8,0,1,4])+bytes(8)+struct.pack('>III',W,H,DPI)+bytes(8)); y=0
    while y<H:
        n=1
        while y+n<H and n<256 and np.array_equal(a[y],a[y+n]): n+=1
        o.append(n-1); l=a[y]; ink=np.flatnonzero(l!=255); end=int(ink[-1])+1 if ink.size else 0
        for x in range(0,end,128):
            c=l[x:min(x+128,end)]; k=len(c)
            if (c==c[0]).all(): o+=bytes([k-1,int(c[0])])
            else: o+=bytes([257-k])+c.tobytes()
        if end<W: o.append(0x80)
        y+=n
    return bytes(o)
def a(t,n,v): n=n.encode(); return bytes([t])+struct.pack('>H',len(n))+n+struct.pack('>H',len(v))+v
def stan(): return [p for p in json.load(urllib.request.urlopen(f'http://{HOST}/api/state',timeout=6))['printers'] if p['id']==0][0]
def main():
    arg=[x for x in sys.argv[1:] if x!='--sprawdz']; im=obraz(arg[0]) if arg else probna(); d=urf(im); print('dane',len(d)//1024,'KB',flush=True)
    if '--sprawdz' in sys.argv:
        sys.path.insert(0,os.path.join(os.path.dirname(os.path.abspath(__file__)),'../firmware/tools')); from raster_to_png import pages
        (i,w,h,b,dpi),=list(pages(d)); print('odkodowane poprawnie:',(np.asarray(i).reshape(h,w)==np.asarray(im)).all(),w,h,dpi); im.resize((827,1169)).save('pierwsza-strona.png'); return
    s=stan(); print('przed:',s['state'],s['message'])
    if not s['connected']: sys.exit('Drukarka niepodlaczona')
    b=b'\x02\x00'+struct.pack('>HI',2,1)+b'\x01'+a(0x47,'attributes-charset',b'utf-8')+a(0x48,'attributes-natural-language',b'en')+a(0x45,'printer-uri',f'ipp://{HOST}/ipp/print'.encode())+a(0x42,'job-name',b'proba')+a(0x49,'document-format',b'image/urf')+b'\x03'+d
    t=time.time(); c=socket.create_connection((HOST,631),8); c.settimeout(100)
    c.sendall(b'POST /ipp/print HTTP/1.1\r\nHost: esp\r\nContent-Type: application/ipp\r\nContent-Length: %d\r\nConnection: close\r\n\r\n'%len(b)+b); print('wyslane po %.1f s'%(time.time()-t),flush=True)
    r=b''
    while b'\r\n\r\n' not in r or len(r)<r.index(b'\r\n\r\n')+12:
        x=c.recv(4096)
        if not x: break
        r+=x
    i=r.index(b'\r\n\r\n')+4; print('odpowiedz IPP',hex(struct.unpack('>H',r[i+2:i+4])[0]),'po %.1f s'%(time.time()-t),flush=True); last=None
    while time.time()-t<100:
        try: s=stan(); k=(s['state'],s['message'],json.dumps(s['jobs']))
        except Exception as e: k=('brak odpowiedzi',str(e),'')
        if k!=last: print('%.0f s'%(time.time()-t),*k,flush=True); last=k
        if s['state']=='idle' and time.time()-t>8: break
        time.sleep(1.5)
if __name__=='__main__': main()
