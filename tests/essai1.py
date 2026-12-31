# essai 1 : l'ancien cede son nom, l'officiel 0.1.28 se charge sous le vrai nom, puis on defait tout
import json, os, sys, time, subprocess, threading
exec(open(os.path.dirname(os.path.abspath(__file__)) + "/essai2.py").read().split("os.system(\"insmod")[0])
sh = lambda c: print(subprocess.run(c, shell=True, capture_output=True, text=True, errors="replace").stdout.strip(), flush=True)
NEW = f"/home/ayoub.guest/mods/{sys.argv[1]}/virtax_host.ko"
sh("cat /sys/module/virtax_host/version; ls -la /dev/virtax*; grep virtax /proc/modules")
os.system("insmod /home/ayoub.guest/releve/carry/virtax_carry.ko"); time.sleep(0.2)
fd = tell(); t0 = time.time()
# un guetteur : /dev/virtax-control et /sys/module/virtax_host manquent-ils un instant ?
stop = False; missing = {"/dev/virtax-control": 0, "/sys/module/virtax_host/parameters/abi": 0}; spans = {k: 0 for k in missing}
def watch(p):
    gone = None
    while not stop:
        ok = os.path.exists(p); now = time.monotonic()
        if not ok and gone is None: gone = now; missing[p] += 1
        if ok and gone is not None: spans[p] = max(spans[p], now - gone); gone = None
ts = [threading.Thread(target=watch, args=(p,)) for p in missing]; [t.start() for t in ts]
dev = os.open("/dev/virtax-control", os.O_RDWR); s = do(fd, f"adopt {dev}"); os.close(dev)
s = do(fd, "rename")
t = time.time(); r = subprocess.run(["insmod", NEW], capture_output=True, text=True); print("insmod", r.returncode, r.stderr.strip(), f"{(time.time()-t)*1000:.1f} ms")
s = json.loads(os.pread(fd, 8192, 0)); print("next", s["next"])
sh("cat /sys/module/virtax_host/version /sys/module/virtax_host_old/version; ls -la /dev/virtax*; grep virtax /proc/modules")
time.sleep(1)
if r.returncode == 0: sh("rmmod virtax_host 2>&1; echo rmmod du nouveau $?")
s = do(fd, "unrename"); s = do(fd, "leave")
stop = True; [t.join() for t in ts]; print("absences", {k: (missing[k], f"{spans[k]*1000:.2f} ms") for k in missing})
os.close(fd); os.system("rmmod virtax_carry")
sh("cat /sys/module/virtax_host/version; ls -la /dev/virtax*; grep virtax /proc/modules")
print("T", t0, time.time())
