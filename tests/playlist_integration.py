"""Production GUI engine probe/validate while another row plays/stops."""
from pathlib import Path
import json,struct,subprocess,sys,wave,zlib
checker=Path(sys.argv[1]).resolve();d=Path(sys.argv[2]).resolve();d.mkdir(parents=True,exist_ok=True)
video=d/'playing.mkv';audio=d/'other.wav';logo=d/'other.png'
subprocess.run(['ffmpeg','-nostdin','-v','error','-y','-f','lavfi','-i','testsrc2=s=32x32:r=25:d=0.8','-c:v','ffv1',str(video)],check=True)
with wave.open(str(audio),'wb') as w:w.setparams((1,2,44100,0,'NONE','not compressed'));w.writeframes(b'\0\0'*44100)
def chunk(kind,value):return struct.pack('>I',len(value))+kind+value+struct.pack('>I',zlib.crc32(kind+value)&0xffffffff)
logo.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',1,1,8,6,0,0,0))+chunk(b'IDAT',zlib.compress(b'\0\xff\xff\xff\xff'))+chunk(b'IEND',b''))
playing={'file':str(video),'device':-2,'mode':int.from_bytes(b'palp','big'),'controls':{}}
# This is another row's edit, with a different audio source and PNG decoder.
other={'file':str(video)}
import re
resource=(Path(__file__).resolve().parents[1]/'src/resource.h').read_text();ids={k:int(v) for k,v in re.findall(r'^#define\s+(IDC_ITEM_\w+)\s+(\d+)',resource,re.M)}
other['controls']={str(ids['IDC_ITEM_AUDIO_EXTERNAL']):True,str(ids['IDC_ITEM_AUDIO_FILE']):str(audio),str(ids['IDC_ITEM_LOGO']):True,str(ids['IDC_ITEM_LOGO_FILE']):str(logo)}
rows=[]
def run(name,concurrent=False,**extra):
    request={'item':playing,**extra}
    if concurrent:request.update({'concurrent_queries':80,'query_file':str(video),'query_item':other})
    path=d/(name+'.json');path.write_text(json.dumps(request))
    p=subprocess.run([str(checker),str(path)],capture_output=True,text=True,timeout=15)
    assert p.returncode==0,(name,p.stderr)
    r=json.loads(p.stdout);assert r['code']==0 and r['hardware_calls']==0,(name,r)
    if concurrent:assert r['queries']==80 and r['query_errors']==0 and r['live_queries']>0,(name,r)
    # Keep the concurrency report compact; the other test groups retain logs.
    rows.append({'name':name,**{k:v for k,v in r.items() if k not in ('log','presented')},'concurrent_log_lines':r['log'].count('Concurrent playlist query')})
    return r
baseline=run('baseline');assert baseline['frames']==40
normal=run('edit_during_play',True);assert normal['frames']==40 and normal['first_hash']==baseline['first_hash']
cancel=run('edit_during_stop',True,stop_after_frames=5);assert cancel['frames']==5
debug=run('debug_edit_during_stop',True,stop_after_frames=6,item={**playing,'debug':True});assert debug['frames']==6
(d/'results.json').write_text(json.dumps(rows,indent=2)+'\n')
print('PASS: 4 playback/concurrent editing cases, 240 production probe/validate requests, unchanged frames, safe cancellation/log delivery')
