#!/usr/bin/env python3
"""
Automated tests for the store server. Start the server first, then:
    python3 test_clients.py [host] [port]

Every run creates its own fresh product, so you can run it again and again.
"""
import random, re, socket, sys, threading

HOST = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8080
N = 40                                   # simultaneous customers

passed = failed = 0


def check(label, condition):
    global passed, failed
    if condition:
        passed += 1; print(f"  PASS  {label}")
    else:
        failed += 1; print(f"  FAIL  {label}")


class Client:
    """One TCP connection to the store. A reply ends with a line 'END'."""
    def __init__(self):
        self.sock = socket.create_connection((HOST, PORT))
        self.f = self.sock.makefile("r")
        self.read()                                  # welcome message

    def read(self):
        lines = []
        while True:
            line = self.f.readline()
            if not line:
                raise ConnectionError("server closed connection")
            line = line.rstrip("\n")
            if line == "END":
                return lines
            lines.append(line)

    def cmd(self, text):
        self.sock.sendall((text + "\n").encode())
        return self.read()

    def close(self):
        try: self.cmd("QUIT")
        except Exception: pass
        self.sock.close()


def admin():
    a = Client()
    a.cmd("LOGIN admin admin123")
    return a


def stock_of(adm, pid):
    for line in adm.cmd("LIST"):
        m = re.match(r"\s*\[(\d+)\].*stock=(\d+)", line)
        if m and int(m.group(1)) == pid:
            return int(m.group(2))
    return None


print("== 1. Admin login ==")
c = Client()
check("customer is refused admin commands", c.cmd("ADD x 1 1")[0].startswith("ERR admin only"))
check("wrong password is rejected", c.cmd("LOGIN admin wrong")[0].startswith("ERR"))
check("correct password is accepted", c.cmd("LOGIN admin admin123")[0].startswith("OK"))
c.close()

print("== 2. Admin: add / update / remove / search ==")
adm = admin()
item = f"gadget{random.randint(1000, 9999)}"
reply = adm.cmd(f"ADD {item} 100 10")
check("admin can add a product", reply[0].startswith("OK"))
pid = int(re.search(r"id=(\d+)", reply[0]).group(1))
cust = Client()
check("customer can SEARCH the new product", any(item in l for l in cust.cmd(f"SEARCH {item[:6].upper()}")))
check("SEARCH of unknown word finds nothing", cust.cmd("SEARCH zzzzqqq")[0].startswith("OK 0"))
check("admin can UPDATE price and stock", adm.cmd(f"UPDATE {pid} 100 10")[0].startswith("OK"))
tmp = adm.cmd("ADD tempthing 5 5")[0]
tmp_id = int(re.search(r"id=(\d+)", tmp).group(1))
check("admin can REMOVE a product", adm.cmd(f"REMOVE {tmp_id}")[0].startswith("OK"))
check("removed product is gone from SEARCH", cust.cmd("SEARCH tempthing")[0].startswith("OK 0"))
cust.close()

print(f"== 3. {N} customers buy the last-10 item AT THE SAME TIME ==")
barrier = threading.Barrier(N)           # everyone waits until all are connected
results = []
lock = threading.Lock()


def customer(i):
    c = Client()
    c.cmd(f"NAME buyer{i}")
    c.cmd(f"CART ADD {pid} 1")
    barrier.wait()                       # all fire CHECKOUT together
    r = c.cmd("CHECKOUT")[0]
    with lock:
        results.append(r)
    c.close()


threads = [threading.Thread(target=customer, args=(i,)) for i in range(N)]
for t in threads: t.start()
for t in threads: t.join()
ok = sum(r.startswith("OK") for r in results)
check(f"all {N} clients got a reply", len(results) == N)
check(f"exactly 10 purchases succeeded (got {ok}), no overselling", ok == 10)
check("stock is now 0", stock_of(adm, pid) == 0)

print("== 4. Order details visible to admin ==")
lines = adm.cmd("ORDERS")
check("ORDERS lists exactly 10 lines for this item", sum(item in l for l in lines) == 10)
check("ORDERS <customer> filters by person", len(adm.cmd("ORDERS buyer1")) >= 1)

print("== 5. Cart with MULTIPLE products, all-or-nothing ==")
a = adm.cmd(f"ADD multi_a{random.randint(1000,9999)} 10 5")[0]
b = adm.cmd(f"ADD multi_b{random.randint(1000,9999)} 20 5")[0]
ida, idb = (int(re.search(r"id=(\d+)", x).group(1)) for x in (a, b))
c = Client(); c.cmd("NAME multi_shopper")
c.cmd(f"CART ADD {ida} 2"); c.cmd(f"CART ADD {idb} 99")           # 99 > stock 5
check("checkout fails when one product lacks stock", c.cmd("CHECKOUT")[0].startswith("ERR"))
check("nothing was deducted from the other product", stock_of(adm, ida) == 5)
c.cmd("CART CLEAR"); c.cmd(f"CART ADD {ida} 2"); c.cmd(f"CART ADD {idb} 3")
check("checkout of 2 different products works", c.cmd("CHECKOUT")[0].startswith("OK order"))
check("both stocks reduced correctly", stock_of(adm, ida) == 3 and stock_of(adm, idb) == 2)
c.close()

print(f"== 6. Mixed load: {N} clients x 30 commands + admin editing at the same time ==")
errors = []


def busy(i):
    try:
        c = Client()
        for _ in range(30):
            r = c.cmd(random.choice(["LIST", "SEARCH gadget", "SEARCH mouse", "CART SHOW"]))
            if not r or not r[0].startswith("OK"):
                errors.append(r)
        c.close()
    except Exception as e:
        errors.append(str(e))


def busy_admin():
    a = admin()
    for k in range(30):
        a.cmd(f"ADD load{k} 1 1")
    a.close()


threads = [threading.Thread(target=busy, args=(i,)) for i in range(N)] + [threading.Thread(target=busy_admin)]
for t in threads: t.start()
for t in threads: t.join()
check("every command got a valid reply, no crashes", not errors)
check("server still alive and counts clients", adm.cmd("CLIENTS")[0].startswith("OK"))

adm.close()
print(f"\nResult: {passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
