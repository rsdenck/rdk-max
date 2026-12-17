#!/usr/bin/env python3
# Matrix TTS worker: Kokoro neural TTS (voz humana pt-BR)
# Protocolo: lê JSON por stdin, fala, emite eventos por stdout.
import os, sys, json, time, tempfile, subprocess, threading

os.environ.setdefault("XDG_RUNTIME_DIR", "/run/user/1000")
if "PULSE_SERVER" not in os.environ:
    os.environ["PULSE_SERVER"] = "unix:/run/user/%d/pulse/native" % os.getuid()

DEFAULT_VOICE = os.environ.get("MATRIX_TTS_VOICE", "pf_dora")
DEFAULT_SPEED = float(os.environ.get("MATRIX_TTS_SPEED", "1.0"))
ENGINE = os.environ.get("MATRIX_TTS_ENGINE", "kokoro")  # kokoro | piper | espeak

def out(obj):
    try:
        sys.stdout.write(json.dumps(obj) + "\n")
        sys.stdout.flush()
    except Exception:
        pass

def speak_espeak(text, voice, speed):
    # fallback robótico
    v = "pt-br"
    rate = int(175 * speed)
    subprocess.run(["espeak-ng", "-v", v, "-s", str(rate), text],
                   capture_output=True)

pipe = None
def load_kokoro():
    global pipe
    from kokoro import KPipeline
    pipe = KPipeline(lang_code="p", device="cpu")
    return pipe

def speak_kokoro(text, voice, speed):
    import numpy as np
    import soundfile as sf
    if pipe is None:
        load_kokoro()
    chunks = []
    for gs, ps, audio in pipe(text, voice=voice, speed=speed):
        chunks.append(audio)
    if not chunks:
        return False
    full = np.concatenate(chunks)
    audio16 = (np.clip(full, -1, 1) * 32767).astype(np.int16)
    fd, path = tempfile.mkstemp(suffix=".wav")
    os.close(fd)
    try:
        sf.write(path, audio16, 24000)
        subprocess.run(["paplay", path], capture_output=True)
    finally:
        try:
            os.unlink(path)
        except Exception:
            pass
    return True

def speak(text, voice, speed):
    voice = voice or DEFAULT_VOICE
    speed = speed or DEFAULT_SPEED
    if ENGINE == "kokoro":
        try:
            return speak_kokoro(text, voice, speed)
        except Exception as e:
            out({"event": "warn", "msg": "kokoro falhou: %s" % e})
            try:
                return speak_espeak(text, voice, speed)
            except Exception:
                return False
    elif ENGINE == "espeak":
        return speak_espeak(text, voice, speed)
    return False

def main():
    out({"event": "ready", "engine": ENGINE, "voice": DEFAULT_VOICE})
    # pré-carrega kokoro em background para não travar o primeiro uso
    if ENGINE == "kokoro":
        threading.Thread(target=lambda: (load_kokoro(), out({"event": "model_loaded"})), daemon=True).start()
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        if line == "QUIT":
            break
        try:
            req = json.loads(line)
        except Exception:
            req = {"text": line}
        text = (req.get("text") or "").strip()
        if not text:
            continue
        voice = req.get("voice") or DEFAULT_VOICE
        speed = req.get("speed") or DEFAULT_SPEED
        out({"event": "start", "voice": voice})
        t0 = time.time()
        ok = speak(text, voice, speed)
        out({"event": "done", "ok": ok, "ms": int((time.time() - t0) * 1000)})

if __name__ == "__main__":
    main()