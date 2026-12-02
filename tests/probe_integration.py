from pathlib import Path
import json, subprocess, sys

checker=Path(sys.argv[1]).resolve()
folder=Path(sys.argv[2]).resolve()
folder.mkdir(parents=True,exist_ok=True)
def generate(name,filter,extra=()):
    path=folder/name
    subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-f','lavfi','-i',filter,
                    '-c:v','ffv1',*extra,str(path)],check=True)
    return path
def probe(path):
    result=json.loads(subprocess.check_output([str(checker),'--probe',str(path)],text=True))
    video=next(s for s in result['streams'] if s['index']==result['best_video'])
    return result,video
reports=[]
path=generate('pal_sar.mkv','testsrc2=s=720x576:r=25:d=2,setsar=16/15,setfield=tff',('-field_order','tt'))
result,video=probe(path)
assert (video['sar_num'],video['sar_den'],video['dar_num'],video['dar_den'])==(16,15,4,3),video
assert not video['vfr'] and video['scan']=='TFF',video
reports.append({'name':path.name,'video':video})
path=generate('cfr_23976.mkv','testsrc2=s=160x90:r=24000/1001:d=3')
result,video=probe(path)
assert not video['vfr'] and abs(video['fps']-24000/1001)<.001,video
reports.append({'name':path.name,'video':video})
path=generate('variable.mkv',"testsrc2=s=160x90:r=25:d=6,select='if(lt(t,2),1,not(mod(n,2)))'",('-fps_mode','vfr'))
result,video=probe(path)
assert video['vfr'] and 10<video['fps_avg']<22 and video['fps_avg_estimated'],video
reports.append({'name':path.name,'video':video})
for name,source,options,rate in (
    ('sparse_pts_pal.mpg','color=c=red:s=720x576:r=25:d=4',('-q:v','8'),25),
    ('sparse_pts_small.mpg','color=c=red:s=160x120:r=25:d=4',('-q:v','31'),25),
    ('sparse_pts_interlaced.mpg','color=c=blue:s=720x576:r=25:d=4',('-q:v','8','-flags','+ilme+ildct'),25),
    ('sparse_pts_ntsc.mpg','color=c=blue:s=720x480:r=30000/1001:d=4',('-q:v','20','-f','vob'),30000/1001),
):
    path=folder/name
    subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-y','-f','lavfi','-i',source,
                    '-c:v','mpeg2video','-bf','2',*options,str(path)],check=True)
    reference=json.loads(subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0',
                      '-show_packets','-show_entries','packet=pts','-of','json',str(path)],text=True))
    packets=reference['packets'];valid_pts=sum('pts' in packet for packet in packets)
    assert valid_pts<len(packets),('Regression fixture must have missing packet PTS',name,valid_pts,len(packets))
    result,video=probe(path)
    assert not video['vfr'] and abs(video['fps']-rate)<.001 and not video.get('fps_avg_estimated',False),video
    if name in ('sparse_pts_pal.mpg','sparse_pts_small.mpg','sparse_pts_ntsc.mpg'):
        assert video['cadence_confirmation']=='decoded-frames' and video['cadence_sample_frames']>=90,video
    reports.append({'name':name,'packets':len(packets),'packet_pts':valid_pts,'video':video})
# False VFR previously also disabled the agreed automatic 25p -> 60i telecine.
config=folder/'mpeg_telecine.json'
config.write_text(json.dumps({'controls':{'1232':6,'1212':1}}))
result=json.loads(subprocess.check_output([str(checker),str(folder/'sparse_pts_pal.mpg'),
                 str(folder/'mpeg_telecine'),'32','32','1','30','tff','1','1','0','@'+str(config)],text=True))
assert result['telecine']=='23232' and result['frames']>=110,result
reports.append({'name':'MPEG CFR automatic telecine restored',**result})
(folder/'probe-results.json').write_text(json.dumps(reports,indent=2)+'\n')
print('PASS: SAR/DAR/TFF, quantized CFR, confirmed VFR, four sparse-PTS MPEG CFR regressions and automatic telecine')
