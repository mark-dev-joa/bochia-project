"""Pastes shrunken labelled balls into images of the same data set, so small and dark balls get more samples.

Donors are clear balls of the split (30 px or wider, alone, near-round box, found by --model at 0.8 or more when given).
Each output image is one image of the split plus 2-6 pasted balls from 6-20 px crops (--sizes, the ball is 0.92 of it); a share of them (--dark) goes
onto dark places (black band, dark clothes) with the ball dimmed towards its surroundings. Colour donors go to colour
images and mono donors to mono images. The original labels stay; each paste adds one. Nothing in the source is written.

Usage: python augment_small_balls.py --data data-split08.yaml --split train --out export/aug-small --count 3000
Output: <out>/images/*.png, <out>/labels/*.txt, <out>/manifest.json (give <out>/images to the training data yaml).
"""
import argparse, json, random
from pathlib import Path

import cv2
import numpy as np
import yaml


def split_images(data, split):
    spec = yaml.safe_load(Path(data).read_text(encoding="utf-8-sig"))
    root = Path(spec.get("path", "."))
    entries = spec[split] if isinstance(spec[split], list) else [spec[split]]
    out = []
    for entry in entries:
        entry = Path(entry) if Path(entry).is_absolute() else root / entry
        if entry.suffix == ".txt":
            out += [Path(line.strip()) for line in entry.read_text(encoding="utf-8").splitlines() if line.strip()]
        else:
            out += sorted(entry.glob("*.png"))
    return out


def label_path(image):
    parts = list(image.parts)
    parts[len(parts) - 1 - parts[::-1].index("images")] = "labels"
    return Path(*parts).with_suffix(".txt")


def read_boxes(image, width, height):
    """Pixel boxes [cx, cy, w, h], duplicates dropped."""
    path = label_path(image)
    if not path.exists():
        return np.zeros((0, 4))
    rows = [[float(v) for v in line.split()[1:5]] for line in path.read_text().splitlines() if line.strip()]
    boxes = np.array(rows).reshape(-1, 4) * [width, height, width, height]
    return np.unique(boxes, axis=0)


def read_image(path):
    """BGR image and whether it is mono (one channel, or three equal ones)."""
    image = cv2.imdecode(np.fromfile(str(path), np.uint8), cv2.IMREAD_UNCHANGED)
    if image.ndim == 2:
        return cv2.cvtColor(image, cv2.COLOR_GRAY2BGR), True
    image = image[:, :, :3]
    step = image[::16, ::16].astype(int)
    return image, bool(np.abs(step[:, :, 0] - step[:, :, 1]).max() <= 2 and np.abs(step[:, :, 1] - step[:, :, 2]).max() <= 2)


def camera_key(image):
    return f"{image.parent.parent.name if image.parent.name == 'images' else image.parent.parent.parent.name}/{image.stem.split('_')[1]}"


def alone(box, boxes):
    """No other box within 1.5 widths of this one's centre."""
    distance = np.hypot(boxes[:, 0] - box[0], boxes[:, 1] - box[1])
    return (distance < 1.5 * max(box[2], box[3])).sum() == 1


def collect_donors(images, model, limit, rng):
    """Clear ball crops with an ellipse alpha, {mono: [(bgr float32, alpha float32)]}."""
    donors = {True: [], False: []}
    order = images[:]
    rng.shuffle(order)
    for image_path in order:
        if min(len(donors[True]), len(donors[False])) >= limit // 2:
            break
        image, mono = read_image(image_path)
        if len(donors[mono]) >= limit // 2:
            continue
        height, width = image.shape[:2]
        boxes = read_boxes(image_path, width, height)
        picks = [b for b in boxes if min(b[2], b[3]) >= 30 and 0.88 <= b[2] / b[3] <= 1.14 and alone(b, boxes)
                 and b[0] - b[2] > 0 and b[1] - b[3] > 0 and b[0] + b[2] < width and b[1] + b[3] < height]
        if picks and model is not None:
            found = model.predict(image, imgsz=1280, conf=0.8, verbose=False)[0].boxes.xywh.cpu().numpy()
            picks = [b for b in picks if len(found) and (np.hypot(found[:, 0] - b[0], found[:, 1] - b[1]) < b[2] / 4).any()]
        for b in picks:
            x0, y0 = int(round(b[0] - b[2] / 2)), int(round(b[1] - b[3] / 2))
            w, h = int(round(b[2])), int(round(b[3]))
            crop = image[y0:y0 + h, x0:x0 + w].astype(np.float32)
            ys, xs = np.mgrid[0:h, 0:w]
            radius = np.hypot((xs - (w - 1) / 2) / (w / 2), (ys - (h - 1) / 2) / (h / 2))
            # The box's ellipse pulled in to RIM, 1 px soft edge: the outermost ring of a label box is background.
            alpha = np.clip((RIM - radius) * min(w, h) / 2 + 0.5, 0, 1).astype(np.float32)
            donors[mono].append((crop, alpha))
    return donors


RIM = 0.92   # the share of a donor's box that is surely ball


def noise_sigma(patch):
    """Sensor noise of a patch, from what a 3x3 median leaves over (robust to edges)."""
    gray = patch.mean(axis=2).astype(np.float32)
    rest = gray - cv2.medianBlur(gray.astype(np.uint8), 3).astype(np.float32)
    return float(1.4826 * np.median(np.abs(rest - np.median(rest))))


def paste(image, donor, cx, cy, size, dark, rng):
    """Draws one shrunken donor centred on (cx, cy); returns its pixel box [cx, cy, w, h]."""
    crop, alpha = donor
    w = max(4, int(round(size)))
    h = max(4, int(round(size * crop.shape[0] / crop.shape[1])))
    x0, y0 = int(round(cx - w / 2)), int(round(cy - h / 2))
    ball = cv2.resize(crop, (w, h), interpolation=cv2.INTER_AREA)
    mask = cv2.resize(alpha, (w, h), interpolation=cv2.INTER_AREA)
    region = image[y0:y0 + h, x0:x0 + w].astype(np.float32)
    around = image[max(0, y0 - h):y0 + 2 * h, max(0, x0 - w):x0 + 2 * w]
    level = float((ball.mean(axis=2) * mask).sum() / mask.sum())
    if dark:
        target = min(level, float(around.mean()) * rng.uniform(1.3, 3.0) + rng.uniform(6, 16))   # dim, but still there
        ball *= target / max(level, 1.0)
    else:
        ball *= rng.uniform(0.85, 1.1)
        if rng.random() < 0.5 and y0 + h + 2 < image.shape[0]:   # a soft contact shadow under a ball on the floor
            ys, xs = np.mgrid[0:h // 2 + 2, 0:w]
            shade = np.clip(1 - np.hypot((xs - (w - 1) / 2) / (0.45 * w), (ys - h * 0.18) / (0.22 * h)), 0, 1)
            under = image[y0 + h - h // 2:y0 + h + 2, x0:x0 + w].astype(np.float32)
            image[y0 + h - h // 2:y0 + h + 2, x0:x0 + w] = (under * (1 - rng.uniform(0.15, 0.35) * shade[:, :, None])).astype(np.uint8)
            region = image[y0:y0 + h, x0:x0 + w].astype(np.float32)
    blur = rng.uniform(0.3, 0.8)
    ball, mask = cv2.GaussianBlur(ball, (0, 0), blur), cv2.GaussianBlur(mask, (0, 0), blur)
    ball += np.random.default_rng(rng.getrandbits(32)).normal(0, noise_sigma(around), ball.shape[:2])[:, :, None]
    mixed = region * (1 - mask[:, :, None]) + ball * mask[:, :, None]
    image[y0:y0 + h, x0:x0 + w] = np.clip(mixed, 0, 255).astype(np.uint8)
    return [x0 + w / 2, y0 + h / 2, w * RIM, h * RIM]


def free(cx, cy, size, boxes):
    return all(abs(cx - b[0]) > (size + b[2]) / 2 + 4 or abs(cy - b[1]) > (size + b[3]) / 2 + 4 for b in boxes)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--data", required=True)
    parser.add_argument("--split", default="train")
    parser.add_argument("--out", required=True)
    parser.add_argument("--count", type=int, default=3000)
    parser.add_argument("--model", help="weights that confirm a donor is a clear ball")
    parser.add_argument("--sizes", type=float, nargs=2, default=[6, 20])
    parser.add_argument("--dark", type=float, default=0.35)
    parser.add_argument("--donors", type=int, default=3000)
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args()
    rng = random.Random(args.seed)
    out = Path(args.out)
    (out / "images").mkdir(parents=True, exist_ok=True)
    (out / "labels").mkdir(parents=True, exist_ok=True)
    images = split_images(args.data, args.split)
    model = None
    if args.model:
        from ultralytics import YOLO
        model = YOLO(args.model)
    donors = collect_donors(images, model, args.donors, rng)
    print(f"donors: colour {len(donors[False])}, mono {len(donors[True])}", flush=True)

    # Where balls lie in each camera: pastes stay between the highest and lowest labelled centre.
    rows = {}
    for image_path in images:
        boxes = read_boxes(image_path, 1.0, 1.0)
        if len(boxes):
            low, high = rows.get(camera_key(image_path), (1.0, 0.0))
            rows[camera_key(image_path)] = (min(low, boxes[:, 1].min()), max(high, boxes[:, 1].max()))

    targets = rng.sample(images, args.count) if args.count <= len(images) else [rng.choice(images) for _ in range(args.count)]
    pasted = {"normal": 0, "dark": 0}
    for index, image_path in enumerate(targets):
        image, mono = read_image(image_path)
        height, width = image.shape[:2]
        pool = donors[mono] or donors[not mono]
        boxes = [list(b) for b in read_boxes(image_path, width, height)]
        low, high = rows.get(camera_key(image_path), (0.3, 0.95))
        top, bottom = max(24, int(low * height) - 30), min(height - 24, int(high * height))
        dim = cv2.blur(image.mean(axis=2).astype(np.float32), (25, 25))
        dark_points = np.argwhere(dim[top:bottom, 24:width - 24] < 45)
        added = []
        for _ in range(rng.randint(2, 6)):
            size = rng.uniform(*args.sizes)
            dark = len(dark_points) > 0 and rng.random() < args.dark
            for _try in range(20):
                if dark:
                    y, x = dark_points[rng.randrange(len(dark_points))]
                    cx, cy = int(x) + 24, int(y) + top
                else:
                    cx, cy = rng.randint(24, width - 24), rng.randint(top, bottom)
                if free(cx, cy, size, boxes + added):
                    donor = pool[rng.randrange(len(pool))]
                    if mono != (pool is donors[True]):   # a colour ball in a mono image or the reverse: by brightness
                        donor = (np.repeat(donor[0].mean(axis=2, keepdims=True), 3, axis=2), donor[1])
                    added.append(paste(image, donor, cx, cy, size, dark, rng))
                    pasted["dark" if dark else "normal"] += 1
                    break
        name = f"aug{index:05d}_{image_path.stem}"
        saved = image[:, :, 0] if mono else image
        cv2.imencode(".png", saved)[1].tofile(str(out / "images" / f"{name}.png"))
        lines = [f"0 {b[0] / width:.8f} {b[1] / height:.8f} {b[2] / width:.8f} {b[3] / height:.8f}" for b in boxes + added]
        (out / "labels" / f"{name}.txt").write_text("\n".join(lines) + "\n")
        if (index + 1) % 500 == 0:
            print(f"{index + 1}/{len(targets)}", flush=True)
    manifest = {"arguments": vars(args), "images": len(targets), "pasted": pasted,
                "donors": {"colour": len(donors[False]), "mono": len(donors[True])}}
    (out / "manifest.json").write_text(json.dumps(manifest, indent=1))
    print(manifest)


if __name__ == "__main__":
    main()
