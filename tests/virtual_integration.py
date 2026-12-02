"""Production GUI engine with absent Desktop Video; real FFmpeg and real pacing."""
from pathlib import Path
from fractions import Fraction
import json, math, re, subprocess, sys

checker=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();d.mkdir(parents=True,exist_ok=True)
rows=[]
def call(name,request):
    path=d/(name+'.json');path.write_text(json.dumps(request))
    p=subprocess.run([str(checker),str(path)],capture_output=True,text=True,timeout=15)
    if p.returncode:raise RuntimeError(name+': '+p.stderr)
    value=json.loads(p.stdout);rows.append({'name':name,**value});return value
def query(name,**request):return call(name,{'action':'query','request':request})
devices=query('no_driver',op='devices')
assert devices['ok'] and len(devices['data'])==1 and devices['data'][0]['virtual']
assert devices['data'][0]['index']==-2 and 'not installed' in devices['warning']
assert devices['hardware_calls']==1
modes=query('catalogue',op='modes',device=-2,connection='current')
assert modes['ok'] and len(modes['data'])==24 and modes['hardware_calls']==0
for mode in modes['data']:
    result=query('check_'+str(mode['id']),op='check_mode',device=-2,mode=mode['id'])
    assert result['ok'] and result['data']==mode and result['hardware_calls']==0
bad=query('bad_virtual_mode',op='check_mode',device=-2,mode=0x346b3630)
assert not bad['ok'] and bad['hardware_calls']==0 and 'unavailable' in bad['error']
bad=query('physical_mode_unavailable',op='check_mode',device=0,mode=0x346b3239,connection='current')
assert not bad['ok'] and bad['hardware_calls']==1 and 'unavailable' in bad['error']

source=d/'white_with_audio.mkv'
subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-f','lavfi','-i',
    'color=c=white:s=32x32:r=50:d=0.4','-f','lavfi','-i','sine=frequency=1000:sample_rate=48000:duration=0.4',
    '-c:v','ffv1','-colorspace','smpte170m','-color_range','tv','-c:a','pcm_s16le','-shortest',str(source)],check=True,timeout=15)
def item(output_mode,**extra):
    return {'file':str(source),'mode':output_mode['id'],'mode_name':output_mode['name'],'mode_spec':output_mode,
        'device':-2,'connection':'current','controls':{'1232':6,'1236':11},'playlist_row':3,**extra}
def fnv(data):
    value=14695981039346656037
    for byte in data:value=((value^byte)*1099511628211)&0xffffffffffffffff
    return str(value)
expected={}
def white_hash(w,h,picture_width=32):
    key=(w,h,picture_width)
    if key not in expected:
        black=bytes((128,16,128,16))*(w//2)
        frame=bytearray(black*h)
        x=((w-picture_width)//2)//2*2
        active_h=480 if (w,h)==(720,486) else h
        y=((active_h-32)//2)//2*2+(6 if (w,h)==(720,486) else 0)
        light=bytes((128,235,128,235))*(picture_width//2)
        for row in range(y,y+32):frame[(row*w+x)*2:(row*w+x+picture_width)*2]=light
        expected[key]=fnv(frame)
    return expected[key]
for mode in modes['data']:
    r=call('play_'+str(mode['id']),{'item':item(mode)})
    assert r['code']==0 and r['hardware_calls']==0,r
    assert (r['width'],r['height'],r['stride'])==(mode['width'],mode['height'],mode['width']*2),r
    rate=Fraction(mode['timescale'],mode['duration'])
    assert abs(r['frames']-float(rate)*0.4)<=1.01,r
    assert r['first_hash']==white_hash(mode['width'],mode['height']),('Final raster differs',mode,r)
    if mode['name'].startswith(('525p','625p')):
        assert mode['scan']=='progressive' and 'interlace=' not in r['log'],r
    assert abs(r['sar']-1)<1e-12,r
    assert abs(r['last_time']-r['frames']/float(rate))<1e-9,r
    count=int(re.search(r'audio-samples=(\d+)',r['log'])[1])
    assert count==r['frames']*48000*mode['duration']//mode['timescale'],r
    expected_interval=(r['frames']-1)/float(rate)
    assert expected_interval-.06<=r['presented'][-1]-r['presented'][0]<=expected_interval+.5,r
    assert r['elapsed']-r['presented'][0]>=r['frames']/float(rate)-.06,r

hd50=next(m for m in modes['data'] if m['name']=='720p50')
stop=call('stop',{'item':item(hd50),'stop_after_frames':2})
assert stop['code']==0 and stop['frames']==2 and stop['elapsed']<1 and stop['hardware_calls']==0,stop
resume=call('resume_seek',{'item':item(hd50,seek=.2)})
assert resume['code']==0 and resume['frames']==10 and abs(resume['last_time']-.4)<1e-9,resume
trim=call('trim',{'item':item(hd50,controls={'1232':6,'1236':11,'1254':True,'1259':1,'1256':'0.1','1258':'0.3'})})
assert trim['code']==0 and trim['frames']==10 and abs(trim['last_time']-.3)<1e-9,trim
crop=call('crop',{'item':item(hd50,controls={'1232':6,'1236':11,'1241':True,'1243':'8','1249':'8'})})
assert crop['code']==0 and crop['first_hash']==white_hash(1280,720,16),crop
cancel=call('cancel_wait',{'item':item(hd50),'cancel_ms':60})
assert cancel['code']==0 and cancel['elapsed']<.8 and cancel['hardware_calls']==0,cancel
bad=call('play_bad_mode',{'item':item(hd50,mode=0x346b3630)})
assert bad['code']!=0 and bad['frames']==0 and bad['hardware_calls']==0 and 'Playlist row 3' in bad['log'] and 'unavailable' in bad['log'],bad
bad=call('missing_file',{'item':item(hd50,file=str(d/'absent.mkv'))})
assert bad['code']!=0 and bad['frames']==0 and bad['hardware_calls']==0 and 'Playlist row 3' in bad['log'],bad
# Saved raster metadata is for editing only: playback trusts the endpoint's mode.
tampered=call('mode_metadata_not_authoritative',{'item':item(hd50,mode_spec={'width':8,'height':8})})
assert tampered['code']==0 and (tampered['width'],tampered['height'])==(1280,720),tampered

(d/'results.json').write_text(json.dumps(rows,indent=2)+'\n')
print('PASS:',len(rows),'virtual GUI-engine cases; 24 real-time output modes, pixels, PCM intervals, no hardware, stop/seek/trim/crop and errors')
