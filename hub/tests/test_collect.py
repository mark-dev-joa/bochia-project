"""Taking a recording a worker labeled into the hub (design/hub/COLLECT.md): the request becomes a command to the labeler,
the labeler reports and sends the list and the missing contents, and the hub rebuilds the export folder from one copy of
each content."""
import hashlib
import json
import shutil
import tempfile
import unittest
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from hub.hub import Hub, folder_name
from hub.release import register

SAFE = "/?=&%@-._~:"


def sha(data):
    return hashlib.sha256(data).hexdigest()


class CollectTest(unittest.TestCase):
    def setUp(self):
        self.temp = Path(tempfile.mkdtemp(prefix="boccia-collect-test-"))
        self.opened = []
        self.hub = Hub(self.temp, opener=self.opened.append)
        self.server = self.hub.serve(["127.0.0.1"], 0)
        self.port = self.server.server_port
        self.token = self.join("홍길동", "joonyeon")

    def tearDown(self):
        self.hub.shutdown()
        shutil.rmtree(self.temp, ignore_errors=True)

    def call_raw(self, method, path, data=None, token=None, content_type=None):
        request = urllib.request.Request(f"http://127.0.0.1:{self.port}{urllib.parse.quote(path, safe=SAFE)}", data=data, method=method)
        if content_type:
            request.add_header("Content-Type", content_type)
        if token:
            request.add_header("Authorization", f"Bearer {token}")
        try:
            with urllib.request.urlopen(request, timeout=20) as response:
                raw, status, kind = response.read(), response.status, response.headers.get("Content-Type", "")
        except urllib.error.HTTPError as error:
            raw, status, kind = error.read(), error.code, error.headers.get("Content-Type", "")
        return status, (json.loads(raw) if kind.startswith("application/json") else raw)

    def call(self, method, path, body=None, token=None):
        data = json.dumps(body, ensure_ascii=False).encode("utf-8") if body is not None else None
        return self.call_raw(method, path, data, token, "application/json" if data else None)

    def join(self, worker, pc):
        token = self.hub.invite(worker)
        self.assertEqual(self.call("POST", "/register", {"app": "labeler", "pc": pc, "version": "1"}, token)[0], 200)
        return token

    def ask(self, recording="a1b2c3d4e5f60718", name="촬영 01", worker="홍길동@joonyeon"):
        status, job = self.call("POST", f"/api/workers/{worker}/collect", {"recording": recording, "name": name})
        self.assertEqual(status, 200, job)
        return job

    def send(self, cid, files, name="2026-10-26-1520-1b11865a", token=None):
        """The labeler's part: the list, then every missing content, then done. The contents sent, and done's answer."""
        token = token or self.token
        listed = [{"path": path, "size": len(data), "sha256": sha(data)} for path, data in files.items()]
        status, answer = self.call("POST", f"/collect/{cid}/manifest", {"name": name, "files": listed}, token)
        self.assertEqual(status, 200, answer)
        contents = {sha(data): data for data in files.values()}
        for digest in answer["missing"]:
            self.assertEqual(self.call_raw("PUT", f"/collect/{cid}/blobs/{digest}", contents[digest], token)[0], 204)
        status, done = self.call("POST", f"/collect/{cid}/done", {}, token)
        self.assertEqual(status, 200, done)
        return answer["missing"], done

    def latest(self, recording="a1b2c3d4e5f60718", worker="홍길동@joonyeon"):
        workers = {entry["id"]: entry for entry in self.call("GET", "/api/workers")[1]}
        return workers[worker]["collects"].get(recording)

    FILES = {"images/a1b2_camera-1_000003.png": b"\x89PNG one", "images/a1b2_camera-1_000004.png": b"\x89PNG two",
             "labels/a1b2_camera-1_000003.txt": b"0 0.5 0.5 0.1 0.1\n", "annotations/instances_detection.json": b"{}",
             "manifest.json": b'{"format": "boccia-labeler-export-1"}'}

    def test_a_request_becomes_a_collect_command(self):
        job = self.ask()
        self.assertTrue(job["id"].startswith("k-"))
        self.assertEqual((job["state"], job["recording"], job["name"]), ("requested", "a1b2c3d4e5f60718", "촬영 01"))
        commands = self.call("GET", "/commands", token=self.token)[1]["commands"]
        self.assertEqual([command["name"] for command in commands], ["collect"])
        self.assertEqual(json.loads(commands[0]["value"]), {"job": job["id"], "recording": "a1b2c3d4e5f60718"})
        self.assertEqual(self.latest()["state"], "requested")

    def test_a_raw_request_asks_for_the_images_alone_beside_the_labelled_one(self):
        """원본 가져오기 (2026-11-03): the command says raw, and the screen keeps it apart from the recording's 가져오기."""
        labelled = self.ask()
        status, raw = self.call("POST", "/api/workers/홍길동@joonyeon/collect", {"recording": "a1b2c3d4e5f60718", "name": "촬영 01", "raw": True})
        self.assertEqual(status, 200, raw)
        self.assertTrue(raw["raw"])
        commands = self.call("GET", "/commands", token=self.token)[1]["commands"]
        self.assertEqual(json.loads(commands[-1]["value"]), {"job": raw["id"], "recording": "a1b2c3d4e5f60718", "raw": True})
        self.assertEqual(self.latest()["id"], labelled["id"])
        self.assertEqual(self.latest("a1b2c3d4e5f60718#raw")["id"], raw["id"])

    def test_a_request_needs_a_recording_and_a_worker(self):
        self.assertEqual(self.call("POST", "/api/workers/홍길동@joonyeon/collect", {"name": "촬영 01"})[0], 400)
        self.assertEqual(self.call("POST", "/api/workers/홍길동@joonyeon/collect", {"recording": "../x"})[0], 400)
        self.assertEqual(self.call("POST", "/api/workers/없음@pc/collect", {"recording": "a1b2"})[0], 404)

    def test_the_labeler_reports_its_progress(self):
        job = self.ask()
        self.assertEqual(self.call("POST", f"/collect/{job['id']}/state", {"state": "exporting", "done": 40, "total": 100}, self.token)[0], 204)
        self.assertEqual({key: self.latest()[key] for key in ("state", "done", "total")}, {"state": "exporting", "done": 40, "total": 100})
        self.assertEqual(self.call("POST", f"/collect/{job['id']}/state", {"state": "failed", "error": "내보내기 중"}, self.token)[0], 204)
        self.assertEqual((self.latest()["state"], self.latest()["error"]), ("failed", "내보내기 중"))
        self.assertEqual(self.call("POST", f"/collect/{job['id']}/state", {"state": "done"}, self.token)[0], 400)

    def test_the_export_folder_is_rebuilt_from_the_sent_contents(self):
        job = self.ask()
        missing, done = self.send(job["id"], self.FILES)
        self.assertEqual(sorted(missing), sorted({sha(data) for data in self.FILES.values()}))
        folder = self.temp / "exports" / folder_name("홍길동@joonyeon") / "2026-10-26-1520-1b11865a"
        self.assertEqual(Path(done["folder"]), folder)
        for path, data in self.FILES.items():
            self.assertEqual((folder / path).read_bytes(), data, path)
        latest = self.latest()
        self.assertEqual((latest["state"], latest["images"], latest["folder"]), ("done", 2, str(folder)))
        self.assertEqual(self.call("POST", f"/api/workers/홍길동@joonyeon/collects/{job['id']}/open", {})[0], 200)
        self.assertEqual(self.opened, [str(folder)])

    def test_a_second_collect_sends_only_what_changed(self):
        self.send(self.ask()["id"], self.FILES)
        changed = dict(self.FILES, **{"labels/a1b2_camera-1_000003.txt": b"0 0.5 0.5 0.2 0.2\n"})
        missing, done = self.send(self.ask()["id"], changed)
        self.assertEqual(missing, [sha(b"0 0.5 0.5 0.2 0.2\n")])
        self.assertTrue(done["folder"].endswith("2026-10-26-1520-1b11865a-2"), done["folder"])   # the first one stays
        self.assertEqual((Path(done["folder"]) / "labels/a1b2_camera-1_000003.txt").read_bytes(), b"0 0.5 0.5 0.2 0.2\n")

    def test_bad_paths_and_names_are_refused(self):
        cid = self.ask()["id"]
        for path in ("../x.png", "/images/x.png", "images/../x.png", "images\\x.png", "C:/x.png", "other/x.png", "",
                     "images/", "images//x.png", "images/x.png "):
            files = [{"path": path, "size": 1, "sha256": sha(b"x")}]
            self.assertEqual(self.call("POST", f"/collect/{cid}/manifest", {"name": "e", "files": files}, self.token)[0], 400, path)
        files = [{"path": "manifest.json", "size": 1, "sha256": sha(b"x")}]
        for name in ("../e", "a/b", "", "..", "a" * 81):
            self.assertEqual(self.call("POST", f"/collect/{cid}/manifest", {"name": name, "files": files}, self.token)[0], 400, name)
        twice = files + [{"path": "MANIFEST.json", "size": 1, "sha256": sha(b"x")}]
        self.assertEqual(self.call("POST", f"/collect/{cid}/manifest", {"name": "e", "files": twice}, self.token)[0], 400)

    def test_a_content_must_match_its_hash_and_the_list(self):
        cid = self.ask()["id"]
        files = [{"path": "images/x.png", "size": 3, "sha256": sha(b"abc")}]
        self.call("POST", f"/collect/{cid}/manifest", {"name": "e", "files": files}, self.token)
        self.assertEqual(self.call_raw("PUT", f"/collect/{cid}/blobs/{sha(b'abc')}", b"abd", self.token)[0], 400)
        self.assertFalse((self.temp / "exports" / "files" / sha(b"abc")).exists())
        self.assertEqual(self.call_raw("PUT", f"/collect/{cid}/blobs/{sha(b'xyz')}", b"xyz", self.token)[0], 404)
        self.assertEqual(self.call("POST", f"/collect/{cid}/done", {}, self.token)[0], 409)   # nothing came yet
        self.assertEqual(self.call_raw("PUT", f"/collect/{cid}/blobs/{sha(b'abc')}", b"abc", self.token)[0], 204)
        self.assertEqual(self.call("POST", f"/collect/{cid}/done", {}, self.token)[0], 200)

    def test_another_workers_code_cannot_touch_the_job(self):
        cid = self.ask()["id"]
        other = self.join("김민수", "lab-pc-02")
        files = [{"path": "manifest.json", "size": 1, "sha256": sha(b"x")}]
        self.assertEqual(self.call("POST", f"/collect/{cid}/manifest", {"name": "e", "files": files}, other)[0], 404)
        self.assertEqual(self.call("POST", f"/collect/{cid}/state", {"state": "failed"}, other)[0], 404)
        self.assertEqual(self.call("POST", f"/collect/{cid}/done", {}, other)[0], 404)
        self.assertEqual(self.call("POST", f"/collect/{cid}/manifest", {"name": "e", "files": files})[0], 401)

    def test_a_restarted_labeler_ends_its_unfinished_collect(self):
        # 2026-10-26: the worker restarted the labeler for a faster version; the row had to wait 2 minutes for 다시
        session = {"app": "labeler", "pc": "joonyeon", "version": "1", "session": "a"}
        self.assertEqual(self.call("POST", "/register", session, self.token)[0], 200)
        cid = self.ask()["id"]
        self.assertEqual(self.call("POST", f"/collect/{cid}/state", {"state": "uploading", "done": 29, "total": 5129}, self.token)[0], 204)
        self.assertEqual(self.call("POST", "/register", session, self.token)[0], 200)   # the same labeler again: a hub restart
        self.assertEqual(self.latest()["state"], "uploading")
        self.assertEqual(self.call("POST", "/register", dict(session, session="b"), self.token)[0], 200)
        self.assertEqual((self.latest()["state"], self.latest()["error"]), ("failed", "라벨러가 다시 켜짐"))

    def test_open_needs_a_taken_folder(self):
        cid = self.ask()["id"]
        self.assertEqual(self.call("POST", f"/api/workers/홍길동@joonyeon/collects/{cid}/open", {})[0], 409)
        self.assertEqual(self.opened, [])

    def test_jobs_outlive_a_restart(self):
        job = self.ask()
        self.send(job["id"], self.FILES)
        self.hub.shutdown()
        self.hub = Hub(self.temp, opener=self.opened.append)
        self.server = self.hub.serve(["127.0.0.1"], 0)
        self.port = self.server.server_port
        self.assertEqual(self.latest()["state"], "done")

    def test_the_workers_carry_the_current_labeler_release(self):
        self.assertEqual(self.call("GET", "/api/workers")[1][0]["release"], "")
        tree = self.temp / "tree"
        for path in ("labeler/boccia_labeler.exe", "labeler/BocciaLauncher.exe"):
            (tree / path).parent.mkdir(parents=True, exist_ok=True)
            (tree / path).write_bytes(path.encode())
        register(self.temp, "labeler", tree, "2026-10-21 16:33 · 0aef5e2")
        self.assertEqual(self.call("GET", "/api/workers")[1][0]["release"], "2026-10-21 16:33 · 0aef5e2")


if __name__ == "__main__":
    unittest.main()
