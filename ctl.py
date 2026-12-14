import socket
import sys

PORTS = {"status": 9000, "sensor": 9001, "car": 9002}
target = sys.argv[1]
cmd = sys.argv[2] if len(sys.argv) > 2 else "status"

with socket.create_connection(("192.168.56.101", PORTS[target]), timeout=3) as s:
    if target != "status":
        s.sendall((cmd + "\n").encode())
    try:
        text = s.recv(2000).decode().strip()
        print(text if text else "(connection closed)")
    except ConnectionResetError:
        print("(connection reset: the process probably died)")
