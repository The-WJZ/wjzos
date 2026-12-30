import subprocess, json
tids = json.load(open(r"E:\wjzos\promo\vo_fix\asr_tids.json", encoding="utf-8"))
for f, tid in tids.items():
    for attempt in range(6):
        p = subprocess.run(["mediakit-cli","shared","query-task","--task-id",tid,"--poll-complete=true"],capture_output=True,text=True,encoding="utf-8",errors="replace")
        try:
            j = json.loads(p.stdout[p.stdout.find("{"):])
        except Exception:
            print(f, "RAW", p.stdout[:200]); break
        if j.get("status") == "completed":
            subs = j.get("subtitles", [])
            txt = " | ".join((s.get("subtitle_text","") + " [%.2f]" % s.get("confidence",0)) for s in subs)
            print("==", f.split("\\")[-1], "dur", j.get("duration"), "=>", txt, flush=True)
            break
        else:
            print(f, "status", j.get("status"), flush=True)
