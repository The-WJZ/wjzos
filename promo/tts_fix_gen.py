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
)

# id -> (text, style_note)
items = {
    # isolated English letter names (for test)
    "L_W_en": ("W", ""),
    "L_J_en": ("J", ""),
    "L_Z_en": ("Z", ""),
    "L_O_en": ("O", ""),
    "L_S_en": ("S", ""),
    # isolated Chinese-habit letter names (for splicing)
    "L_W_cn": ("达不溜", ""),
    "L_J_cn": ("杰", ""),
    "L_Z_cn": ("贼", ""),
    "L_O_cn": ("欧", ""),
    "L_S_cn": ("艾斯", ""),
    # test full phrases
    "test_v02_cn": ("它叫达不溜、杰、贼、欧、艾斯。不是主题，也不是套壳。是从微内核、驱动，到桌面，一行一行写出来的。", ""),
    "test_v02_letters": ("它叫 W、J、Z、O、S。不是主题，也不是套壳。是从微内核、驱动，到桌面，一行一行写出来的。", "遇到大写英文字母时，要一个字母一个字母清楚地读出来，字母之间留一点停顿，不要连读成一个词。"),
    "test_v12_cn": ("二零二七年一月一号，零点，B 站。搜达不溜、杰、贼、欧、艾斯，或者点简介里的链接。", ""),
    # segments for splicing
    "v02_pre": ("它叫，", ""),
    "v02_suf": ("不是主题，也不是套壳。是从微内核、驱动，到桌面，一行一行写出来的。", ""),
    "v12_pre": ("二零二七年一月一号，零点，B 站。搜，", ""),
    "v12_suf": ("或者点简介里的链接。", ""),
    # new opening declaration (exact required sentence)
    "v00_raw": ("先说明一下：这个项目全是由 AI 写的，我自己没有出任何一份力。", ""),
    # new dev machine + sponsor line
    "v14_raw": (
        "顺便给你看看我现在的开发机：一台三星 R428，奔腾 T4400，4GB 内存，英伟达 GeForce 310M，系统是 Windows 11 64 位。"
        "这个项目就是在它上面一点点做出来的。"
        "如果你愿意赞助一台开发机，或者通过爱发电支持我，真的能让我继续做下去——不赞助的话，这个项目真的很难坚持了。",
        "",
    ),
}

meta = []
for tid, (text, extra_style) in items.items():
    out = os.path.join(OUT, tid + ".wav")
    if os.path.exists(out) and os.path.getsize(out) > 4000:
        with wave.open(out, "rb") as w:
            dur = round(w.getnframes() / float(w.getframerate()), 3)
        meta.append({"id": tid, "text": text, "duration": dur, "status": "cached"})
        print(tid, "cached", dur, flush=True)
        continue
    payload = {
        "model": "mimo-v2.5-tts",
        "messages": [
            {"role": "user", "content": STYLE + extra_style},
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

json.dump(meta, open(os.path.join(OUT, "gen_meta.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=2)
print("DONE", sum(1 for m in meta if m["status"] != "failed"), "/", len(meta), flush=True)