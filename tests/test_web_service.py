"""Exercise the compiled native HTTP implementation on PC loopback only."""
import http.client
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

root = Path(__file__).resolve().parents[1]
output = root / "output"
output.mkdir(exist_ok=True)
authority = "192.168.42.7:9111"
origin = "http://" + authority

with tempfile.TemporaryDirectory(prefix="web-native-", dir=output) as folder:
    fixture = Path(folder)
    executable = fixture / "fixture"
    sha = fixture / "sha.o"
    vendor = root / "vendor/trofy-reader"
    subprocess.run(["cc", "-c", str(vendor/"sha256.c"), "-o", str(sha)], check=True)
    subprocess.run([
        "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-pthread", "-DTROFY_WEB_HELPER=1",
        "-I", str(vendor), str(root/"native/web_service.cpp"), str(root/"tests/web_service_fixture.cpp"),
        str(sha), "-Wl,--wrap=bind,--wrap=connect,--wrap=getifaddrs,--wrap=freeifaddrs", "-o", str(executable),
    ], check=True)
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        port = reserved.getsockname()[1]

    def preferences(pin="123456", enabled=True, ticket="", hidden=()):
        temporary = fixture/"prefs.tmp"
        temporary.write_text(json.dumps({"web": {"pin": pin, "enabled": enabled, "ticket": ticket,
                                                "expires": int(time.time()*1000)+90000}, "hiddenGames": hidden}))
        temporary.replace(fixture/"prefs.json")

    (fixture/"index.json").write_text(json.dumps({
        "games": [{"id": "PPSA12345", "title": "Synthetic Game", "minutes": 90, "timeKnown": True,
                   "earned": 1, "total": 2, "trophiesKnown": True},
                  {"id": "CUSA12345", "title": "Hidden Game"}],
        "trophies": [{"id": "PPSA12345-0001", "gameId": "PPSA12345", "tier": "gold", "title": "Fixture",
                      "description": "Local test", "earned": True}],
        "memories": [{"id": "video/NPXS40087/PPSA12345/123/synthetic.mp4", "gameId": "PPSA12345",
                      "title": "Fixture clip", "trophyIds": ["PPSA12345-0001"]},
                     {"id": "photo/NPXS40087/PPSA12345/123/synthetic.jxr", "gameId": "PPSA12345",
                      "title": "Fixture photo"}],
        "diagnostics": ["THIS_MUST_NOT_REACH_THE_BROWSER"],
    }))
    (fixture/"clip").write_bytes(bytes(range(100)))
    (fixture/"photo").write_bytes(b"JXR")
    # Above the thumbnail resizing threshold, with a stub that cannot resize it.
    original_cover = b"\x89PNG\r\n\x1a\n" + bytes(270 * 1024)
    (fixture/"cover").write_bytes(original_cover)
    preferences(hidden=["CUSA12345"])
    (fixture/"network").write_text("offline")
    control, child = socket.socketpair()
    control.settimeout(3)
    process = subprocess.Popen([executable, fixture, str(port)], stdin=child, stdout=subprocess.PIPE, text=True)

    def request(path, method="GET", body=None, **headers):
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
        try:
            conn.request(method, path, json.dumps(body) if body is not None else None,
                         {"Host": authority, **headers})
            reply = conn.getresponse()
            return reply.status, dict(reply.getheaders()), reply.read()
        finally:
            conn.close()

    def pair(**data):
        return request("/api/pair", "POST", data, Origin=origin, **{"Content-Type": "application/json"})

    try:
        assert process.stdout.readline().strip() == "WEB:NO_LAN"
        (fixture/"network").write_text("online")
        for _ in range(40):
            try:
                if request("/")[0] == 200:
                    break
            except (ConnectionRefusedError, ConnectionResetError, http.client.RemoteDisconnected):
                pass
            time.sleep(0.1)
        else:
            raise AssertionError("Resident service did not recover after starting offline")
        assert request("/api/catalog")[0] == 401
        assert request("/api/cover/PPSA12345")[0] == 401
        assert request("/api/original/" + "0"*32)[0] == 401
        assert pair(pin="000000")[0] == 401
        state, headers, _ = pair(pin="123456")
        assert state == 204
        assert "SameSite=Lax" in headers["Set-Cookie"] and "HttpOnly" in headers["Set-Cookie"]
        cookie = headers["Set-Cookie"].split(";", 1)[0]
        (fixture/"prefs.json").write_text("INCOMPLETE-PREFERENCES")
        assert request("/api/catalog", Cookie=cookie)[0] == 503
        (fixture/"prefs.json").write_text("{}")
        assert request("/api/catalog", Cookie=cookie)[0] == 503
        preferences(hidden=["CUSA12345"])
        assert request("/api/catalog", Cookie=cookie)[0] == 200
        (fixture/"profile").write_text("unavailable")
        assert request("/api/catalog", Cookie=cookie)[0] == 503
        assert process.poll() is None
        (fixture/"profile").write_text("normal")
        status, catalog_headers, payload = request("/api/catalog", Cookie=cookie)
        assert status == 200 and b"NPXS40087" not in payload and b"THIS_MUST_NOT_REACH" not in payload
        data = json.loads(payload)
        assert [game["id"] for game in data["games"]] == ["PPSA12345"]
        status, renewed, empty = request("/api/catalog", Cookie="not_trofy_web="+"0"*64+"; "+cookie,
                                         **{"If-None-Match": catalog_headers["ETag"]})
        assert status == 304 and not empty
        assert renewed["Set-Cookie"].startswith(cookie+";") and "Max-Age=7200" in renewed["Set-Cookie"]
        assert request("/api/catalog", **{"If-None-Match": catalog_headers["ETag"]})[0] == 401
        (fixture/"slow-images").write_text("yes")
        with ThreadPoolExecutor(max_workers=1) as executor:
            cover = executor.submit(request, "/api/cover/PPSA12345", Cookie=cookie)
            for _ in range(100):
                if (fixture/"cover-started").exists():
                    break
                time.sleep(0.01)
            else:
                raise AssertionError("Image worker did not start")
            # A blocked image decoder must leave catalog/session requests responsive.
            try:
                start = time.monotonic()
                assert request("/api/catalog", Cookie=cookie)[0] == 200
                assert time.monotonic()-start < 1
            finally:
                (fixture/"release-images").write_text("yes")
            status, image_headers, image = cover.result(timeout=4)
        assert status == 200 and image == original_cover and image_headers["Content-Type"] == "image/png"
        # Cached encoded images do not read the source again, and still require auth.
        (fixture/"cover").write_bytes(b"CHANGED-SOURCE")
        assert request("/api/cover/PPSA12345", Cookie=cookie)[2] == image
        assert request("/api/cover/PPSA12345?image_retry=1", Cookie=cookie)[2] == image
        assert request("/api/cover/PPSA12345?image_retry=1")[0] == 401
        status, _, image = request("/api/cover/PPSA12345", Cookie=cookie,
                                   **{"If-None-Match": image_headers["ETag"]})
        assert status == 304 and not image
        assert request("/api/cover/PPSA12345", **{"If-None-Match": image_headers["ETag"]})[0] == 401
        media = data["captures"][0]
        assert request("/api/game-media/PPSA12345")[0] == 401
        assert request("/api/game-media/CUSA12345", Cookie=cookie)[0] == 404
        assert request("/api/game-media/PPSA12345?after=..", Cookie=cookie)[0] == 400
        assert request("/api/game-media/PPSA12345?after=%2e%2e", Cookie=cookie)[0] == 400
        page_code, _, page_body = request("/api/game-media/PPSA12345", Cookie=cookie)
        page = json.loads(page_body)
        assert page_code == 200 and len(page["captures"]) == 1
        demand = page["captures"][0]
        assert demand["id"] not in {item["id"] for item in data["captures"]}
        assert b"NPXS40087" not in page_body
        assert request(demand["source"], Cookie=cookie, Range="bytes=10-20")[0] == 206
        page_end = request("/api/game-media/PPSA12345?after=" + page["next"], Cookie=cookie)
        assert page_end[0] == 200 and json.loads(page_end[2]) == {"captures": [], "next": ""}
        page_encoded = request("/api/game-media/PPSA12345?after=" + page["next"].replace("/", "%2F"), Cookie=cookie)
        assert page_encoded[0] == 200 and json.loads(page_encoded[2]) == {"captures": [], "next": ""}
        assert media["trophyIds"] == ["PPSA12345-0001"]
        code, headers, body = request(media["source"], Cookie=cookie, Range="bytes=10-20")
        assert code == 206 and headers["Content-Range"] == "bytes 10-20/100" and body == bytes(range(10, 21))
        assert request(media["downloadSource"], Cookie=cookie)[1]["Content-Disposition"].startswith("attachment;")
        grant_path = "/api/download-ticket/" + media["id"]
        assert request(grant_path, "POST", Cookie=cookie)[0] == 403
        assert request(grant_path, "POST", Origin=origin)[0] == 401
        grant_status, _, grant_body = request(grant_path, "POST", Origin=origin, Cookie=cookie)
        assert grant_status == 200
        grant = json.loads(grant_body)["url"]
        assert request(grant, Range="bytes=10-20")[2] == bytes(range(10, 21))
        photo=data["captures"][1]
        direct_code, direct_headers, raw = request(photo["downloadSource"], Cookie=cookie)
        assert direct_code == 200 and direct_headers["Content-Type"] == "application/octet-stream" and raw == b"JXR"
        assert request(photo["downloadSource"] + "?" + grant.split("?", 1)[1])[0] == 401
        assert photo["fileName"].endswith(".jxr")
        photo_grant = request("/api/download-ticket/" + photo["id"], "POST", Origin=origin, Cookie=cookie)
        assert photo_grant[0] == 200
        code, headers, raw=request(json.loads(photo_grant[2])["url"])
        assert code==200 and headers["Content-Type"]=="application/octet-stream" and raw==b"JXR"
        assert headers["Content-Disposition"].endswith('.jxr"')
        raw_path = "/api/original/" + photo["id"]
        code, headers, raw = request(raw_path, Cookie=cookie)
        assert code == 200 and raw == b"JXR" and headers["Content-Disposition"].endswith('.jxr"')
        (fixture/"photo").write_bytes(b"UNDECODABLE-JXR")
        assert request(photo["downloadSource"], Cookie=cookie)[2] == b"UNDECODABLE-JXR"
        assert request(raw_path, Cookie=cookie)[2] == b"UNDECODABLE-JXR"
        preferences(hidden=["CUSA12345", "PPSA12345"])
        assert request(raw_path, Cookie=cookie)[0] == 404
        preferences(hidden=["CUSA12345"])
        assert request("/api/media/../../clip", Cookie=cookie)[0] == 404
        # Custom profile avatar lifecycle: auth, CSRF, path-traversal, upload, serve, meta, delete
        fake_jpg = b"\xff\xd8\xff\xe0" + b"AVATAR_BYTES"
        assert request("/api/profile-avatar", "POST", Cookie=cookie)[0] == 403
        assert request("/api/profile-avatar/../bad", "GET", Cookie=cookie)[0] == 400
        assert request("/api/profile-avatar/meta", Cookie=cookie)[0] == 200
        assert json.loads(request("/api/profile-avatar/meta", Cookie=cookie)[2])["hasAvatar"] is False
        assert request("/api/profile-avatar", Cookie=cookie)[0] == 404
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
        conn.request("POST", "/api/profile-avatar", fake_jpg, {"Host": authority, "Origin": origin, "Cookie": cookie, "Content-Type": "image/jpeg"})
        av_res = conn.getresponse(); av_body = json.loads(av_res.read()); conn.close()
        assert av_res.status == 200 and av_body["hasAvatar"] is True and av_body["filename"].endswith(".jpg")
        assert control.recv(1)==b"A"
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
        conn.request("PUT", "/api/profile-avatar", fake_jpg, {"Host": authority, "Origin": origin, "Cookie": cookie, "Content-Type": "image/jpeg"})
        updated = conn.getresponse()
        assert updated.status == 200 and json.loads(updated.read())["hasAvatar"]
        conn.close()
        assert control.recv(1)==b"A"
        control.sendall(b"GET /clip HTTP/1.1\r\nHost: localhost\r\nX-Clip: video/NPXS40087/PPSA12345/123/synthetic.mp4\r\nRange: bytes=50-59\r\n\r\n")
        expected=b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 50-59/100\r\nContent-Length: 10\r\n\r\n"+bytes(range(50,60))
        # Header and body are independent writes. With a socket timeout,
        # MSG_WAITALL may still return a short read on the nonblocking fd.
        response=bytearray()
        while len(response)<len(expected):
            part=control.recv(len(expected)-len(response))
            assert part, "Web helper closed during Range reply"
            response.extend(part)
        assert response==expected, response
        av_get, av_hdrs, av_data = request("/api/profile-avatar", Cookie=cookie)
        assert av_get == 200 and av_data == fake_jpg and av_hdrs["Content-Type"] == "image/jpeg" and "X-Avatar-Rev" in av_hdrs
        assert request("/api/profile-avatar", "HEAD", Cookie=cookie)[0] == 200
        assert request("/api/profile-avatar", "DELETE", Cookie=cookie)[0] == 403
        av_del, _, av_del_body = request("/api/profile-avatar", "DELETE", Origin=origin, Cookie=cookie)
        assert control.recv(1)==b"D"
        assert av_del == 200 and json.loads(av_del_body)["removed"] is True
        assert request("/api/profile-avatar", Cookie=cookie)[0] == 404
        ticket = "05" * 16
        preferences(ticket=ticket)
        assert pair(ticket=ticket)[0] == 204
        assert pair(ticket=ticket)[0] == 401
        preferences(pin="000321")
        assert request("/api/catalog", Cookie=cookie)[0] == 401
        assert request(grant)[0] == 401
        assert request(raw_path, Cookie=cookie)[0] == 401
        assert pair(pin="000321")[0] == 204
        preferences(pin="000321", enabled=False)
        for _ in range(20):
            try:
                request("/")
            except (ConnectionRefusedError, ConnectionResetError, http.client.RemoteDisconnected):
                break
            time.sleep(0.1)
        else:
            raise AssertionError("Disabled service kept a listener")
        assert process.poll() is None
        preferences(pin="000321")
        for _ in range(20):
            try:
                reopened = pair(pin="000321")
                if reopened[0] == 204:
                    resumed_cookie = reopened[1]["Set-Cookie"].split(";", 1)[0]
                    break
            except (ConnectionRefusedError, ConnectionResetError, http.client.RemoteDisconnected):
                pass
            time.sleep(0.1)
        else:
            raise AssertionError("Resident service did not reopen its listener")
        (fixture/"network").write_text("offline")
        for _ in range(40):
            try:
                request("/")
            except (ConnectionRefusedError, ConnectionResetError, http.client.RemoteDisconnected):
                break
            time.sleep(0.1)
        else:
            raise AssertionError("Listener remained on the old address after disconnect")
        (fixture/"network").write_text("changed")
        for _ in range(40):
            try:
                if request("/", Host="192.168.43.9:9111")[0] == 200:
                    assert request("/api/catalog", Host="192.168.43.9:9111", Cookie=resumed_cookie)[0] == 200
                    break
            except (ConnectionRefusedError, ConnectionResetError, http.client.RemoteDisconnected):
                pass
            time.sleep(0.1)
        else:
            raise AssertionError("Resident listener did not follow the new address")
        (fixture/"profile").write_text("other")
        assert process.wait(timeout=5) == 0
        print("Native Web: sessions, transient failures, nonblocking cached images, ETags, offline recovery, PIN, QR, original JXR, range and revocation passed.")
    finally:
        child.close(); control.close()
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=5)
