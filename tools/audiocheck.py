"""Check a raw audio dump made with SP_AUDIO_DUMP.
Input: signed 16-bit stereo. Each pair is stored right, left (the runtime's word swap).
Prints per-second RMS and peak for both channels, and can write a WAV.
Usage: audiocheck.py dump.raw [rate=22050] [out.wav]"""
import array
import math
import sys
import wave

data = array.array('h')
raw = open(sys.argv[1], 'rb').read()
data.frombytes(raw[:len(raw) // 4 * 4])
rate = int(sys.argv[2]) if len(sys.argv) > 2 else 22050
right = data[0::2]
left = data[1::2]
frames = len(left)
print('frames %d, %.1f s at %d Hz' % (frames, frames / rate, rate))
silent = 0
clipped = 0
for sec in range(0, frames // rate):
    l = left[sec * rate:(sec + 1) * rate]
    r = right[sec * rate:(sec + 1) * rate]
    rms_l = math.sqrt(sum(x * x for x in l) / len(l))
    rms_r = math.sqrt(sum(x * x for x in r) / len(r))
    peak = max(max(abs(x) for x in l), max(abs(x) for x in r))
    # count large sample-to-sample jumps: a rough click / garbage detector
    jumps = sum(1 for i in range(1, len(l)) if abs(l[i] - l[i - 1]) > 20000)
    if rms_l < 5 and rms_r < 5:
        silent += 1
    if peak >= 32767:
        clipped += 1
    print('%4d s  rmsL %6.0f  rmsR %6.0f  peak %5d  jumps %d' % (sec, rms_l, rms_r, peak, jumps))
print('silent seconds: %d, clipped seconds: %d' % (silent, clipped))
if len(sys.argv) > 3:
    out = wave.open(sys.argv[3], 'wb')
    out.setnchannels(2)
    out.setsampwidth(2)
    out.setframerate(rate)
    inter = array.array('h', [0]) * (frames * 2)
    inter[0::2] = left
    inter[1::2] = right
    out.writeframes(inter.tobytes())
    out.close()
