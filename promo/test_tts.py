import json, base64, os, sys, time, urllib.request, urllib.error
lines = [x.strip() for x in open(r"E:\api key.txt", encoding="utf-8-sig").read().splitlines() if x.strip()]
base = lines[0].rstrip("/"); key = lines[1]
url = base + "/chat/completions"
payload = {
  "model": "mimo-v2.5-tts",
  "messages": [
    {"role": "user", "content": "像一个做了很久独立项目的开发者，终于把东西跑起来的兴奋劲儿，跟朋友聊天。语气自然、口语化，别像播音主持，语速稍快，句子之间留一点呼吸停顿。"},
    {"role": "assistant", "content": "二零二七年第一分钟，先给你看个东西。"}
  ],
  "audio": {"format": "wav", "voice": "苏打"}
}
req = urllib.request.Request(url, data=json.dumps(payload, ensure_ascii=False).encode("utf-8"), headers={"Authorization":"Bearer "+key,"Content-Type":"application/json"})
t=time.time()
try:
    with urllib.request.urlopen(req, timeout=180) as r:
        raw = r.read()
        print("status", r.status, "bytes", len(raw), "sec", round(time.time()-t,1))
        data = json.loads(raw)
        msg = data["choices"][0]["message"]
        audio_b64 = msg.get("audio",{}).get("data")
        print("has_audio", bool(audio_b64), "keys", list(msg.keys()))
        if audio_b64:
            out = r"E:\wjzos\promo\vo\test_suda.wav"
            open(out,"wb").write(base64.b64decode(audio_b64))
            print("saved", out, os.path.getsize(out))
except urllib.error.HTTPError as e:
    print("HTTPError", e.code, e.read().decode("utf-8","replace")[:1000])
except Exception as e:
    print("ERR", type(e).__name__, str(e)[:500])
