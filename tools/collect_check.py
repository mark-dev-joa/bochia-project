"""End-to-end check of the hub's 가져오기 (design/hub/COLLECT.md): a hub on a scratch store, one hidden labeler on a copy of a
project, then the screen's request for its first recording with confirmed images, until the export folder is in the hub.

    python tools/collect_check.py <project folder> [--labeler build-labeler/Release/boccia_labeler.exe]

Prints PASS or exits with the reason. The project is copied first (without its exports); nothing of this PC's settings,
logs or hub is touched."""
import argparse
import json
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("project")
    parser.add_argument("--labeler", default=str(ROOT / "build-labeler" / "Release" / "boccia_labeler.exe"))
    args = parser.parse_args()
    scratch = Path(tempfile.mkdtemp(prefix="boccia-collect-check-"))
    copy = scratch / "project"
    shutil.copytree(args.project, copy, ignore=shutil.ignore_patterns("*.lock", "exports"))
    hub = subprocess.Popen([sys.executable, str(ROOT / "hub" / "hub.py"), "serve", "--port", "0", "--bind", "127.0.0.1", "--print-port",
                            "--storage", str(scratch / "hub")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    labeler = None
    try:
        port = int(hub.stdout.readline().split()[1])

        def api(method, path, body=None):
            data = json.dumps(body, ensure_ascii=False).encode("utf-8") if body is not None else None
            request = urllib.request.Request(f"http://127.0.0.1:{port}{urllib.parse.quote(path, safe='/?=&%@-._~:')}", data=data, method=method,
                                             headers={"Content-Type": "application/json"} if data else {})
            with urllib.request.urlopen(request, timeout=20) as response:
                return json.loads(response.read() or b"null")

        def wait(what, seconds, check):
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline:
                found = check()
                if found:
                    return found
                time.sleep(0.5)
            raise SystemExit(f"FAIL: timed out: {what}")

        token = api("POST", "/api/invites", {"worker": "가"})["token"]
        labeler = subprocess.Popen([args.labeler, "--smoke-hidden", "--timeout", "300", "--workspace", str(copy), "--view", "overview",
                                    "--hub", f"127.0.0.1:{port}", "--token", token, "--hub-wait", "240"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        def worker():
            return next((entry for entry in api("GET", "/api/workers") if entry["worker"] == "가"), None)

        def confirmed_recording():
            entry = worker()
            if not entry or not entry["connected"]:
                return None
            for item in ((entry.get("status") or {}).get("progress") or {}).get("recordings", []):
                if item.get("id") and item.get("reviewed", 0) > 0:
                    return entry["id"], item
            return None

        worker_id, item = wait("the labeler joining with its recordings", 90, confirmed_recording)
        job = api("POST", f"/api/workers/{worker_id}/collect", {"recording": item["id"], "name": item["name"]})
        print(f"asked for {item['name']} ({item['reviewed']} confirmed) · {job['id']}")
        seen = set()

        def ended():
            state = worker()["collects"].get(item["id"]) or {}
            step = (state.get("state"), state.get("total"))
            if step not in seen:
                seen.add(step)
                print(f"  {state.get('state')} {state.get('done')} / {state.get('total')}")
            return state if state.get("state") in ("done", "failed") else None

        state = wait("the recording reaching the hub", 240, ended)
        if state["state"] != "done":
            raise SystemExit(f"FAIL: {state.get('error')}")
        folder = Path(state["folder"])
        images = sorted((folder / "images").glob("*.png"))
        labels = sorted((folder / "labels").glob("*.txt"))
        if not images or len(images) != state["images"] or len(labels) != len(images):
            raise SystemExit(f"FAIL: images {len(images)}, labels {len(labels)}, the hub says {state['images']}")
        for name in ("manifest.json", "annotations/instances_detection.json", "annotations/instances.json"):
            if not (folder / name).is_file():
                raise SystemExit(f"FAIL: {name} is missing")
        kept = copy / "exports" / folder.name
        if not kept.is_dir() or (kept / "manifest.json").read_bytes() != (folder / "manifest.json").read_bytes():
            raise SystemExit("FAIL: the worker's copy of the export differs")
        # Asked again with no label changed: the earlier export goes as it is, and nothing new has to travel.
        job = api("POST", f"/api/workers/{worker_id}/collect", {"recording": item["id"], "name": item["name"]})
        seen.clear()
        again = wait("the second collect", 120, ended)
        if again["state"] != "done" or again.get("id") != job["id"] or again.get("total") != 0:
            raise SystemExit(f"FAIL: the second collect: {again}")
        exports = [path for path in (copy / "exports").iterdir() if path.is_dir()]
        if len(exports) != 1:
            raise SystemExit(f"FAIL: the second collect exported again: {[path.name for path in exports]}")
        print(f"PASS: {len(images)} images with their labels reached the hub · {folder.name}; asked again, the export was reused")
    finally:
        if labeler:
            labeler.kill()
            labeler.wait()
        hub.kill()
        hub.wait()
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    main()
