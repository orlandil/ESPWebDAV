#!/usr/bin/env python3
# Tests of the SD-WIFI web page in a real browser (needs: pip install playwright;
# playwright install chromium-headless-shell):
#   python3 tests/test_page.py <ip> <firmware.bin>
# Creates and deletes the folder "/test page"; the last step updates the firmware
# with <firmware.bin> through the page (the SD-WIFI restarts).
# With a browser in Italian the page shows Italian texts: the test forces English.
import sys, os, time, urllib.parse, http.client
from playwright.sync_api import sync_playwright

IP, FW = sys.argv[1], sys.argv[2]
D = "/test page"
TMP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "test_files")
os.makedirs(TMP, exist_ok=True)
passed = failed = 0


def result(name, ok, info=""):
    global passed, failed
    passed += ok
    failed += not ok
    print(("OK    " if ok else "FAIL  ") + name + (("  [" + str(info) + "]") if info != "" else ""), flush=True)


def req(method, path, body=None):
    c = http.client.HTTPConnection(IP, 80, timeout=60)
    c.request(method, urllib.parse.quote(path), body=body)
    r = c.getresponse()
    d = r.read()
    c.close()
    return r.status, d


def test_file(name, data):
    p = os.path.join(TMP, name)
    with open(p, "wb") as f:
        f.write(data)
    return p


req("DELETE", D)
req("MKCOL", D)
a = os.urandom(200000)
b = os.urandom(1234)
pa = test_file("model & test.gcode", a)
pb = test_file("second file.gcode", b)
fake = test_file("fake.bin", b"\xE9" + os.urandom(5000))
notfw = test_file("text.bin", b"hello" * 100)

with sync_playwright() as p:
    br = p.chromium.launch()
    pg = br.new_page(locale="en-US")
    errors = []
    pg.on("pageerror", lambda e: errors.append(str(e)))
    dialogs = []
    pg.on("dialog", lambda d: (dialogs.append(d.message), d.accept()))

    url = "http://%s%s/" % (IP, urllib.parse.quote(D))
    pg.goto(url)
    try:
        pg.wait_for_function("document.getElementById('sp').textContent.startsWith('Free space')", timeout=60000)
        result("Free space shown", True, pg.inner_text("#sp"))
    except Exception:
        result("Free space shown", False, pg.inner_text("#sp"))

    # upload two files with the button
    t0 = time.time()
    with pg.expect_navigation(timeout=120000):
        pg.set_input_files("#fi", [pa, pb])
    st, d = req("GET", D + "/model & test.gcode")
    st2, d2 = req("GET", D + "/secondo file.gcode")
    result("Upload two files with the button", d == a and d2 == b, "%.1f s" % (time.time() - t0))
    result("Rows in the page", pg.locator("button[data-n]").count() == 2, pg.locator("button[data-n]").count())

    # replacing: asks first
    dialogs.clear()
    with pg.expect_navigation(timeout=120000):
        pg.set_input_files("#fi", [pb])
    result("Replacing asks for confirmation", any("replace it" in m for m in dialogs), dialogs)

    # drag and drop
    c = os.urandom(3000)
    with pg.expect_navigation(timeout=120000):
        pg.evaluate("""(arr) => { const dt = new DataTransfer();
            dt.items.add(new File([new Uint8Array(arr)], 'dropped.gcode'));
            document.dispatchEvent(new DragEvent('drop', {dataTransfer: dt, bubbles: true, cancelable: true})); }""", list(c))
    st, d = req("GET", D + "/dropped.gcode")
    result("Upload by drag and drop", d == c, st)

    # delete a file with its button
    dialogs.clear()
    with pg.expect_navigation(timeout=60000):
        pg.click('button[data-n="second file.gcode"]')
    st, _ = req("GET", D + "/secondo file.gcode")
    result("Delete a file", st == 404 and any("Delete" in m for m in dialogs), st)

    # delete a folder with files from the page above
    req("MKCOL", D + "/sub")
    req("PUT", D + "/sub/x.gcode", b"x" * 100)
    pg.goto(url)
    with pg.expect_navigation(timeout=60000):
        pg.click('button[data-n="sub"]')
    st, _ = req("PROPFIND", D + "/sub")
    result("Delete a folder with files", st == 404, st)

    # update: wrong files refused
    pg.goto("http://%s/" % IP)
    pg.click("summary")
    for name, f, expected in (("no marker", fake, "marker missing"), ("not a firmware", notfw, "Not an ESP8266 firmware")):
        pg.set_input_files("#fw", f)
        pg.wait_for_function("document.getElementById('fm').textContent.startsWith('Not updated')", timeout=60000)
        t = pg.inner_text("#fm")
        result("Update refused: " + name, expected in t, t)
    st, _ = req("GET", "/")
    result("SD-WIFI alive after the refusals", st == 200, st)

    # real update
    t0 = time.time()
    pg.set_input_files("#fw", FW)
    pg.wait_for_function("document.getElementById('fm').textContent.startsWith('Updated') || document.getElementById('fm').textContent.startsWith('Not')", timeout=180000)
    t = pg.inner_text("#fm")
    result("Update accepted", t.startswith("Updated"), "%s (%.0f s)" % (t, time.time() - t0))
    br.close()

# back after the restart (20 s bus wait + WiFi)
t0 = time.time()
back = False
while time.time() - t0 < 120:
    try:
        st, _ = req("GET", "/")
        if st == 200:
            back = True
            break
    except Exception:
        pass
    time.sleep(3)
result("Reachable again after the restart", back, "%.0f s" % (time.time() - t0))
req("DELETE", D)
result("No JavaScript errors", not errors, errors)
print("\n%d passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
