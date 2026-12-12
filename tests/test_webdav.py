#!/usr/bin/env python3
# WebDAV tests of the SD-WIFI firmware: python3 tests/test_webdav.py <ip>
# Creates and then deletes the folders "/test sdwifi" and "/test sdwifi copy" on the card.
import sys, os, socket, time, http.client, threading, urllib.parse, xml.dom.minidom

IP = sys.argv[1]
passed = 0
failed = 0


def result(name, ok, info=""):
    global passed, failed
    if ok:
        passed += 1
    else:
        failed += 1
    print(("OK    " if ok else "FAIL  ") + name + (("  [" + info + "]") if info else ""), flush=True)


def req(method, path, body=None, headers=None, timeout=30):
    c = http.client.HTTPConnection(IP, 80, timeout=timeout)
    c.request(method, urllib.parse.quote(path), body=body, headers=headers or {})
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, data, r


def raw(data_parts, pause=0.0, close_early=False, timeout=30):
    s = socket.create_connection((IP, 80), timeout=timeout)
    for i, p in enumerate(data_parts):
        s.sendall(p)
        if pause and i < len(data_parts) - 1:
            time.sleep(pause)
    if close_early:
        s.close()
        return b""
    out = b""
    try:
        while True:
            d = s.recv(4096)
            if not d:
                break
            out += d
    except socket.timeout:
        pass
    s.close()
    return out


D = "/test sdwifi"
# remove what an earlier run may have left
req("DELETE", D)
req("DELETE", D + " copy")

# 1. listing for a browser
st, data, r = req("GET", "/")
result("GET / = HTML page", st == 200 and b"<table>" in data, "%d, %s" % (st, r.getheader("Content-Type")))

# 2. MKCOL
st, _, _ = req("MKCOL", D)
result("MKCOL folder with a space", st == 201, str(st))
st, _, _ = req("MKCOL", D)
result("MKCOL on an existing folder = 405", st == 405, str(st))

# 3. PUT/GET with an awkward name
content = os.urandom(150000)
name = D + "/a & b + c.bin"
t0 = time.time()
st, _, _ = req("PUT", name, body=content)
dt = time.time() - t0
st2, data, _ = req("GET", name)
result("PUT+GET 150 KB, name with & and +", st == 201 and st2 == 200 and data == content,
      "%d/%d, %.1f s, %.0f KB/s" % (st, st2, dt, 150 / dt))

# 4. slow PUT (2 s pauses) must arrive whole
body = os.urandom(3000)
head = ("PUT %s HTTP/1.1\r\nHost: x\r\nContent-Length: %d\r\n\r\n" %
        (urllib.parse.quote(D + "/slow.bin"), len(body))).encode()
out = raw([head, body[:700], body[700:1900], body[1900:]], pause=2.0)
st2, data, _ = req("GET", D + "/slow.bin")
result("Slow PUT (2 s pauses) arrives whole", out.startswith(b"HTTP/1.1 201") and data == body,
      out.split(b"\r\n")[0].decode(errors="replace") + ", get %d" % st2)

# 5. interrupted PUT: the file must not remain
head = ("PUT %s HTTP/1.1\r\nHost: x\r\nContent-Length: 100000\r\n\r\n" %
        urllib.parse.quote(D + "/broken.bin")).encode()
raw([head, os.urandom(30000)], close_early=True)
time.sleep(1)
st, _, _ = req("GET", D + "/broken.bin")
result("Interrupted PUT leaves no file", st == 404, str(st))

# 6. empty PUT on an existing file empties it
req("PUT", D + "/empty.txt", body=b"hello")
req("PUT", D + "/empty.txt", body=b"")
st, data, _ = req("GET", D + "/empty.txt")
result("Empty PUT empties the file", st == 200 and data == b"", "%d, %d bytes" % (st, len(data)))

# 7. PROPFIND: valid XML, encoded hrefs
st, data, _ = req("PROPFIND", D, headers={"Depth": "1"})
try:
    dom = xml.dom.minidom.parseString(data)
    hrefs = [urllib.parse.unquote(h.firstChild.data) for h in dom.getElementsByTagName("D:href")]
    date = [d.firstChild.data for d in dom.getElementsByTagName("D:getlastmodified")]
    result("PROPFIND valid XML, name with & listed", st == 207 and (D + "/a & b + c.bin") in hrefs,
          "%d, %d entries" % (st, len(hrefs)))
    result("File dates from NTP", any(" 2026 " in d for d in date[1:]), date[1] if len(date) > 1 else "")
except Exception as e:
    result("PROPFIND valid XML", False, str(e))

# 8. COPY a folder
dest = "http://%s%s" % (IP, urllib.parse.quote(D + " copy"))
st, _, _ = req("COPY", D, headers={"Destination": dest})
st2, data, _ = req("GET", D + " copy/a & b + c.bin")
result("COPY a whole folder", st == 201 and data == content, "%d, get %d" % (st, st2))

# 9. COPY into itself refused
st, _, _ = req("COPY", D, headers={"Destination": "http://%s%s" % (IP, urllib.parse.quote(D + "/inside"))})
result("COPY into itself = 403", st == 403, str(st))

# 10. MOVE with spaces and +, Overwrite F
dest = "http://%s%s" % (IP, urllib.parse.quote(D + "/moved + name.bin"))
st, _, _ = req("MOVE", D + "/slow.bin", headers={"Destination": dest})
st2, data, _ = req("GET", D + "/moved + name.bin")
result("MOVE with spaces and +", st == 201 and data == body, "%d, get %d" % (st, st2))
st, _, _ = req("MOVE", D + "/empty.txt", headers={"Destination": dest, "Overwrite": "F"})
result("MOVE onto an existing file with Overwrite F = 412", st == 412, str(st))

# 11. LOCK with a long body (used to write past the buffer)
lock_body = ('<?xml version="1.0"?><D:lockinfo xmlns:D="DAV:"><D:owner><D:href>x</D:href></D:owner>'
              + "<!--" + "a" * 3000 + "--></D:lockinfo>").encode()
st, _, _ = req("LOCK", name, body=lock_body)
st2, _, _ = req("GET", "/")
result("LOCK with a 3 KB body, server alive", st2 == 200, "lock %d, then get %d" % (st, st2))

# 12. silent client: the others must be served within a few seconds
silent = socket.create_connection((IP, 80), timeout=30)
time.sleep(0.3)
t0 = time.time()
st, _, _ = req("GET", "/", timeout=20)
dt = time.time() - t0
silent.close()
result("A silent client does not block the server", st == 200 and dt < 8, "%.1f s" % dt)

# 13. DELETE folders with files
st, _, _ = req("DELETE", D + " copy")
st2, _, _ = req("DELETE", D)
st3, _, _ = req("PROPFIND", D, headers={"Depth": "0"})
result("DELETE folders with files", st == 200 and st2 == 200 and st3 == 404, "%d %d, then %d" % (st, st2, st3))

print("\n%d passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
