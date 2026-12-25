import array, math, os, random, struct, subprocess, sys
T = sys.argv[1]
p = lambda n: os.path.join(T, n)
def ff(*a):
    subprocess.run(("ffmpeg", "-v", "error", "-y") + a, check=True)
def vf(mode, a, b):
    r = subprocess.run([p("vf"), mode, a, b], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr[-2000:]
    return [int(x) for x in r.stdout.split()]
def pcm(path):
    ff("-i", path, "-ac", "1", "-ar", "16000", "-f", "s16le", p("raw"))
    return array.array("h", open(p("raw"), "rb").read())
def same(a, b, least):
    """Best correlation within +-10 ms."""
    best = 0
    n = min(len(a), len(b)) - 400
    for lag in range(-160, 161, 1):
        x = a[200:n:7]; y = b[200 + lag:n + lag:7]
        k = min(len(x), len(y))
        s = sum(x[i] * y[i] for i in range(k))
        e = math.sqrt(sum(v * v for v in x) * float(sum(v * v for v in y)) or 1)
        best = max(best, s / e)
    assert best > least, best
    return best
# a voice-like sweep, 5 s
SRC = "aevalsrc='0.4*sin(2*PI*(200+60*t)*t)+0.2*sin(2*PI*(700+90*t)*t)':d=5:s=%d"
for rate, ch in ((8000, 1), (16000, 1), (16000, 2), (22050, 1), (44100, 2), (48000, 1)):
    ff("-f", "lavfi", "-i", SRC % rate, "-ac", str(ch), "-c:a", "pcm_s16le", p("in.wav"))
    rc, done, ms = vf("e", p("in.wav"), p("o.ogg"))
    assert (rc, done) == (0, 1000) and abs(ms - 5000) < 3, (rc, done, ms)
    a, b = pcm(p("in.wav")), pcm(p("o.ogg"))
    assert abs(len(a) - len(b)) < 50, (rate, len(a), len(b))
    c = same(a, b, 0.9)
    rc, done, ms = vf("d", p("o.ogg"), p("back.wav"))
    assert (rc, done) == (0, 1000) and abs(ms - 5000) < 3, (rc, done, ms)
    print("encode %d Hz x%d: match %.3f, back %.3f, %d bytes" % (
        rate, ch, c, same(a, pcm(p("back.wav")), 0.9), os.path.getsize(p("o.ogg"))))
# what phones send: 48 kHz ffmpeg/libopus files, long and short packets, stereo
for br, fd, ch in (("16k", "60", 1), ("32k", "20", 1), ("64k", "20", 2), ("24k", "120", 1), ("16k", "2.5", 1)):
    ff("-f", "lavfi", "-i", SRC % 48000, "-ac", str(ch), "-c:a", "libopus", "-b:a", br,
       "-frame_duration", fd, p("t.ogg"))
    rc, done, ms = vf("d", p("t.ogg"), p("t.wav"))
    assert rc == 0 and abs(ms - 5000) < 130, (rc, ms)
    print("decode %s %s ms x%d: match %.3f" % (br, fd, ch, same(pcm(p("t.ogg")), pcm(p("t.wav")), 0.9)))
# a recorder that was cut off leaves size 0 in the header
w = bytearray(open(p("in.wav"), "rb").read()); i = w.index(b"data")
w[i + 4:i + 8] = b"\0\0\0\0"; open(p("cut.wav"), "wb").write(w)
assert vf("e", p("cut.wav"), p("x.ogg"))[0] == 0
# not ours, empty, missing
open(p("empty"), "wb").close()
for m in "de":
    assert vf(m, p("empty"), p("x"))[0] == -2
    assert vf(m, p("nofile"), p("x"))[0] == -1
    assert vf(m, p("vf"), p("x"))[0] == -2
# damaged input must end cleanly (address sanitizer watches)
random.seed(1)
for m, name in (("d", "t.ogg"), ("d", "o.ogg"), ("e", "in.wav")):
    good = open(p(name), "rb").read()[:30000]
    for k in range(60):
        b = bytearray(good[:random.randrange(1, len(good))] if k % 2 else good)
        for _ in range(random.randrange(1, 12)):
            b[random.randrange(min(len(b), 200 if k % 3 else len(b)))] = random.randrange(256)
        open(p("bad"), "wb").write(b)
        vf(m, p("bad"), p("x"))
print("voicefile ok")
