"""Run with: python media_integration.py /path/to/bmd-media-check /tmp/cases."""
from pathlib import Path
import array
import json
import subprocess
import sys
import time

checker = Path(sys.argv[1]).resolve()
folder = Path(sys.argv[2]).resolve()
folder.mkdir(parents=True, exist_ok=True)
results = []

def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *map(str, args)], check=True)

def check(name, file, width=720, height=576, duration=1000, scale=25000, scan="tff", sar=(16, 15), seconds=0, extra=""):
    prefix = folder / name
    command = [str(checker), str(file), str(prefix), str(width), str(height), str(duration), str(scale), scan, str(sar[0]), str(sar[1]), str(seconds)]
    if extra:
        command.append(extra)
    run = subprocess.run(command, text=True, capture_output=True, timeout=50)
    if run.returncode:
        raise RuntimeError(name + ": " + run.stderr)
    result = json.loads(run.stdout)
    result["name"] = name
    assert result["frames"] > 0, result
    expected_samples = 0 if extra=="audio-off" else result["frames"] * duration * 48000 // scale
    assert result["audio_sample_frames"] == expected_samples, result
    results.append(result)
    print(name, result, flush=True)
    return result, prefix

wide = folder / "wide_тест 1920x817.mkv"
ffmpeg("-f", "lavfi", "-i", "color=c=red:s=1920x817:r=25:d=2,format=yuv444p", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=2", "-map", "0:v", "-map", "1:a", "-c:v", "ffv1", "-c:a", "pcm_s16le", "-ac", "2", wide)
r, prefix = check("wide-pal", wide)
assert r["frames"] == 50 and r["nonzero_samples"] > 0, r
r, prefix = check("wide-hd", wide, 1920, 1080, scan="p", sar=(1, 1))
pixels = (Path(str(prefix) + ".uyvy")).read_bytes()
rows = [pixels[y * 1920 * 2 + 1920 + 1] for y in range(1080)]
active = [y for y, value in enumerate(rows) if value > 30]
assert active[0] == 131 and active[-1] == 947 and len(active) == 817, (active[0], active[-1], len(active))
r, _ = check("one-second-limit", wide, seconds=1)
assert r["frames"] == 25, r
r, _ = check("fractional-clock", wide, duration=1001, scale=30000, scan="p")
assert 59 <= r["frames"] <= 60, r
r, _ = check("audio-off", wide, extra="audio-off")
assert r["audio_sample_frames"] == 0, r
start = time.monotonic()
r, _ = check("cancel-full-queue", wide, extra="cancel")
assert r["frames"] == 1 and time.monotonic()-start < 5, r

anamorphic = folder / "anamorphic.mkv"
ffmpeg("-f", "lavfi", "-i", "color=c=red:s=720x576:r=25:d=1,setsar=64/45", "-c:v", "ffv1", anamorphic)
r, prefix = check("anamorphic-to-4x3", anamorphic)
pixels = Path(str(prefix) + ".uyvy").read_bytes()
active = [y for y in range(576) if pixels[y * 720 * 2 + 720 + 1] > 30]
# Simple no longer expands the visible edge into the adjacent black rows via
# the old mandatory vertical smoothing; allow the scaler's even-row rounding.
assert 68 <= active[0] <= 74 and 500 <= active[-1] <= 507, (active[0], active[-1])

fields = folder / "fields.mkv"
ffmpeg("-f", "lavfi", "-i", "nullsrc=s=32x32:r=50:d=1,geq=lum='if(mod(N,2),235,16)':cb=128:cr=128", "-c:v", "ffv1", fields)
for scan, expected in [("tff", (16, 235)), ("bff", (235, 16))]:
    r, prefix = check("fields-" + scan, fields, scan=scan)
    pixels = Path(str(prefix) + ".uyvy").read_bytes()
    levels = (pixels[360 * 2 + 1], pixels[720 * 2 + 360 * 2 + 1])
    assert levels == expected, (scan, levels)
    assert r["frames"] == 25 and r["nonzero_samples"] == 0, r

# At native geometry, alternating spatial lines must be vertically filtered,
# including replicated boundary rows. This also checks packed U/Y/V processing.
stripes = folder / "spatial-lines.mkv"
ffmpeg("-f", "lavfi", "-i", "nullsrc=s=32x32:r=50:d=0.2,geq=lum='if(mod(Y,2),235,16)':cb=128:cr=128", "-c:v", "ffv1", stripes)
alternate_filter=folder / "vlpf-alt.json"
alternate_filter.write_text(json.dumps({"controls":{"1238":3}}))
r, prefix = check("vertical-lowpass", stripes, 32, 32, sar=(1, 1), extra="@"+str(alternate_filter))
pixels = Path(str(prefix) + ".uyvy").read_bytes()
levels = [pixels[y * 64 + 1] for y in range(32)]
assert levels[0] == 71 and levels[-1] == 180 and all(v == 126 for v in levels[1:-1]), levels
assert all(pixels[i] == 128 for i in range(0, len(pixels), 2)), "Chroma was corrupted by field packing"
assert r["frames"] == 5, r

odd = folder / "odd-fields.mkv"
ffmpeg("-f", "lavfi", "-i", "testsrc2=s=32x32:r=50", "-frames:v", "3", "-c:v", "ffv1", odd)
r, _ = check("unmatched-final-field", odd, 32, 32, sar=(1, 1))
assert r["frames"] == 1, r
r, _ = check("fractional-interlaced", wide, duration=1001, scale=30000, scan="bff")
assert 59 <= r["frames"] <= 60, r

delayed = folder / "audio-delay.mkv"
ffmpeg("-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=2", "-itsoffset", "0.5", "-f", "lavfi", "-i", "sine=frequency=880:sample_rate=48000:duration=1.5", "-map", "0:v", "-map", "1:a", "-c:v", "ffv1", "-c:a", "pcm_s16le", delayed)
r, prefix = check("audio-delay", delayed)
pcm = array.array("h", Path(str(prefix) + ".s16").read_bytes())
assert not any(pcm[:int(0.4 * 48000) * 2]), "Initial audio offset was lost"
assert any(pcm[int(0.6 * 48000) * 2:int(0.9 * 48000) * 2]), "Delayed tone is missing"
surround = folder / "surround.mkv"
ffmpeg("-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=1", "-f", "lavfi", "-i", "aevalsrc=0.05*sin(2*PI*440*t)|0.05*sin(2*PI*880*t)|0|0|0|0:s=44100:d=1:c=5.1", "-map", "0:v", "-map", "1:a", "-c:v", "ffv1", "-c:a", "pcm_s16le", surround)
r, _ = check("surround-to-stereo", surround)
assert r["frames"] == 25 and r["nonzero_samples"] > 0, r

bad = folder / "not-video.wav"
ffmpeg("-f", "lavfi", "-i", "sine=duration=0.2", bad)
run = subprocess.run([str(checker), str(bad), str(folder / "bad"), "720", "576", "1000", "25000", "tff", "16", "15", "0"], capture_output=True, timeout=10)
assert run.returncode != 0, "Audio-only input must fail with a clear no-video error"
results.append({"name": "audio-only-rejected", "passed": True})
(folder / "results.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
print("PASS:", len(results), "media integration cases")
