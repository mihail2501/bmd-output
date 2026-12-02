"""Exercise selected input stages and Off preservation against independent FFmpeg."""
from pathlib import Path
from fractions import Fraction
import json,subprocess,sys

SEPARATE, TOP, BOTTOM, BOB, OFF, IVTC_BWDIF = 7, 8, 9, 10, 11, 6
checker=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();d.mkdir(parents=True,exist_ok=True)
reports=[]
def ff(*args):
    return subprocess.check_output(['ffmpeg','-hide_banner','-loglevel','error','-y',*map(str,args)],timeout=45)
def run(name,path,choice,rate,scan='p',w=32,h=32,controls=None,dump=True):
    rate=Fraction(rate);out=d/name;cfg=out.with_suffix('.json')
    cfg.write_text(json.dumps({'controls':{str(k):v for k,v in {1232:6,1236:choice,**(controls or {})}.items()},'test_dump_all_frames':dump}))
    p=subprocess.run([str(checker),str(path),str(out),str(w),str(h),str(rate.denominator),str(rate.numerator),scan,'1','1','0','@'+str(cfg)],capture_output=True,text=True,timeout=45)
    if p.returncode:raise RuntimeError(name+': '+p.stderr)
    assert 'video is already interlaced' not in p.stderr,name
    result=json.loads(p.stdout);pixels=out.with_suffix('.uyvy').read_bytes()
    assert result['audio_sample_frames']==result['frames']*48000*rate.denominator//rate.numerator,result
    reports.append({'name':name,**result});return pixels,result
def reference(path,chain):return ff('-i',path,'-an','-vf',chain,'-fps_mode','passthrough','-pix_fmt','uyvy422','-f','rawvideo','-')
def interior(pixels,w,h):
    # fieldorder extrapolates one boundary line; preceding buffer layouts can
    # change that extrapolated row. All real interior lines must agree exactly.
    stride=w*2;size=stride*h
    return b''.join(pixels[k+stride:k+size-stride] for k in range(0,len(pixels),size))
def make_source(name,order='tff',rate=50,w=32,h=32,duration=1):
    path=d/(name+'.mkv')
    chain=f"nullsrc=s={w}x{h}:r={rate}:d={duration},format=yuv422p,geq=lum='16+mod(N,100)+if(mod(Y,2),80,0)':cb=128:cr=128,interlace=scan={order}:lowpass=off"
    ff('-f','lavfi','-i',chain,'-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb','-color_range','tv','-colorspace','smpte170m',path)
    return path

stages={0:'bwdif=mode=send_field:parity=auto:deint=interlaced',1:'yadif=mode=send_field:parity=auto:deint=interlaced',
        2:'w3fdif=filter=simple:mode=field:parity=auto:deint=interlaced',3:'w3fdif=filter=complex:mode=field:parity=auto:deint=interlaced',
        4:'estdif=mode=field:parity=auto:deint=interlaced',SEPARATE:'scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,separatefields,setsar=sar/2,setfield=prog,tpad=stop=1:stop_mode=clone',
        TOP:'scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,field=top,setsar=sar/2,setfield=prog',BOTTOM:'scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,field=bottom,setsar=sar/2,setfield=prog',
        BOB:'scale=iw:ih:interl=1:flags=bicubic,format=yuv422p,separatefields,setsar=sar/2,setfield=prog,tpad=stop=1:stop_mode=clone,scale=iw:ih*2:flags=neighbor'}
for order in ('tff','bff'):
    path=make_source('fields_'+order,order)
    for choice,chain in stages.items():
        rate=25 if choice in (TOP,BOTTOM) else 50;h=16 if choice in (SEPARATE,TOP,BOTTOM) else 32
        pix,result=run(f'{order}_stage_{choice}',path,choice,rate,h=h)
        expected=reference(path,chain+f',setsar=1,fps={rate}:start_time=0:round=near,format=uyvy422')
        assert pix==expected,('Selected stage differs from stock FFmpeg',order,choice,result)
        assert result['frames']==rate,result
    # Input override is applied before splitting, not merely in a rate estimate.
    override='bff' if order=='tff' else 'tff';override_id=3 if override=='bff' else 2
    for choice in (0,2,4,SEPARATE,BOB):
        h=16 if choice==SEPARATE else 32
        pix,result=run(f'{order}_override_{choice}',path,choice,50,h=h,controls={1212:override_id})
        assert pix==reference(path,'setfield='+override+','+stages[choice]+',setsar=1,fps=50:start_time=0:round=near,format=uyvy422'),result
    # Half height is retained and centered by None, not stretched back to full height.
    pix,result=run('half_center_'+order,path,SEPARATE,50)
    assert pix==reference(path,stages[SEPARATE]+',setsar=1,fps=50:start_time=0:round=near,pad=32:32:0:8:black,format=uyvy422')
    for choice,rate in ((SEPARATE,50),(TOP,25)):
        pix,result=run(f'half_aspect_{order}_{choice}',path,choice,rate,controls={1232:5})
        assert pix==reference(path,stages[choice]+f',fps={rate}:start_time=0:round=near,scale=32:32:flags=neighbor,format=uyvy422'),result
    # Off bypasses ALL output interlace implementations, including the C++ alternate.
    for out_order in ('tff','bff','p'):
        for interlace in (0,3,4):
            pix,result=run(f'off_{order}_{out_order}_{interlace}',path,OFF,25,scan=out_order,controls={1238:interlace})
            assert 'interlace=' not in result['filter'] and not result['telecine'],result
            chain='fps=25:start_time=0:round=near,scale=iw:ih:flags=bilinear:interl=1:out_color_matrix=bt601:out_range=tv,format=yuv422p'
            if out_order!='p':chain+=',fieldorder='+out_order
            expected=reference(path,chain+',format=uyvy422')
            assert pix==expected if out_order in (order,'p') else interior(pix,32,32)==interior(expected,32,32),result
    pix,result=run('off_rate_change_'+order,path,OFF,Fraction(30000,1001),scan=order)
    assert result['frames']==30 and 'interlace=' not in result['filter'],result
    assert pix==reference(path,'fps=30000/1001:start_time=0:round=near,format=uyvy422')
    # A manual odd top crop reverses the spatial field parity before fieldorder.
    pix,result=run('off_odd_crop_'+order,path,OFF,25,scan=order,h=30,controls={1241:True,1246:'1',1252:'1'})
    other='bff' if order=='tff' else 'tff'
    expected=reference(path,'crop=32:30:0:1:exact=1,setfield='+other+',fps=25:start_time=0:round=near,format=yuv422p,fieldorder='+order+',format=uyvy422')
    assert interior(pix,32,30)==interior(expected,32,30)
    pix,result=run('off_field_scale_'+order,path,OFF,25,scan=order,h=64,controls={1232:5,1234:1})
    assert pix==reference(path,'fps=25:start_time=0:round=near,scale=32:64:flags=neighbor:interl=1,format=yuv422p,fieldorder='+order+',format=uyvy422'),result

# Explicit Progressive makes every selected stage pass the original image through.
path=d/'fields_tff.mkv'
for choice in range(12):
    pix,result=run('progressive_override_'+str(choice),path,choice,25,controls={1212:1})
    assert pix==reference(path,'setfield=prog,fps=25:start_time=0:round=near,format=uyvy422'),result

# IVTC: both standard exact rates, arbitrary initial phases, and both field orders.
for rate in (Fraction(24000,1001),Fraction(24)):
    for order in ('tff','bff'):
        film=d/(f'film_{rate.numerator}_{order}.nut')
        ff('-f','lavfi','-i',f"testsrc2=s=32x32:r={rate}:d=2,format=yuv422p",'-c:v','ffv1','-color_range','tv','-colorspace','smpte170m',film)
        tele=d/(f'tele_{rate.numerator}_{order}.mkv')
        ff('-i',film,'-vf','telecine=first_field='+('top' if order=='tff' else 'bottom')+':pattern=23','-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb',tele)
        for phase in (0,1,3):
            source=tele
            if phase:
                source=d/(f'phase_{rate.numerator}_{order}_{phase}.mkv')
                ff('-i',tele,'-vf',f'trim=start_frame={phase},setpts=PTS-STARTPTS','-c:v','ffv1','-field_order','tt' if order=='tff' else 'bb',source)
            pix,result=run(f'ivtc_{rate.numerator}_{order}_{phase}',source,5,rate)
            chain='fieldmatch=order=auto:combmatch=full,decimate=cycle=5,setfield=prog,setsar=1,'+f'fps={rate}:start_time=0:round=near,format=uyvy422'
            assert pix==reference(source,chain),result
        # The effective IVTC rate also selects the agreed output telecine again.
        pix,result=run(f'ivtc_reinterlace_{rate.numerator}_{order}',tele,5,rate*Fraction(5,4),scan=order)
        assert result['telecine']=='23' and 'setfield=prog' in result['filter'],result

# A missing telecine frame must not trigger interlace's already-interlaced bypass.
broken=d/'broken_telecine.mkv'
ff('-i',d/'tele_24_tff.mkv','-vf',"select='not(eq(n,23))',setpts=N/(30*TB)",'-fps_mode','passthrough','-c:v','ffv1','-field_order','tt',broken)
pix,result=run('ivtc_broken_to_5994i',broken,5,Fraction(30000,1001),scan='tff')
assert not result['telecine'] and 'setfield=prog,interlace=' in result['filter'],result
assert pix==reference(broken,'fieldmatch=order=auto:combmatch=full,decimate=cycle=5,setfield=prog,setsar=1,fps=60000/1001:start_time=0:round=near,format=yuv422p,interlace=scan=tff:lowpass=off,format=uyvy422'),result

# Combined IVTC retains the same rate policy and repairs before decimation.
fallback='bwdif=mode=send_frame:parity=auto:deint=interlaced'
for rate in (Fraction(24000,1001),Fraction(24)):
    for order in ('tff','bff'):
        tele=d/(f'tele_{rate.numerator}_{order}.mkv')
        for phase in (0,1,3):
            source=tele if not phase else d/(f'phase_{rate.numerator}_{order}_{phase}.mkv')
            pix,result=run(f'ivtc_bwdif_{rate.numerator}_{order}_{phase}',source,IVTC_BWDIF,rate)
            chain='fieldmatch=order=auto:combmatch=full,'+fallback+',decimate=cycle=5,setfield=prog,setsar=1,'+f'fps={rate}:start_time=0:round=near,format=uyvy422'
            assert pix==reference(source,chain),result
        pix,result=run(f'ivtc_bwdif_reinterlace_{rate.numerator}_{order}',tele,IVTC_BWDIF,rate*Fraction(5,4),scan=order)
        assert result['telecine']=='23' and 'bwdif=mode=send_frame' in result['filter'],result
pix,result=run('ivtc_bwdif_broken_to_5994i',broken,IVTC_BWDIF,Fraction(30000,1001),scan='tff')
assert not result['telecine'] and 'setfield=prog,interlace=' in result['filter'],result
assert pix==reference(broken,'fieldmatch=order=auto:combmatch=full,'+fallback+',decimate=cycle=5,setfield=prog,setsar=1,fps=60000/1001:start_time=0:round=near,format=yuv422p,interlace=scan=tff:lowpass=off,format=uyvy422'),result

# Deinterlace height, not the encoded height, controls the 480/486 exception.
white=d/'white486.mkv'
ff('-f','lavfi','-i','color=c=white:s=720x486:r=50:d=1,format=yuv422p,interlace=scan=tff:lowpass=off,format=yuv420p',
   '-c:v','ffv1','-field_order','tt','-color_range','tv','-colorspace','smpte170m',white)
black=bytes((128,16,128,16))*360;light=bytes((128,235,128,235))*360
for choice in (2,4,SEPARATE,TOP,BOB):
    pix,result=run('height486_'+str(choice),white,choice,25,scan='tff',w=720,h=486,dump=False)
    expected=(black*124+light*243+black*119) if choice in (SEPARATE,TOP) else light*486
    assert pix==expected,('486-line placement after input stage',choice,result)

# The reported failure needs enough decoded video + audio to exceed the former limit.
mpg=d/'mpeg_tff_2997.mpg'
ff('-f','lavfi','-i','color=c=red:s=720x480:r=30000/1001:d=15','-f','lavfi','-i','sine=frequency=1000:sample_rate=48000:duration=15',
   '-c:v','mpeg2video','-q:v','10','-bf','2','-flags','+ilme+ildct','-top','1','-c:a','mp2','-b:a','192k','-shortest',mpg)
for w,h,order in ((1920,1080,'tff'),(720,486,'bff')):
    pix,result=run(f'mpeg_off_{w}_{h}',mpg,OFF,Fraction(30000,1001),scan=order,w=w,h=h,dump=False)
    assert 440<=result['frames']<=451 and result['nonzero_samples']>0,result
    assert 'fps=fps=30000/1001' in result['filter'] and 'interlace=' not in result['filter'],result

(d/'results.json').write_text(json.dumps(reports,indent=2)+'\n')
print('PASS:',len(reports),'deinterlace/Off/IVTC cases; independent pixels, field order, audio and MPEG queue regression')
