"""Pixel-level tests of native raster placement and the 480/486 output policy."""
from pathlib import Path
import json, subprocess, sys

checker=Path(sys.argv[1]).resolve()
folder=Path(sys.argv[2]).resolve();folder.mkdir(parents=True,exist_ok=True)
results=[]

def ffmpeg(*args):
    return subprocess.check_output(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)])

def source(name,w,h,sar='1/1',white=False,interlaced=False,fmt='yuv422p'):
    path=folder/(name+'.mkv')
    lum='235' if white else '16+mod(X+3*Y,220)'
    graph=f"nullsrc=s={w}x{h}:r=50:d=0.12,format={fmt},geq=lum='{lum}':cb=128:cr=128,setsar={sar}"
    if interlaced:graph+=',setfield=tff'
    ffmpeg('-f','lavfi','-i',graph,'-c:v','ffv1','-color_range','tv','-colorspace','smpte170m',path)
    # Read the decoded Y plane directly, including every odd-sized edge pixel.
    # Neutral chroma makes its reference UYVY layout unambiguous at any width.
    luma=ffmpeg('-i',path,'-frames:v','1','-vf','extractplanes=y','-f','rawvideo','-')
    assert len(luma)==w*h,(name,len(luma),w*h)
    raw=bytes(component for y in luma for component in (128,y))
    return path,raw

def render(name,media,w,h,resize=6,fit=0,scan='p',controls=None,sar=(1,1),active=720):
    cfg=folder/(name+'.json');out=folder/name
    values={1232:resize,1234:fit,**(controls or {})}
    cfg.write_text(json.dumps({'sd_active_pixels':active,'controls':{str(k):v for k,v in values.items()}}))
    run=subprocess.run([str(checker),str(media),str(out),str(w),str(h),'1000','25000',scan,str(sar[0]),str(sar[1]),'0','@'+str(cfg)],capture_output=True,text=True,timeout=20)
    if run.returncode:raise RuntimeError(name+': '+run.stderr)
    result=json.loads(run.stdout);assert result['frames']>0,name
    results.append({'name':name,**result})
    pixels=Path(str(out)+'.uyvy').read_bytes();assert len(pixels)==w*h*2,name
    return pixels

def place(raw,iw,ih,ow,oh,crop=(0,0,0,0),top=0,area=None):
    left,above,right,below=crop;cw,ch=iw-left-right,ih-above-below
    ah=oh if area is None else area
    rw,rh=min(cw,ow),min(ch,ah)
    # Even horizontal offsets respect 4:2:2. Progressive vertical placement is
    # centered to the nearest lower whole row, without resizing either axis.
    sx=left+((cw-rw)//4)*2;sy=above+(ch-rh)//2
    dx=((ow-rw)//4)*2;dy=top+(ah-rh)//2
    expected=bytearray(bytes((128,16,128,16))*(ow*oh//2))
    for y in range(rh):expected[((y+dy)*ow+dx)*2:((y+dy)*ow+dx+rw)*2]=raw[((y+sy)*iw+sx)*2:((y+sy)*iw+sx+rw)*2]
    return expected

small,raw=source('small',64,48,sar='2/1')
for name,w,h in [('same',64,48),('pad',96,64),('crop',32,32),('mixed',32,64)]:
    pixels=render('native_'+name,small,w,h)
    assert pixels==place(raw,64,48,w,h),'Raster was resampled or placed incorrectly: '+name

# Fit, SD DAR and stale custom input DAR must not affect native geometry.
for fit in (1,2):
    pixels=render('native_ignored_fit_'+str(fit),small,96,64,fit=fit,controls={1216:2,1218:'100',1221:'1'},sar=(64,45))
    assert pixels==place(raw,64,48,96,64),'Disabled aspect/Fit setting affects None'

pixels=render('native_manual_crop',small,96,64,controls={1241:True,1243:'6',1246:'4',1249:'2',1252:'2'})
assert pixels==place(raw,64,48,96,64,crop=(6,4,2,2)),'Manual Crop was resized back'

pixels=render('signed_crop_pad',small,64,48,controls={1241:True,1272:True,1243:'-1',1246:'2',1249:'1',1252:'-2'})
black_pixel=bytes((128,16))
expected=b''.join(black_pixel+raw[y*128:y*128+126] for y in range(2,48))+black_pixel*128
assert pixels==expected,'Odd left Pad or combined Crop / Pad displaced the picture'

small420,raw420=source('small420',64,48,fmt='yuv420p')
pixels=render('aligned_pad_420',small420,68,52,controls={1241:True,1243:'-3',1246:'-3',1249:'-2',1252:'-2'})
assert pixels==place(raw420,64,48,68,52),'Signed values must round upward to the 4:2:0 grid'
assert 'format=yuv420p,pad=iw+4:ih+4:2:2' in results[-1]['filter'],'Aligned Pad converted away from 4:2:0'
pixels=render('precise_vertical_420',small420,64,50,controls={1241:True,1272:True,1246:'-1',1252:'-1'})
assert pixels==place(raw420,64,48,64,50),'Precise Pad lost an odd row'
assert 'format=yuv422p,pad=iw+0:ih+2:0:1' in results[-1]['filter'],'Vertical precision does not require 4:4:4'
pixels=render('precise_crop_420',small420,62,46,controls={1241:True,1272:True,1243:'1',1246:'1',1249:'1',1252:'1'})
assert pixels==place(raw420,64,48,62,46,crop=(1,1,1,1)),'Precise Crop missed the first pixel'
assert 'format=yuv444p,crop=iw-2:ih-2:1:1:exact=1' in results[-1]['filter'],'Chroma must be resampled before odd Crop'

odd,odd_raw=source('odd_size',65,49)
pixels=render('native_odd_size',odd,96,64)
assert pixels==place(odd_raw,65,49,96,64),'Odd dimensions silently dropped source pixels'

ntsc480,raw480=source('ntsc480',720,480)
pixels=render('native_480_to_486',ntsc480,720,486)
assert pixels==place(raw480,720,480,720,486,top=6,area=480),'Six rows must be above, never below'
ntsc486,raw486=source('ntsc486',720,486)
pixels=render('native_486_exception',ntsc486,720,486)
assert pixels==raw486,'Native 486-line source was cropped or shifted'
pixels=render('native_486_after_crop',ntsc486,720,486,controls={1241:True,1246:'6'})
assert pixels==place(raw486,720,486,720,486,crop=(0,6,0,0),top=6,area=480),'486 exception ignores manual Crop'

black_row=bytes((128,16,128,16))*360
white_row=bytes((128,235,128,235))*360
white480,_=source('white480',720,480,white=True)
white486,_=source('white486',720,486,white=True)
pixels=render('pad_480_is_not_486_source',white480,720,486,fit=1,scan='tff',controls={1241:True,1252:'-6'},sar=(9,10))
assert pixels.startswith(black_row*6+white_row),'Pad bypassed the reserved six rows of the 480-line policy'
for resize in (0,6):
    for scan in ('p','tff','bff'):
        pixels=render(f'black_top_{resize}_{scan}',white480,720,486,resize=resize,fit=1,scan=scan,sar=(9,10))
        assert pixels==black_row*6+white_row*480,'Reserved black rows blurred, shifted or placed at the bottom'
    pixels=render('full_486_'+str(resize),white486,720,486,resize=resize,fit=1,scan='tff',sar=(9,10))
    assert pixels==white_row*486,'486-line exception leaves unwanted black rows'
    pixels=render('cropped_486_'+str(resize),white486,720,486,resize=resize,fit=1,scan='bff',controls={1241:True,1246:'6'},sar=(9,10))
    assert pixels==black_row*6+white_row*480,'Cropped 486-line input bypasses 480-line policy'

# Normal scaling uses the 480-line picture area's SAR (8:9 for 4:3), not the
# enclosing 486-line raster's SAR. All three Fit modes need the same canvas.
square,_=source('square_640',640,480,white=True)
for fit in (0,1,2):
    pixels=render('scaled_480_canvas_'+str(fit),square,720,486,resize=0,fit=fit,sar=(9,10))
    assert pixels==black_row*6+white_row*480,'Normal fitting stretches to 486 or calculates DAR using 486'
wide,_=source('wide_640',640,360,white=True)
pixels=render('scaled_letterbox_486',wide,720,486,resize=0,sar=(9,10))
assert pixels==black_row*66+white_row*360+black_row*60,'Letterbox proportions computed against full 486-line raster'

active_row=black_pixel*8+bytes((128,235,128,235))*352+black_pixel*8
for w,h,source_file,top,sar,sar704 in [(720,576,white480,0,(16,15),'12/11'),(720,486,white480,6,(9,10),'10/11'),(720,486,white486,0,(6,5),'27/22')]:
    pixels=render(f'sd704_{h}_{top}',source_file,w,h,resize=0,fit=1,scan='tff',sar=sar,active=704)
    assert pixels==black_row*top+active_row*(h-top),'Active width or NTSC reserved lines are wrong'
    assert 'setsar='+sar704+',' in results[-1]['filter'],'SAR must refer to the 704-pixel picture'
pixels=render('sd704_native',ntsc480,720,486,scan='tff',active=704)
expected=black_row*6+b''.join(black_pixel*8+raw480[(720*y+8)*2:(720*y+712)*2]+black_pixel*8 for y in range(480))
assert pixels==expected,'None (1:1) must crop in the active region without scaling'

(folder/'results.json').write_text(json.dumps(results,indent=2)+'\n')
print('PASS:',len(results),'native raster / 480-486 placement cases')
