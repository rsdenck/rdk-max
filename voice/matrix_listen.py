#!/usr/bin/env python3
# Matrix voice listener: wake word + command capture (Vosk offline)
import os, sys, json, math, struct, subprocess, threading, unicodedata, time, shutil

MODEL = os.environ.get("MATRIX_MODEL") or os.path.expanduser("~/.local/share/matrix/model")
LOG_PATH = os.environ.get("MATRIX_VOICE_LOG", "/var/log/matrix/voice.log")
try:
    os.makedirs(os.path.dirname(LOG_PATH), exist_ok=True)
except Exception:
    LOG_PATH = "/tmp/matrix-voice.log"

def _log(msg):
    try:
        with open(LOG_PATH, "a", buffering=1) as f:
            f.write(time.strftime("%Y-%m-%d %H:%M:%S ") + msg + "\n")
    except Exception:
        pass

def out(line):
    try:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()
    except Exception:
        pass
    _log(line)

def norm(s):
    s = s.lower().strip()
    s = ''.join(c for c in unicodedata.normalize('NFD', s) if unicodedata.category(c) != 'Mn')
    return ''.join(ch for ch in s if ch.isalnum() or ch.isspace()).strip()

ALIASES = {
    "matrix": ["matrix","matriz"],
    "jarvis": ["jarvis","jarves","javis","garvis"],
    "mous": ["mous","mouse","maus","mauce"],
}

wake_names = set()
env_name = os.environ.get("MATRIX_WAKE_NAME", "matrix")
for p in norm(env_name).split():
    if len(p) >= 3:
        wake_names.add(p)
        for k, vals in ALIASES.items():
            if p == k or p in vals or k.startswith(p[:4]):
                wake_names.update(vals)
if not wake_names:
    wake_names = {"matrix", "matriz"}

armed = False
need_reset = False
wake_armed = True
last_wake = 0.0

def set_wake(name):
    global wake_names, wake_rec
    parts = norm(name).split()
    ws = set()
    for p in parts:
        if len(p) >= 3:
            ws.add(p)
            for k, vals in ALIASES.items():
                if p == k or p in vals or k.startswith(p[:4]):
                    ws.update(vals)
    if not ws:
        ws = {"matrix", "matriz"}
    wake_names = ws
    try:
        grammar = json.dumps([" ".join(sorted(ws))] + sorted(ws) + ["sim", "pare", "status", "silencio"])
        wake_rec = KaldiRecognizer(model, 16000, grammar)
        wake_rec.SetWords(False)
    except Exception as e:
        out("ERROR wake_grammar:" + str(e))
    out("STATE wake:" + ",".join(sorted(wake_names)))

def reader():
    global armed, need_reset, wake_armed
    for line in sys.stdin:
        raw = line.strip()
        c = raw.upper()
        if c == "ARM":
            armed = True
            need_reset = True
            out("STATE ouvindo")
        elif c == "DISARM":
            armed = False
            out("STATE repouso")
        elif c.startswith("SETWAKE "):
            set_wake(raw[8:].strip())
        elif c == "WAKEON":
            wake_armed = True
            out("STATE repouso")
        elif c == "WAKEOFF":
            wake_armed = False
        elif c == "QUIT":
            os._exit(0)

threading.Thread(target=reader, daemon=True).start()

try:
    from vosk import Model, KaldiRecognizer, SetLogLevel
    SetLogLevel(-1)
    model = Model(MODEL)
    rec = KaldiRecognizer(model, 16000)
    rec.SetWords(False)
    wake_rec = KaldiRecognizer(model, 16000, json.dumps(sorted(wake_names) + ["sim", "pare", "status", "silencio"]))
    wake_rec.SetWords(False)
except Exception as e:
    out("ERROR model:" + str(e))
    sys.exit(2)

def list_sources():
    env = os.environ.copy()
    sources = []
    try:
        r = subprocess.run(["pactl", "list", "short", "sources"], capture_output=True, text=True, timeout=3, env=env)
        for line in r.stdout.splitlines():
            parts = line.split()
            if len(parts) >= 2:
                sources.append(parts[1])
    except Exception:
        pass
    return sources

def detect_candidates():
    env = os.environ.copy()
    cmd = os.environ.get("MATRIX_CAPTURE")
    if cmd:
        return [(cmd.split(), "env:MATRIX_CAPTURE")]
    sources = list_sources()
    def is_input(name):
        n = name.lower()
        if "monitor" in n:
            return False
        return any(k in n for k in ["input","mic","source","analog","usb","bluez","headset","hw","alsa","pipewire","pulse"])
    preferred = None
    try:
        r = subprocess.run(["pactl", "get-default-source"], capture_output=True, text=True, timeout=3, env=env)
        ds = r.stdout.strip()
        if ds and ds.lower() != "@default_source@":
            preferred = ds
    except Exception:
        pass
    ordered = []
    if preferred:
        ordered.append(preferred)
    for s in sources:
        if is_input(s) and s not in ordered:
            ordered.append(s)
    for s in sources:
        if s not in ordered and "monitor" not in s.lower():
            ordered.append(s)
    # include monitors last (they are also sound inputs)
    for s in sources:
        if s not in ordered:
            ordered.append(s)

    candidates = []
    if shutil.which("parec"):
        candidates.append((["parec","--raw","--format=s16le","--rate=16000","--channels=1","--device=@DEFAULT_SOURCE@"], "parec-default-source"))
        for s in ordered:
            candidates.append((["parec","--raw","--format=s16le","--rate=16000","--channels=1","--device="+s], "parec:"+s))
        candidates.append((["parec","--raw","--format=s16le","--rate=16000","--channels=1"], "parec-default"))
    if shutil.which("parecord"):
        candidates.append((["parecord","--raw","--format=s16le","--rate=16000","--channels=1","-"], "parecord-default"))
        for s in ordered:
            candidates.append((["parecord","--device="+s,"--raw","--format=s16le","--rate=16000","--channels=1","-"], "parecord:"+s))
    if shutil.which("pw-record"):
        candidates.append((["pw-record","--format=s16","--rate=16000","--channels=1","-"], "pw-default"))
        for s in ordered:
            candidates.append((["pw-record","--target",s,"--format=s16","--rate=16000","--channels=1","-"], "pw:"+s))
    if shutil.which("arecord"):
        candidates.append((["arecord","-q","-t","raw","-f","S16_LE","-r","16000","-c","1","-"], "arecord-default"))
    if not candidates:
        candidates.append((None, "none"))
    return candidates

def open_capture():
    candidates = detect_candidates()
    last_err = "none"
    for cmd, desc in candidates:
        if not cmd:
            continue
        out("STATE source_try:" + desc)
        _log("CAPTURE_CMD=" + " ".join(cmd))
        try:
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)
            # probe: ensure it produces data
            time.sleep(0.25)
            if p.poll() is not None:
                last_err = "exit:" + desc
                continue
            chunk = p.stdout.read(640)
            if not chunk:
                try: p.kill()
                except Exception: pass
                last_err = "nodata:" + desc
                continue
            # push back by keeping chunk? easier: we just return proc and handle first chunk loss (tiny)
            # store probe chunk on proc
            p._probe_chunk = chunk
            return p, desc, candidates
        except Exception as e:
            last_err = str(e)
            continue
    out("ERROR no-audio-capture:" + last_err)
    return None, last_err, candidates

def contains_wake(text):
    t = norm(text)
    if not t:
        return False
    words = t.split()
    for w in wake_names:
        if w in words:
            return True
        for tok in words:
            if len(tok) >= 4 and len(w) >= 4 and (tok.startswith(w[:4]) or w.startswith(tok[:4])):
                return True
        if len(w) >= 5 and w in t:
            return True
    return False

def strip_wake(text):
    t = text.strip()
    n = norm(t)
    words = n.split()
    remaining = [w for w in words if w not in wake_names]
    if not remaining:
        return ""
    orig_words = t.split()
    if len(orig_words) == len(words):
        kept = [orig_words[i] for i, w in enumerate(words) if w not in wake_names]
        return " ".join(kept).strip(" ,.!?:;")
    return t

proc, src_desc, candidates = open_capture()
out("READY")
out("STATE wake:" + ",".join(sorted(wake_names)))

candidate_idx = 0
last_data = time.time()

while True:
    if proc is None:
        time.sleep(2)
        proc, src_desc, candidates = open_capture()
        if proc is None:
            continue
        out("STATE source:" + src_desc)

    probe = getattr(proc, "_probe_chunk", None)
    if probe:
        proc._probe_chunk = None
        data = probe + proc.stdout.read(3200 - len(probe))
    else:
        data = proc.stdout.read(3200)
    if not data:
        out("ERROR captura encerrada")
        try:
            proc.kill()
        except Exception:
            pass
        proc = None
        time.sleep(1)
        continue

    last_data = time.time()

    if armed and need_reset:
        try:
            rec.Reset()
        except Exception:
            pass
        need_reset = False

    text = ""
    partial = ""
    is_final = False
    if rec.AcceptWaveform(data):
        text = json.loads(rec.Result()).get("text", "").strip()
        is_final = True
        if text:
            out("FINAL " + text)
    else:
        partial = json.loads(rec.PartialResult()).get("partial", "").strip()

    if armed:
        if partial:
            out("PART " + partial)
        if is_final and text:
            out("TEXT " + text)
            armed = False
            out("STATE repouso")
    else:
        wake_text = ""
        if wake_armed:
            if wake_rec.AcceptWaveform(data):
                wake_text = json.loads(wake_rec.Result()).get("text", "").strip()
            else:
                wake_text = json.loads(wake_rec.PartialResult()).get("partial", "").strip()
        full = text if is_final else partial
        heard = full if contains_wake(full) else (wake_text or full)
        if wake_armed and heard and contains_wake(heard):
            now = time.time()
            if now - last_wake > 1.2:
                last_wake = now
                out("WAKE " + heard)
                rest = strip_wake(heard)
                try:
                    rec.Reset()
                    wake_rec.Reset()
                except Exception:
                    pass
                if rest and len(rest.split()) >= 2:
                    out("TEXT " + rest)
                else:
                    armed = True
                    need_reset = True
                    out("STATE ouvindo")

    n = len(data) // 2
    if n:
        vals = struct.unpack("<%dh" % n, data[:n*2])
        rms = math.sqrt(sum(v * v for v in vals) / n) / 32768.0
        out("LEVEL %.3f" % min(1.0, rms * 4.0))
