import wave, numpy as np, os
for fn in ["test_v02_cn.wav","test_v12_cn.wav","test_v02_letters.wav","v12_pre.wav","v02_pre.wav","L_W_cn.wav","L_J_cn.wav","L_Z_cn.wav","L_O_cn.wav","L_S_cn.wav"]:
    p=os.path.join(r"E:\wjzos\promo\vo_fix",fn)
    w=wave.open(p); sr=w.getframerate(); n=w.getnframes(); x=np.frombuffer(w.readframes(n),dtype="<i2").astype(np.float32)/32768; w.close()
    win=int(sr*0.02); env=np.convolve(np.abs(x),np.ones(win)/win,"same")
    act=env>0.015
    # segments
    segs=[]; s=None
    for i,v in enumerate(act):
        if v and s is None: s=i
        if not v and s is not None:
            if (i-s)/sr>0.08: segs.append((round(s/sr,2),round(i/sr,2)))
            s=None
    if s is not None: segs.append((round(s/sr,2),round(n/sr,2)))
    print(fn, "dur=%.2f"%(n/sr), "segs=", segs[:16])
