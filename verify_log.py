import sys

INIT = 1469598103934665603
PRIME = 1099511628211
MASK = (1 << 64) - 1

def fnv(h, s):
    for b in s.encode():
        h ^= b
        h = (h * PRIME) & MASK
    return h

def main(path):
    chain = INIT
    n = 0
    with open(path, encoding="utf-8") as f:
        for i, raw in enumerate(f, 1):
            raw = raw.rstrip("\n")
            if not raw:
                continue
            line, _, given = raw.rpartition("|")
            body = line.split("|", 1)[1] if "|" in line else line
            if body == "guardian started":
                chain = INIT
            chain = fnv(chain, line)
            if f"{chain:016x}" != given:
                print(f"TAMPERED or corrupt at line {i}: {raw}")
                sys.exit(1)
            n += 1
    print(f"OK: {n} events, chain intact")

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "guardian_events.log")