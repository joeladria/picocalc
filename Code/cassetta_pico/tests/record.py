#!/usr/bin/env python3
"""
Record real NetBox responses into tests/fixtures/<version>/ for the unit tests.
Never hand-write NetBox responses: run this against a real instance instead.

    NETBOX_URL=http://localhost:8000 NETBOX_TOKEN=nbt_xxx.yyy python3 tests/record.py
    NETBOX_USER=admin NETBOX_PASSWORD=admin ...   # also records a token provision response

The default URL and token are those of Cassetta's local dev NetBox (fieldbox dev/netbox/setup.sh).
Each fixture keeps the request, the status and the raw body, with the instance origin replaced by http://netbox.test like Cassetta's fixtures.
"""
import json
import os
import sys
import urllib.error
import urllib.request

BASE = os.environ.get("NETBOX_URL", "http://localhost:8000").rstrip("/")
TOKEN = os.environ.get("NETBOX_TOKEN", "nbt_fieldboxdev1.fieldbox0dev0token0value0000000000000000")
USER = os.environ.get("NETBOX_USER")
PASSWORD = os.environ.get("NETBOX_PASSWORD")
HERE = os.path.dirname(os.path.abspath(__file__))


def auth(token):
    return ("Bearer " if token.startswith("nbt_") else "Token ") + token


def call(method, path, body=None, token=TOKEN):
    headers = {"Accept": "application/json"}
    if token:
        headers["Authorization"] = auth(token)
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(f"{BASE}/{path}", data=data, method=method, headers=headers)
    try:
        with urllib.request.urlopen(req) as r:
            return r.status, r.read().decode(), r.headers.get("Content-Type", "")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(), e.headers.get("Content-Type", "")


def scrub(text):
    return text.replace(BASE, "http://netbox.test")


status, body, _ = call("GET", "api/status/")
if status != 200:
    sys.exit(f"Cannot read /api/status/: {status} {body[:200]}")
version = json.loads(body)["netbox-version"]
out = os.path.join(HERE, "fixtures", os.environ.get("FIXTURE_VERSION", version))
os.makedirs(out, exist_ok=True)


def record(name, method, path, body=None, token=TOKEN, route=True):
    st, text, ctype = call(method, path, body, token)
    p, _, q = path.partition("?")
    entry = {
        "name": name,
        "request": {"method": method, "path": "/" + p, "query": q},
        "status": st,
        "content_type": ctype,
        "body": scrub(text),
    }
    if not route:  # same request as another fixture: tests pick it by name
        entry["route"] = False
    with open(os.path.join(out, name + ".json"), "w") as f:
        json.dump(entry, f, indent=1)
    print(f"{st} {method} {path} -> {name}.json")


record("status", "GET", "api/status/")
record("api-root", "GET", "api/")
record("dcim-index", "GET", "api/dcim/")
record("plugins-index", "GET", "api/plugins/")
record("devices-brief-0", "GET", "api/dcim/devices/?brief=1&limit=20&offset=0")
record("devices-brief-20", "GET", "api/dcim/devices/?brief=1&limit=20&offset=20")
record("devices-brief-q-akron", "GET", "api/dcim/devices/?brief=1&limit=20&offset=0&q=akron")
record("ip-addresses-brief-0", "GET", "api/ipam/ip-addresses/?brief=1&limit=20&offset=0")
record("device-1", "GET", "api/dcim/devices/1/")
record("site-2", "GET", "api/dcim/sites/2/")
record("site-24-tags", "GET", "api/dcim/sites/24/")
record("tenant-5-cf", "GET", "api/tenancy/tenants/5/")
record("device-missing", "GET", "api/dcim/devices/999999/")
record("status-bad-token", "GET", "api/status/", token="nbt_aaaaaaaaaaaa.bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", route=False)
if USER and PASSWORD:
    record("token-provision", "POST", "api/users/tokens/provision/",
           {"username": USER, "password": PASSWORD, "description": "Cassetta PicoCalc"}, token=None)
    record("token-provision-bad", "POST", "api/users/tokens/provision/",
           {"username": USER, "password": PASSWORD + "-wrong", "description": "Cassetta PicoCalc"}, token=None,
           route=False)
