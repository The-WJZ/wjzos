import json, base64, os, time, urllib.request, urllib.error, wave

ROOT = r"E:\wjzos\promo"
OUT = os.path.join(ROOT, "vo_fix")
lines = [x.strip() for x in open(r"E:\api key.txt", encoding="utf-8-sig").read().splitlines() if x.strip()]
base = lines[0].rstrip("/")
key = lines[1]
url = base + "/chat/completions"

STYLE = (
    "你是这个项目的独立开发者，凌晨收工前对着麦克风，跟一起折腾系统的朋友随便聊聊。"
    "不要播音腔，不要广告腔，不要喊口号，不要每句都上扬。"
    "语气真诚、克制，带一点疲惫后的兴奋；短句，自然停顿，口语化，"
    "语速中等偏快，句尾放松，可以有一点吞字，但关键信息要清楚。"
    "这是同一段口播里的连续几句，保持情绪和音量一致。"
)

items = {
    "v14a": "顺便给你看看我现在的开发机：一台三星 R428，奔腾 T4400，4GB 内存，英伟达 GeForce 310M，系统是 Windows 11 64 位。",
    "v14b": "这个项目就是在它上面一点点做出来的。",
    "v14c": "如果你愿意赞助一台开发机，或者通过爱发电支持我，真的能让我继续做下去——不赞助的话，这个项目真的很难坚持了。",
}

meta = []
for tid, text in items.items():
    out = os.path.join(OUT, tid + ".wav")
    if os.path.exists(out) and os.path.getsize(out) > 4000:
        with wave.open(out, "rb") as w:
            dur = round(w.getnframes() / float(w.getframerate()), 3)
        print(tid, "cached", dur, flush=True)
        continue
    payload = {
        "model": "mimo-v2.5-tts",
        "messages": [
            {"role": "user", "content": STYLE},
            {"role": "assistant", "content": text},
        ],
        "audio": {"format": "wav", "voice": "苏打"},
    }
    ok = False
    for attempt in range(3):
        t = time.time()
        try:
            req = urllib.request.Request(
                url,
                data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
                headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"},
            )
            with urllib.request.urlopen(req, timeout=420) as r:
                data = json.loads(r.read())
                msg = data["choices"][0]["message"]
                audio_b64 = msg.get("audio", {}).get("data")
                if not audio_b64:
                    raise RuntimeError("no audio")
                raw = base64.b64decode(audio_b64)
                open(out, "wb").write(raw)
                wav = wave.open(out, "rb")
                dur = round(wav.getnframes() / float(wav.getframerate()), 3)
                wav.close()
                print(tid, "ok", dur, "sec", round(time.time() - t, 1), "bytes", len(raw), flush=True)
                ok = True
                break
        except urllib.error.HTTPError as e:
            print(tid, "HTTP", e.code, flush=True)
        except Exception as e:
            print(tid, "ERR", type(e).__name__, str(e)[:160], flush=True)
        time.sleep(3)
    if not ok:
        print(tid, "FAILED", flush=True)
print("DONE", flush=True)