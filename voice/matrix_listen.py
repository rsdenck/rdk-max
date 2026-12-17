#!/usr/bin/env python3
# Matrix voice listener: wake-word + command capture (Vosk offline)
import os, sys, json, math, struct, subprocess, threading, unicodedata

MODEL = os.environ.get("MATRIX_MODEL") or os.environ.get("RDK_AURORA_MODEL",
       os.path.expanduser("~/.local/share/matrix/model"))

def out(line):
    try:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()
    except Exception:
        pass

def norm(s):
    s = s.lower().strip()
    s = ''.join(c for c in unicodedata.normalize('NFD', s) if unicodedata.category(c) != 'Mn')
    return ''.join(ch for ch in s if ch.isalnum() or ch.isspace()).strip()

wake_names = set()
env_name = os.environ.get("MATRIX_WAKE_NAME", "matrix")
for p in norm(env_name).split():
    if len(p) >= 3:
        wake_names.add(p)
if not wake_names:
    wake_names = {"matrix"}

armed = False
need_reset = False
wake_armed = True  # always listen for wake word
last_wake = 0.0

def set_wake(name):
    global wake_names
    parts = norm(name).split()
    ws = {p for p in parts if len(p) >= 3}
    if ws:
        wake_names = ws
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
except Exception as e:
    out("ERROR " + str(e))
    sys.exit(2)

cmd = os.environ.get("MATRIX_CAPTURE") or os.environ.get("RDK_AURORA_CAPTURE",
      "parecord --raw --format=s16le --rate=16000 --channels=1")
try:
    proc = subprocess.Popen(cmd.split(), stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, bufsize=0)
except Exception as e:
    out("ERROR " + str(e))
    sys.exit(3)

out("READY")
out("STATE wake:" + ",".join(sorted(wake_names)))

def contains_wake(text):
    t = norm(text)
    if not t:
        return False
    # match any wake token as word
    words = set(t.split())
    for w in wake_names:
        if w in words or w in t:
            return True
    return False

def strip_wake(text):
    t = text.strip()
    n = norm(t)
    words = n.split()
    # remove wake words from original roughly by rebuilding without matching tokens
    # simple: if the whole thing is basically just the wake word, return empty
    remaining = [w for w in words if w not in wake_names]
    if not remaining:
        return ""
    # try to remove wake name from original text (case-insensitive, accent-insensitive approx by token positions)
    # fallback: return original
    orig_words = t.split()
    if len(orig_words) == len(words):
        kept = [orig_words[i] for i,w in enumerate(words) if w not in wake_names]
        return " ".join(kept).strip(" ,.!?:;")
    return t

import time

while True:
    data = proc.stdout.read(3200)
    if not data:
        out("ERROR captura encerrada")
        break
    now = time.time()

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
        # wake detection
        heard = text if is_final else partial
        if wake_armed and heard and contains_wake(heard):
            # debounce
            if now - last_wake > 1.5:
                last_wake = now
                out("WAKE " + heard)
                # if there is extra content beyond wake word in final text, treat as command
                if is_final and text:
                    rest = strip_wake(text)
                    try:
                        rec.Reset()
                    except Exception:
                        pass
                    if rest:
                        out("TEXT " + rest)
                    else:
                        armed = True
                        need_reset = True
                        out("STATE ouvindo")
                else:
                    armed = True
                    need_reset = True
                    out("STATE ouvindo")

    # level meter
    n = len(data) // 2
    if n:
        vals = struct.unpack("<%dh" % n, data[:n*2])
        rms = math.sqrt(sum(v * v for v in vals) / n) / 32768.0
        out("LEVEL %.3f" % min(1.0, rms * 4.0))
