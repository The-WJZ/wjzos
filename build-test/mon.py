import socket, sys, time

port = int(sys.argv[1]); cmds = sys.argv[2:]
s = socket.create_connection(("127.0.0.1", port), timeout=5)
s.settimeout(2)
time.sleep(0.5)
s.recv(65536)
for c in cmds:
    s.sendall((c + "\n").encode())
    time.sleep(0.8)
    data = b""
    try:
        while True:
            d = s.recv(65536)
            if not d:
                break
            data += d
            if b"(qemu)" in d:
                break
    except socket.timeout:
        pass
    print("=== %s ===" % c)
    print(data.decode("utf-8", "replace"))
s.close()
