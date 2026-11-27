"""Recordings a worker's labeler sends on request (design/hub/COLLECT.md). One record per request in exports/collects.json
(its file list in exports/jobs/<id>.json), every content once under exports/files/<sha256>, and the export folder rebuilt
under exports/<worker folder>/<export name>/ the way the labeler wrote it.

requested -> exporting -> uploading -> done, or failed; a new request for the same recording is a new record.
A raw request (원본 가져오기, 2026-11-03) asks for the recording's images alone; the screen shows it as <recording>#raw."""
import hashlib
import json
import os
import re
import secrets
import shutil
import threading
from datetime import datetime
from pathlib import Path

HEX64 = re.compile(r"^[0-9a-f]{64}$")
RECORDING = re.compile(r"^[0-9A-Za-z._-]{1,64}$")
NAME = re.compile(r"^[0-9A-Za-z._-]{1,80}$")
UNSAFE = re.compile(r'[<>"|?*\x00-\x1f]')
TOPS = ("images", "labels", "annotations", "crops")   # the export's folders; manifest.json sits beside them
LINKED = ("images", "crops")   # big and never edited: hard links to the stored content, the rest is copied
REPORTED = ("exporting", "uploading", "failed")
SHOWN = ("id", "recording", "raw", "name", "state", "done", "total", "error", "time", "updated", "folder", "images", "files", "finished")
MAX_FILE = 2 << 30
MAX_FILES = 200_000
CHUNK = 1 << 20


class CollectError(Exception):
    def __init__(self, status, text):
        super().__init__(text)
        self.status = status


def now():
    return datetime.now().isoformat(timespec="milliseconds")


def count(value):
    return value if isinstance(value, int) and not isinstance(value, bool) and value >= 0 else 0


def safe_parts(path):
    """A listed path as its parts, or None: relative, '/'-separated, inside one of the export's folders or manifest.json."""
    if not isinstance(path, str) or not path or "\\" in path or ":" in path or path.startswith("/"):
        return None
    parts = path.split("/")
    if any(part in ("", ".", "..") or UNSAFE.search(part) or part.endswith((" ", ".")) for part in parts):
        return None
    if parts == ["manifest.json"] or (len(parts) >= 2 and parts[0] in TOPS):
        return parts
    return None


class Collects:
    def __init__(self, storage, say, folder_name):
        self.root = Path(storage) / "exports"
        self.store = self.root / "files"
        self.lists = self.root / "jobs"
        for folder in (self.store, self.lists):
            folder.mkdir(parents=True, exist_ok=True)
        self.say = say
        self.folder_name = folder_name
        self.lock = threading.RLock()
        try:
            jobs = json.loads((self.root / "collects.json").read_text("utf-8"))
        except (OSError, ValueError):
            jobs = {}
        self.jobs = jobs if isinstance(jobs, dict) else {}
        self.files = {}   # job id -> its list, read from exports/jobs when first needed

    def _write(self):
        path = self.root / "collects.json"
        temp = path.with_name(path.name + ".tmp")
        temp.write_text(json.dumps(self.jobs, ensure_ascii=False, indent=1), "utf-8")
        os.replace(temp, path)

    def _job(self, worker_id, cid):
        job = self.jobs.get(cid)
        if job is None or job["worker"] != worker_id:
            raise CollectError(404, "unknown collect")
        return job

    def _list(self, cid):
        if cid not in self.files:
            try:
                self.files[cid] = json.loads((self.lists / f"{cid}.json").read_text("utf-8"))
            except (OSError, ValueError):
                self.files[cid] = []
        return self.files[cid]

    def _has(self, digest, size):
        path = self.store / digest
        return path.is_file() and path.stat().st_size == size

    def request(self, worker_id, recording, name, raw=False):
        if not isinstance(recording, str) or not RECORDING.match(recording) or not recording.strip("."):
            raise CollectError(400, "recording is required")
        name = str(name or recording).strip()[:80] or recording
        with self.lock:
            cid = "k-" + secrets.token_hex(4)
            while cid in self.jobs:
                cid = "k-" + secrets.token_hex(4)
            stamp = now()
            self.jobs[cid] = {"id": cid, "worker": worker_id, "recording": recording, "name": name, "state": "requested",
                              "done": 0, "total": 0, "error": "", "time": stamp, "updated": stamp, "raw": raw is True}
            self._write()
            job = dict(self.jobs[cid])
        self.say(f"{worker_id} ← {'원본 가져오기' if job['raw'] else '가져오기'} {name}")
        return job

    def report(self, worker_id, cid, body):
        """The labeler's progress: exporting or uploading with done / total, or failed with the reason."""
        state = body.get("state")
        if state not in REPORTED:
            raise CollectError(400, "state must be exporting, uploading or failed")
        with self.lock:
            job = self._job(worker_id, cid)
            if job["state"] == "done":
                raise CollectError(409, "already taken")
            changed = job["state"] != state
            job.update({"state": state, "done": count(body.get("done")), "total": count(body.get("total")), "updated": now(),
                        "error": str(body.get("error", ""))[:300] if state == "failed" else ""})
            if changed:   # progress alone stays in memory; a restart shows the last state
                self._write()
        if changed and state == "failed":
            self.say(f"{worker_id} → 가져오기 실패 {job['name']} {job['error']}".rstrip())

    def manifest(self, worker_id, cid, body):
        """The export's files; the answer names the contents the hub does not hold yet."""
        name, files = body.get("name"), body.get("files")
        if not isinstance(name, str) or not NAME.match(name) or not name.strip("."):
            raise CollectError(400, "bad export name")
        if not isinstance(files, list) or not files or len(files) > MAX_FILES:
            raise CollectError(400, "files must be a list of 1 to 200,000")
        listed, seen = [], set()
        for item in files:
            parts = safe_parts(item.get("path")) if isinstance(item, dict) else None
            if parts is None:
                raise CollectError(400, f"bad path: {item.get('path') if isinstance(item, dict) else item!r}")
            size, digest = item.get("size"), item.get("sha256")
            if not isinstance(size, int) or isinstance(size, bool) or not 0 <= size <= MAX_FILE:
                raise CollectError(400, "bad size")
            if not isinstance(digest, str) or not HEX64.match(digest):
                raise CollectError(400, "bad sha256")
            path = "/".join(parts)
            if path.lower() in seen:   # Windows folders: two paths equal but for case are one file
                raise CollectError(400, f"listed twice: {path}")
            seen.add(path.lower())
            listed.append({"path": path, "size": size, "sha256": digest})
        with self.lock:
            job = self._job(worker_id, cid)
            if job["state"] == "done":
                raise CollectError(409, "already taken")
            temp = self.lists / f"{cid}.json.tmp"
            temp.write_text(json.dumps(listed, ensure_ascii=False), "utf-8")
            os.replace(temp, self.lists / f"{cid}.json")
            self.files[cid] = listed
            missing = sorted({item["sha256"] for item in listed if not self._has(item["sha256"], item["size"])})
            job.update({"export": name, "state": "uploading", "done": 0, "total": len(missing), "updated": now()})
            self._write()
        return {"missing": missing}

    def blob(self, worker_id, cid, digest, stream, length):
        """One listed content, `length` bytes from `stream`, kept only when its SHA-256 is its name."""
        if not HEX64.match(digest):
            raise CollectError(400, "bad sha256")
        with self.lock:
            self._job(worker_id, cid)
            sizes = {item["sha256"]: item["size"] for item in self._list(cid)}
        if digest not in sizes:
            raise CollectError(404, "not in the list")
        if length != sizes[digest]:
            raise CollectError(400, "the size differs from the list")
        temp = self.store / f".{digest}.{secrets.token_hex(4)}.part"
        try:
            hasher, left = hashlib.sha256(), length
            with open(temp, "wb") as output:
                while left > 0:
                    chunk = stream.read(min(CHUNK, left))
                    if not chunk:
                        raise CollectError(400, "the upload broke off")
                    hasher.update(chunk)
                    output.write(chunk)
                    left -= len(chunk)
            if hasher.hexdigest() != digest:
                raise CollectError(400, "the content does not match its sha256")
            os.replace(temp, self.store / digest)
        finally:
            if temp.exists():
                temp.unlink()

    def finish(self, worker_id, cid):
        """Every listed content is here: the export folder is put together beside the worker's earlier ones."""
        with self.lock:
            job = self._job(worker_id, cid)
            if job["state"] == "done":
                return {"folder": job["folder"]}
            listed = self._list(cid)
            if not listed:
                raise CollectError(409, "no list yet")
            lacking = sum(1 for item in listed if not self._has(item["sha256"], item["size"]))
            if lacking:
                raise CollectError(409, f"{lacking} contents not sent yet")
            base = self.root / self.folder_name(worker_id)
            target, number = base / job["export"], 2
            while target.exists():   # an earlier export of the same name stays
                target, number = base / f"{job['export']}-{number}", number + 1
            staging = base / f".{target.name}.{secrets.token_hex(4)}.part"
            try:
                for item in listed:
                    parts = item["path"].split("/")
                    destination = staging.joinpath(*parts)
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    source = self.store / item["sha256"]
                    if parts[0] in LINKED:
                        try:
                            os.link(source, destination)
                            continue
                        except OSError:
                            pass   # another drive or a file system without links: a copy
                    shutil.copyfile(source, destination)
                os.replace(staging, target)
            except OSError as error:
                shutil.rmtree(staging, ignore_errors=True)
                raise CollectError(500, f"the folder could not be made: {error}") from None
            stamp = now()
            job.update({"state": "done", "folder": str(target), "images": sum(1 for item in listed if item["path"].startswith("images/")),
                        "files": len(listed), "finished": stamp, "updated": stamp, "error": ""})
            self._write()
        self.say(f"{worker_id} → 가져옴 {job['name']} · {job['images']}장 · {target}")
        return {"folder": str(target)}

    def abandon(self, worker_id, reason):
        """The worker's labeler started again: what it was sending will not come, so the screen offers 다시 at once."""
        with self.lock:
            stamp, changed = now(), False
            for job in self.jobs.values():
                if job["worker"] == worker_id and job["state"] in ("requested", "exporting", "uploading"):
                    job.update({"state": "failed", "error": reason, "updated": stamp})
                    changed = True
            if changed:
                self._write()

    def latest(self, worker_id):
        """The newest record per recording of the worker, as the hub's screen shows it."""
        with self.lock:
            return {job["recording"] + ("#raw" if job.get("raw") else ""): {key: job[key] for key in SHOWN if key in job}
                    for job in self.jobs.values() if job["worker"] == worker_id}

    def folder(self, worker_id, cid):
        with self.lock:
            job = self._job(worker_id, cid)
            if job["state"] != "done" or not job.get("folder"):
                raise CollectError(409, "not taken yet")
            return job["folder"]
