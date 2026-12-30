import json, base64, os, time, urllib.request, urllib.error, wave

ROOT = r"E:\wjzos\promo"
VO = os.path.join(ROOT, "vo")
os.makedirs(VO, exist_ok=True)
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

items = json.load(open(os.path.join(ROOT, "voice_lines.json"), encoding="utf-8"))
meta = []
for it in items:
    out = os.path.join(VO, it["id"] + ".wav")
    if os.path.exists(out) and os.path.getsize(out) > 8000:
        with wave.open(out, "rb") as w:
            dur = round(w.getnframes() / float(w.getframerate()), 3)
        meta.append({"id": it["id"], "file": it["id"] + ".wav", "text": it["text"], "subtitle": it["subtitle"], "duration": dur, "status": "cached"})
        print(it["id"], "cached", dur, flush=True)
        continue
    payload = {
        "model": "mimo-v2.5-tts",
        "messages": [
            {"role": "user", "content": STYLE},
            {"role": "assistant", "content": it["text"]},
        ],
        "audio": {"format": "wav", "voice": "苏打"},
    }
    ok = False
    for attempt in range(4):
        t = time.time()
        try:
            req = urllib.request.Request(
                url,
                data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
                headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"},
            )
            with urllib.request.urlopen(req, timeout=180) as r:
                data = json.loads(r.read())
                msg = data["choices"][0]["message"]
                audio_b64 = msg.get("audio", {}).get("data")
                if not audio_b64:
                    raise RuntimeError("no audio in response: " + str(list(msg.keys())))
                raw = base64.b64decode(audio_b64)
                open(out, "wb").write(raw)
                wav = wave.open(out, "rb")
                dur = round(wav.getnframes() / float(wav.getframerate()), 3)
                rate = wav.getframerate(); ch = wav.getnchannels(); sw = wav.getsampwidth()
                wav.close()
                meta.append({"id": it["id"], "file": it["id"] + ".wav", "text": it["text"], "subtitle": it["subtitle"],
                             "duration": dur, "rate": rate, "channels": ch, "sampwidth": sw, "status": "ok"})
                print(it["id"], "ok", dur, "sec", round(time.time() - t, 1), "bytes", len(raw), flush=True)
                ok = True
                break
        except urllib.error.HTTPError as e:
            body = e.read().decode("utf-8", "replace")[:300]
            print(it["id"], "HTTP", e.code, body, flush=True)
        except Exception as e:
            print(it["id"], "ERR", type(e).__name__, str(e)[:160], flush=True)
        time.sleep(2 + attempt * 3)
    if not ok:
        meta.append({"id": it["id"], "file": it["id"] + ".wav", "text": it["text"], "subtitle": it["subtitle"], "status": "failed"})

json.dump(meta, open(os.path.join(VO, "tts_meta.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=2)
print("DONE", sum(1 for m in meta if m["status"] != "failed"), "/", len(meta), flush=True)