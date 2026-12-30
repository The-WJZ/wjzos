import subprocess, json, os, sys
files = [r"E:\wjzos\promo\vo_fix\L_%s_en.wav" % c for c in "WJZOS"] + [r"E:\wjzos\promo\vo_fix\L_%s_cn.wav" % c for c in "WJZOS"] + [r"E:\wjzos\promo\vo_fix\test_v02_letters.wav"]
for f in files:
    p = subprocess.run(["mediakit-cli","video","asr-subtitles","--audio-url",f,"--language","eng-US","--enable-confidence=true"],capture_output=True,text=True,encoding="utf-8",errors="replace")
    j = json.loads(p.stdout[p.stdout.find("{"):])
    tid = j.get("task_id")
    print(os.path.basename(f), tid, flush=True)
    for attempt in range(8):
        q = subprocess.run(["mediakit-cli","shared","query-task","--task-id",tid,"--poll-complete=true"],capture_output=True,text=True,encoding="utf-8",errors="replace")
        jj = json.loads(q.stdout[q.stdout.find("{"):])
        if jj.get("status") == "completed":
            print("   =>", " | ".join("%s [%.2f]" % (s.get("subtitle_text",""), s.get("confidence",0)) for s in jj.get("subtitles",[])), flush=True)
            break
