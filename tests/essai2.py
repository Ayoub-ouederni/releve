# essai 2 : poser le relais, prouver, essayer les portes, repartir ; rien n'est mis en pause
import json, os, sys, time
def tell(): 
    fd = os.open("/dev/virtax-carry", os.O_RDWR); return fd
def do(fd, c):
    t = time.time()
    try: os.write(fd, c.encode()); r = "ok"
    except OSError as e: r = f"ECHEC {e.errno} {e.strerror}"
    d = time.time() - t
    s = json.loads(os.pread(fd, 8192, 0)); print(f"{c}: {r} en {d*1000:.1f} ms", s["trouble"], flush=True); return s
os.system("insmod /home/ayoub.guest/releve/carry/virtax_carry.ko"); time.sleep(0.2)
fd = tell(); t0 = time.time()
dev = os.open("/dev/virtax-control", os.O_RDWR)
s = do(fd, f"adopt {dev}"); os.close(dev)
print(json.dumps(s))
if s["state"] == "before":
    s = do(fd, f"try-gates {sys.argv[1] if len(sys.argv) > 1 else 200}"); print(json.dumps(s["gates"]))
    s = do(fd, "leave"); print(json.dumps(s["proof_front"]))
os.close(fd); os.system("rmmod virtax_carry; lsmod | grep virtax")
print("T", t0, time.time())
