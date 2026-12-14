import socket
import time


def get():
    with socket.create_connection(("192.168.56.101", 9000), timeout=3) as s:
        data = b""
        while True:
            c = s.recv(2048)
            if not c:
                break
            data += c
    return dict(l.split("=", 1) for l in data.decode().splitlines() if "=" in l)


while True:
    try:
        d = get()
        print(time.strftime("%H:%M:%S"), d.get("state"), "cause=" + d.get("cause", "?"),
              "speed=" + d.get("speed_kph", "?"), "ceiling=" + d.get("speed_ceiling_kph", "?"),
              "temp=" + str(int(d.get("temp_dc", "0")) / 10), "alarm=" + d.get("alarm", "?"))
    except Exception as e:
        print("error:", e)
    time.sleep(1)
