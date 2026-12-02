"""Verify selected track ReplayGain and live gain at the MediaSource PCM boundary."""
from pathlib import Path
import array
import json
import re
import subprocess
import sys

checker = Path(sys.argv[1]).resolve()
folder = Path(sys.argv[2]).resolve()
folder.mkdir(parents=True, exist_ok=True)
header = (Path(__file__).resolve().parents[1] / 'src/resource.h').read_text()
ids = dict(re.findall(r'^#define\s+IDC_ITEM_(\w+)\s+(\d+)\s*$', header, re.M))


def ffmpeg(*args):
    subprocess.run(['ffmpeg', '-nostdin', '-v', 'error', '-y', *map(str, args)], check=True, timeout=20)


source = folder / 'tagged.mkv'
tone = 'aevalsrc=0.75|-0.75:s=48000:d=1:c=stereo'
ffmpeg('-f', 'lavfi', '-i', 'color=black:s=32x32:r=25:d=1', '-f', 'lavfi', '-i', tone,
       '-map', '0:v', '-map', '1:a', '-map', '1:a', '-map', '1:a', '-map', '1:a',
       '-c:v', 'ffv1', '-c:a', 'pcm_s16le',
       '-metadata:s:a:0', 'REPLAYGAIN_TRACK_GAIN=-6.00 dB',
       '-metadata:s:a:1', 'REPLAYGAIN_ALBUM_GAIN=-20.0 dB',
       '-metadata:s:a:2', 'REPLAYGAIN_TRACK_GAIN=0 dB',
       '-metadata:s:a:3', 'REPLAYGAIN_TRACK_GAIN=invalid',
       '-metadata', 'REPLAYGAIN_TRACK_GAIN=+6.0 dB', source)
external = folder / 'external.flac'
ffmpeg('-f', 'lavfi', '-i', tone, '-c:a', 'flac', '-sample_fmt', 's16',
       '-metadata', 'REPLAYGAIN_TRACK_GAIN=-6.00 dB', external)


def probe(path):
    return json.loads(subprocess.check_output([str(checker), '--probe', str(path)], text=True, timeout=15))


metadata = probe(source)
assert metadata['best_audio_for_video'] == 1
assert {stream['index']: stream['replaygain_track_db'] for stream in metadata['streams']
        if 'replaygain_track_db' in stream} == {1: -6, 3: 0}
metadata = probe(external)
assert metadata['streams'][metadata['best_audio']]['replaygain_track_db'] == -6


def render(name, index=1, gain=0, replay=False, path=None, **extra):
    controls = {'RESIZE_FILTER': 6, 'DEINTERLACE_FILTER': 11,
                'AUDIO_VOLUME': str(gain), 'AUDIO_REPLAYGAIN': replay}
    if path:
        controls.update(AUDIO_EXTERNAL=True, AUDIO_FILE=str(path))
    config = folder / (name + '.json')
    config.write_text(json.dumps({'audio_index': index, 'controls': {ids[k]: v for k, v in controls.items()}, **extra}))
    prefix = folder / name
    result = subprocess.run([str(checker), str(source), str(prefix), '32', '32', '1', '25', 'p', '1', '1', '1', '@' + str(config)],
                            capture_output=True, text=True, timeout=15)
    assert result.returncode == 0, (name, result.stderr)
    assert json.loads(result.stdout)['audio_sample_frames'] == 48000, (name, result.stdout)
    samples = array.array('h')
    samples.frombytes(prefix.with_suffix('.s16').read_bytes())
    assert len(samples) == 96000
    return samples


original = render('off')
assert all(a == 24576 for a in original[::2]) and all(a == -24576 for a in original[1::2])
attenuated = render('track', replay=True)
assert all(a == round(24576 * 10 ** (-6 / 20)) for a in attenuated[::2])
assert render('album_only', index=2, replay=True) == original
assert render('external', index=0, replay=True, path=external) == attenuated
assert render('headroom', replay=True, gain=12, test_master_db=-6) == original
clipped = render('positive', gain=12)
assert set(clipped[::2]) == {32767} and set(clipped[1::2]) == {-32768}
silent = render('none', index=-2, gain=12, replay=True, test_master_db=-6)
assert set(silent) == {0}

changed = render('live', test_master_db=-6, test_master_after_frames=5)
at = 5 * (48000 // 25) * 2
ramp = 240 * 2
assert changed[:at] == original[:at]
assert changed[at+ramp:] == attenuated[at+ramp:]
assert changed[at] < original[at] and changed[at] > attenuated[at]
assert changed[at+ramp-2] == attenuated[at+ramp-2]
print('PASS: probe metadata for valid, zero, album-only and invalid tags; selected track gain, external FLAC, clipping, silence and live ramp')
