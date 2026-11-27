"""Misses and false detections of a model on one split, by ball diameter and by source folder.

A ball counts as found when an unused detection's centre lies within its radius (one detection per ball).
Usage: python eval_by_size.py --model best.pt --data data.yaml [--split test] [--conf 0.25] [--json out.json]
"""
import argparse, json
from collections import defaultdict
from pathlib import Path

import numpy as np
from ultralytics import YOLO

from augment_small_balls import read_boxes, read_image, split_images

BINS = [0, 8, 12, 16, 20, 24, 32, 48, 1e9]
NAMES = ["<8", "8-12", "12-16", "16-20", "20-24", "24-32", "32-48", ">=48"]

parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
parser.add_argument("--model", required=True)
parser.add_argument("--data", required=True)
parser.add_argument("--split", default="test")
parser.add_argument("--conf", type=float, default=0.25)
parser.add_argument("--json")
args = parser.parse_args()
model = YOLO(args.model)
groups = defaultdict(list)
for image in split_images(args.data, args.split):
    groups[image.parts[len(image.parts) - 1 - image.parts[::-1].index("images") - 1]].append(image)
report = {}
for name, images in groups.items():
    total, found, false = np.zeros(len(NAMES), int), np.zeros(len(NAMES), int), 0
    for start in range(0, len(images), 16):
        chunk = images[start:start + 16]
        loaded = [read_image(path)[0] for path in chunk]
        for path, picture, result in zip(chunk, loaded, model.predict(loaded, imgsz=1280, conf=args.conf, verbose=False)):
            truth = read_boxes(path, picture.shape[1], picture.shape[0])
            seen = result.boxes.xywh.cpu().numpy()
            used = np.zeros(len(seen), bool)
            for ball in truth:
                size = ball[2:].mean()
                bin_ = int(np.digitize(size, BINS)) - 1
                total[bin_] += 1
                if len(seen):
                    distance = np.hypot(seen[:, 0] - ball[0], seen[:, 1] - ball[1])
                    distance[used] = 1e9
                    nearest = int(distance.argmin())
                    if distance[nearest] <= size / 2:
                        used[nearest] = True
                        found[bin_] += 1
            false += int((~used).sum())
    report[name] = {"images": len(images), "balls": int(total.sum()), "missed": int(total.sum() - found.sum()), "false": false,
                    "missed_by_size": {n: f"{t - f}/{t}" for n, t, f in zip(NAMES, total, found)}}
    print(name, json.dumps(report[name], ensure_ascii=False), flush=True)
if args.json:
    Path(args.json).write_text(json.dumps({"model": args.model, "data": args.data, "split": args.split, "conf": args.conf, "sources": report}, indent=1))
