"""Colour-field isolation, production raster and diagnostic RGB regressions.
Optional fourth argument is a user DV sample; fixtures need only Python/FFmpeg.
"""
from pathlib import Path
from fractions import Fraction
import subprocess,json,sys,struct,os
play=Path(sys.argv[1]).resolve();diag=Path(sys.argv[2]).resolve();D=Path(sys.argv[3]).resolve();D.mkdir(parents=True,exist_ok=True);rows=[]
sample=Path(sys.argv[4]).resolve() if len(sys.argv)>4 else None
names=['bwdif','yadif','w3fdif-simple','w3fdif-complex','estdif','ivtc','ivtc-bwdif','separatefields','field-top','field-bottom','bob','off']
stages={0:'bwdif=mode=send_field:parity=auto:deint=interlaced',1:'yadif=mode=send_field:parity=auto:deint=interlaced',2:'w3fdif=filter=simple:mode=field:parity=auto:deint=interlaced',3:'w3fdif=filter=complex:mode=field:parity=auto:deint=interlaced',4:'estdif=mode=field:parity=auto:deint=interlaced',5:'fieldmatch=order=auto:combmatch=full,decimate=cycle=5,setfield=prog',6:'fieldmatch=order=auto:combmatch=full,bwdif=mode=send_frame:parity=auto:deint=interlaced,decimate=cycle=5,setfield=prog'}
def run(args):
 p=subprocess.run(list(map(str,args)),capture_output=True,timeout=90)
 assert p.returncode==0,(args[0],p.stderr.decode(errors='replace'));return p.stdout
def ff(*args):return run(['ffmpeg','-hide_banner','-v','error','-nostdin','-y',*args])
def render(tag,file,choice,w,h,rate,scan='p',extra=None):
 rate=Fraction(rate);prefix=D/tag;cfg=D/(tag+'.json');cfg.write_text(json.dumps({'controls':{'1232':6,'1236':choice,**{str(k):v for k,v in (extra or {}).items()}},'test_dump_all_frames':True}))
 meta=json.loads(run([play,file,prefix,w,h,rate.denominator,rate.numerator,scan,1,1,0,'@'+str(cfg)]));data=prefix.with_suffix('.uyvy').read_bytes()
 assert len(data)==meta['frames']*w*h*2 and meta['frames']>0,meta
 return data,meta
def trace(tag,file,w,h,requests,extra=None):
 q=D/(tag+'-q.json');result=D/(tag+'-meta.json');q.write_text(json.dumps({'file':str(file),'spec':{'width':w,'height':h,'timescale':25,'duration':1,'deinterlace':'off',**(extra or {})},'requests':requests}));run([diag,q,result]);return json.loads(result.read_text())
def fixture(tag,h,order,fmt='yuv420p'):
 w=64;deep='10' in fmt;vsub=0 if '422' in fmt or '444' in fmt else 1;hsub=0 if '444' in fmt else 1
 def plane(width,height,values):
  return b''.join((struct.pack('<H',values[y%len(values)]*4)*width if deep else bytes([values[y%len(values)]])*width) for y in range(height))
 raw=plane(w,h,[80,160])+plane(w>>hsub,(h+(1<<vsub)-1)>>vsub,[48,208])+plane(w>>hsub,(h+(1<<vsub)-1)>>vsub,[208,48]);file=D/(tag+'.mkv');inp=D/(tag+'.yuv');inp.write_bytes(raw*4)
 ff('-f','rawvideo','-pixel_format',fmt,'-video_size',f'{w}x{h}','-framerate',25,'-i',inp,'-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb','-color_range','tv','-colorspace','smpte170m',file)
 return file
# An ideal field has constant Y/U/V, distinct from the other field. Correctness
# does not depend on a second copy of the implementation's filter string.
for fmt in ('yuv420p','yuv422p','yuv444p','yuv420p10le'):
 for h in (32,480,486,576):
  for order in ('tff','bff'):
   tag=f'{fmt}-{h}-{order}';file=fixture(tag,h,order,fmt)
   for choice in (7,8,9,10):
    height=h//2 if choice!=10 else h;rate=25 if choice in (8,9) else 50
    data,meta=render(tag+'-'+str(choice),file,choice,64,height,rate)
    for f in range(min(2,meta['frames'])):
     parity=0 if choice==8 else 1 if choice==9 else (f%2 if order=='tff' else 1-f%2)
     uv=(48,208) if parity==0 else (208,48);Y=80 if parity==0 else 160;frame=data[f*64*height*2:(f+1)*64*height*2]
     # Constant field colours must survive every row, including the 486-line
     # boundary where the native 4:2:0 chroma plane has an odd number of rows.
     for y in range(height):
      pixel=frame[(y*64+32)*2:(y*64+32)*2+4];assert all(abs(a-b)<=1 for a,b in zip(pixel,(uv[0],Y,uv[1],Y))),(tag,choice,f,y,list(pixel),(uv,Y))
    rows.append({'name':tag+'-'+names[choice],'isolated_field_colours':True,'frames':meta['frames']})
   data,meta=render(tag+'-off',file,11,64,h,25,scan=order)
   for y in range(h):
    Y=80 if y%2==0 else 160;U,V=(48,208) if y%2==0 else (208,48)
    pixel=data[(y*64+32)*2:(y*64+32)*2+4]
    assert all(abs(a-b)<=1 for a,b in zip(pixel,(U,Y,V,Y))),(tag,'Off',y,list(pixel))
   rows.append({'name':tag+'-Off-preserves-colour-fields','frames':meta['frames']})
   if h==32 and fmt=='yuv420p':
    # Effective scan override controls field sequence, and Progressive bypass.
    for override in ('tff','bff','prog'):
     data,meta=render(tag+'-override-'+override,file,10,64,h,25 if override=='prog' else 50,extra={1212:{'prog':1,'tff':2,'bff':3}[override]})
     expected=ff('-i',file,'-an','-vf','setfield='+override+(','+('scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,separatefields,setfield=prog,tpad=stop=1:stop_mode=clone,scale=iw:ih*2:flags=neighbor') if override!='prog' else '')+',fps='+str(25 if override=='prog' else 50)+':start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,format=uyvy422','-fps_mode','passthrough','-f','rawvideo','-')
     assert data==expected,(tag,override);rows.append({'name':tag+'-override-'+override})
# Native adaptive filters must continue to receive the original colour format.
# Also compare IVTC with known hard telecine in both 4:2:0 and 4:2:2.
for fmt in ('yuv420p','yuv422p'):
 for order in ('tff','bff'):
  moving=D/(fmt+'-'+order+'-moving.mkv')
  ff('-f','lavfi','-i','testsrc2=size=64x64:rate=50:duration=0.6','-vf','format=yuv422p,interlace=scan='+order+':lowpass=off,scale=iw:ih:interl=1,format='+fmt,'-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb','-color_range','tv','-colorspace','smpte170m',moving)
  tele=D/(fmt+'-'+order+'-tele.mkv')
  ff('-f','lavfi','-i','testsrc2=size=64x64:rate=24:duration=1','-vf','format=yuv422p,telecine=first_field='+('top' if order=='tff' else 'bottom')+':pattern=23,scale=iw:ih:interl=1,format='+fmt,'-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb','-color_range','tv','-colorspace','smpte170m',tele)
  for choice in range(7):
   file=tele if choice in (5,6) else moving;rate=24 if choice in (5,6) else 50
   data,meta=render(fmt+'-'+order+'-'+names[choice],file,choice,64,64,rate)
   expected=ff('-i',file,'-an','-vf',stages[choice]+f',fps={rate}:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,format=uyvy422','-fps_mode','passthrough','-f','rawvideo','-')
   assert data==expected,(fmt,order,names[choice]);assert meta['filter'].index(stages[choice])<meta['filter'].index('format=')
   rows.append({'name':'native-'+fmt+'-'+order+'-'+names[choice],'matches_stock_native_filter':True})
# Bob preview must separate colour BEFORE RGB. A pure field colour is the
# reference, rendered progressively; it must not contain the other field's U/V.
for fmt,h in (('yuv420p',32),('yuv420p',486),('yuv420p10le',32),('yuv422p',32),('yuv444p',32)):
 for order in ('tff','bff'):
  file=D/(f'{fmt}-{h}-{order}.mkv');requests=[]
  for f in (0,1):requests.append({'stage':'source','bob':True,'frame':f,'bgra':str(D/(f'diag-{fmt}-{h}-{order}-{f}.bgra'))})
  meta=trace(f'diag-{fmt}-{h}-{order}',file,64,h,requests)
  for f,r in enumerate(meta):
   parity=f if order=='tff' else 1-f;Y=80 if parity==0 else 160;U,V=(48,208) if parity==0 else (208,48)
   ref=bytes([Y])*64*h+bytes([U])*32*h+bytes([V])*32*h;inp=D/'pure.yuv';inp.write_bytes(ref)
   rgb=ff('-f','rawvideo','-pixel_format','yuv422p','-video_size',f'64x{h}','-i',inp,'-vf','scale=iw:ih:flags=bilinear:in_color_matrix=bt601:in_range=limited:out_range=full,format=bgra','-frames:v',1,'-f','rawvideo','-');actual=Path(requests[f]['bgra']).read_bytes()
   for y in range(h):
    a=actual[(y*64+32)*4:(y*64+33)*4];b=rgb[(y*64+32)*4:(y*64+33)*4];assert all(abs(x-z)<=2 for x,z in zip(a,b)),(fmt,h,order,f,y,list(a),list(b))
   assert r['bob'] and r['field']==('Top' if parity==0 else 'Bottom')
  rows.append({'name':f'diagnostic-source-{fmt}-{h}-{order}','isolated_RGB_field_colours':True})
# A user sample is optional and is never distributed with the source archive.
if sample:
 for choice in (0,1,2,3,4,7,8,9,10):
  height=288 if choice in (7,8,9) else 576;rate=25 if choice in (8,9) else 50
  data,meta=render('user-'+names[choice],sample,choice,720,height,rate)
  chain=stages.get(choice,'scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,'+('field='+('top' if choice==8 else 'bottom')+',setfield=prog' if choice in (8,9) else 'separatefields,setfield=prog,tpad=stop=1:stop_mode=clone'+(',scale=iw:ih*2:flags=neighbor' if choice==10 else '')))
  expected=ff('-i',sample,'-an','-vf',chain+f',fps={rate}:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,format=uyvy422','-fps_mode','passthrough','-f','rawvideo','-');assert data==expected,names[choice]
  rows.append({'name':'user-DV-'+names[choice],'matches_field_correct_reference':True})
 # The diagnostic Source checkpoint still contains native DV 4:2:0.
 # Compare the actual C++ Bob preview with per-field RGB conversion, and prove
 # a progressive conversion would differ on this pair of frames.
 requests=[{'stage':'source','bob':True,'frame':n,'bgra':str(D/('user-diag-'+str(n)+'.bgra'))} for n in (62,63)]
 meta=trace('user-diag',sample,720,576,requests)
 def source_rgb(interl):return ff('-i',sample,'-vf',f'select=eq(n\\,31),scale=iw:ih:interl={interl}:flags=bilinear:in_color_matrix=bt601:in_range=limited:out_range=full,format=bgra','-frames:v',1,'-f','rawvideo','-')
 correct,old=source_rgb(1),source_rgb(0);stride=720*4
 for request,r,parity in zip(requests,meta,(1,0)):
  expected=b''.join(correct[((y//2)*2+parity)*stride:((y//2)*2+parity+1)*stride] for y in range(576))
  bad=b''.join(old[((y//2)*2+parity)*stride:((y//2)*2+parity+1)*stride] for y in range(576))
  assert Path(request['bgra']).read_bytes()==expected and expected!=bad
  assert r['frame']==request['frame']
 rows.append({'name':'user-DV-diagnostic-Bob-native420','frames':[63,64],'old_contamination_removed':True})
(D/'results.json').write_text(json.dumps(rows,indent=2)+'\n');print('PASS:',len(rows),'chroma isolation/native filter/diagnostic RGB scenarios')
