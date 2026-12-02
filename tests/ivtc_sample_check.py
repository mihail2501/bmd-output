"""Optional real-sample regression: checker, supplied MPEG sample, scratch directory."""
from pathlib import Path
import hashlib,json,re,subprocess,sys

checker=Path(sys.argv[1]).resolve();source=Path(sys.argv[2]).resolve()
d=Path(sys.argv[3]).resolve();d.mkdir(parents=True,exist_ok=True)
base='fieldmatch=order=auto:combmatch=full'
repair='bwdif=mode=send_frame:parity=auto:deint=interlaced'
def ff(chain,output_format='framemd5'):
    return subprocess.run(['ffmpeg','-hide_banner','-loglevel','warning','-threads','2','-filter_threads','2',
        '-i',str(source),'-an','-vf',chain,'-fps_mode','passthrough','-f',output_format,'-'],capture_output=True,check=True,timeout=60)
def hashes(data):return [s.split(',')[-1].strip() for s in data.decode().splitlines() if s and not s.startswith('#')]
a=ff(base);b=ff(base+','+repair)
plain=hashes(a.stdout);fixed=hashes(b.stdout)
marked={int(n) for n in re.findall(r'Frame #(\d+)',a.stderr.decode())}
changed=[i for i,(x,y) in enumerate(zip(plain,fixed)) if x!=y]
assert len(plain)==len(fixed) and changed
assert all(i in marked for i in changed),'Clean matched frames were altered'
results={}
for choice,name in [(5,'plain_ivtc'),(6,'ivtc_bwdif')]:
    cfg=d/(name+'.json');out=d/name
    cfg.write_text(json.dumps({'controls':{'1232':6,'1236':choice},'test_dump_all_frames':choice==6}))
    p=subprocess.run([str(checker),str(source),str(out),'720','480','1001','24000','p','1','1','0','@'+str(cfg)],capture_output=True,text=True,check=True,timeout=60)
    results[name]=json.loads(p.stdout);(d/(name+'.log')).write_text(p.stderr)
    assert out.with_suffix('.s16').stat().st_size==results[name]['audio_sample_frames']*4,'Incomplete PCM dump'
    assert 'video is already interlaced' not in p.stderr
assert results['plain_ivtc']['frames']==results['ivtc_bwdif']['frames']
assert results['plain_ivtc']['audio_sample_frames']==results['ivtc_bwdif']['audio_sample_frames']
def digest(path):
    h=hashlib.sha256()
    with open(path,'rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):h.update(chunk)
    return h.hexdigest()
assert digest(d/'plain_ivtc.s16')==digest(d/'ivtc_bwdif.s16'),'Audio changed with video repair'
# Independent FFmpeg chain reproduces the actual GUI-selected engine output.
reference='setpts=PTS-STARTPTS,'+base+','+repair+',decimate=cycle=5,setfield=prog,setsar=1,'\
          'fps=24000/1001:start_time=0:round=near,scale=iw:ih:flags=bilinear:out_color_matrix=bt601:out_range=tv,format=yuv422p,setsar=1,format=uyvy422'
process=subprocess.Popen(['ffmpeg','-hide_banner','-loglevel','error','-threads','2','-filter_threads','2',
    '-i',str(source),'-an','-vf',reference,'-fps_mode','passthrough','-pix_fmt','uyvy422','-f','rawvideo','-'],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
h=hashlib.sha256()
for chunk in iter(lambda:process.stdout.read(1024*1024),b''):h.update(chunk)
stderr=process.stderr.read();assert process.wait(timeout=60)==0,stderr.decode()
assert h.hexdigest()==digest(d/'ivtc_bwdif.uyvy'),'Engine pixels differ from independent FFmpeg result'
report={'sample':source.name,'input_frames':len(plain),'marked_interlaced_frames':len(marked),'repaired_frames':len(changed),
        'changed_unmarked_frames':0,'output_frames':results['ivtc_bwdif']['frames'],'output_rate':'24000/1001',
        'audio_sample_frames':results['ivtc_bwdif']['audio_sample_frames'],'audio_identical':True,'engine_reference_pixels':'PASS',
        'filter':results['ivtc_bwdif']['filter']}
(d/'results.json').write_text(json.dumps(report,indent=2)+'\n')
# Keep the compact verification report, not a second copy of the supplied video.
(d/'ivtc_bwdif.uyvy').unlink()
print(json.dumps(report,indent=2))
