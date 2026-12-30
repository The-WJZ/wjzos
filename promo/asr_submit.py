import subprocess, json, sys, time, os
files = sys.argv[1:]
out = {}
for f in files:
    p = subprocess.run(["mediakit-cli","video","asr-subtitles","--audio-url",f,"--language","cmn-Hans-CN","--enable-confidence=true"],capture_output=True,text=True,encoding="utf-8",errors="replace")
    try:
        j = json.loads(p.stdout[p.stdout.find("{"):])
    except Exception:
        print(f, "SUBMIT_RAW", p.stdout[:300], p.stderr[:200]); continue
    tid = j.get("task_id")
    if not tid:
        print(f, "NO_TID", p.stdout[:300]); continue
    print(f, "tid", tid, flush=True)
    out[f] = tid
json.dump(out, open(r"E:\wjzos\promo\vo_fix\asr_tids.json","w"), ensure_ascii=False, indent=2)
