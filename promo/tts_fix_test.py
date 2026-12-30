import json, base64, os, time, urllib.request, urllib.error, wave

ROOT = r"E:\wjzos\promo"
OUT = os.path.join(ROOT, "vo_fix")
os.makedirs(OUT, exist_ok=True)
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
    "遇到大写英文字母时，要一个字母一个字母清楚地读出来，字母之间留一点停顿，不要连读成一个词。"
)

items = {
    "t_w": "W",
    "t_j": "J",
    "t_z": "Z",
    "t_o": "O",
    "t_s": "S",
    "t_w_cn": "达不溜",
    "t_j_cn": "杰",
    "t_z_cn": "贼",
    "t_o_cn": "欧",
    "t_s_cn": "艾斯",
    "t_phrase1": "它叫 W、J、Z、O、S。不是主题，也不是套壳。",
    "t_phrase2": "它叫 W J Z O S。不是主题，也不是套壳。",
    "t_phrase3": "它叫达不溜、杰、贼、欧、艾斯。不是主题，也不是套壳。",
    "t_open": "先说明一下：这个项目全是由 AI 写的，我自己没有出任何一份力。",
    "t_search1": "搜 W、J、Z、O、S，或者点简介里的链接。",
    "t_search2": "搜达不溜、杰、贼、欧、艾斯，或者点简介里的链接。",
}

meta = []
for tid, text in items.items():
    out = os.path.join(OUT, tid + ".wav")
    payload = {
        "model": "mimo-v2.5-tts",
        "messages": [
            {"role": "user", "content": STYLE},
            {"role": "assistant", "content": text},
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
                meta.append({"id": tid, "text": text, "duration": dur, "rate": rate, "channels": ch, "sampwidth": sw, "status": "ok"})
                print(tid, "ok", dur, "sec", round(time.time() - t, 1), "bytes", len(raw), flush=True)
                ok = True
                break
        except urllib.error.HTTPError as e:
            body = e.read().decode("utf-8", "replace")[:200]
            print(tid, "HTTP", e.code, body, flush=True)
        except Exception as e:
            print(tid, "ERR", type(e).__name__, str(e)[:160], flush=True)
        time.sleep(2 + attempt * 3)
    if not ok:
        meta.append({"id": tid, "text": text, "status": "failed"})

json.dump(meta, open(os.path.join(OUT, "test_meta.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=2)
print("DONE", sum(1 for m in meta if m["status"] == "ok"), "/", len(meta), flush=True)