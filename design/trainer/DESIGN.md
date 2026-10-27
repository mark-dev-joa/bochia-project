# Boccia Trainer 설계 (2026-10-14)

라벨러에서 내보낸 폴더 여러 개를 모아 학습·검증·평가로 나누고, 네 검출 모델 중 고른 것을 학습한 뒤 평가 세트로 같은 기준을 적용해 평가하는 앱이다. 라벨러, Tracker와 함께 세 앱 중 하나다(`design/labeler-v3/DESIGN.md`). 지금까지는 이 일을 명령어로 직접 했다(`docs/training/2026-10-09-first-training.md`).

## 결정 (2026-10-14 사용자)

1. 내보낸 폴더 여러 개를 모아 학습을 돌리고 모델을 만든다.
2. 학습이 끝나면 평가까지 한다. 여러 학습을 나란히 놓는 비교 표는 이번에 넣지 않는다.
3. 내보내기 창에 적힌 네 모델 중에서 골라 학습한다. YOLO26은 YOLO 내보내기, RT-DETRv2-S·D-FINE-S·Faster R-CNN은 COCO 검출 내보내기를 쓴다. 여러 개를 고르면 하나씩 차례로 학습한다(GPU 한 장에 하나씩).
4. 분할은 촬영(사진 폴더) 단위로 배정한다. 약 80/10/10 자동 배분안을 먼저 채워 주고 사람이 고친다.
5. 다른 PC에도 설치한다. 그 PC들은 인터넷에 연결되어 있어, 첫 실행 때 학습 환경을 내려받아 설치한다.
6. 라벨러처럼 C++ 앱으로 만들고(A안), 학습과 평가는 Python 작업 프로세스가 맡는다. 화면·대화상자·표 모양은 라벨러와 같다.
7. 끝난 YOLO26 학습은 결과를 보고 "앱 모델로 등록"으로 세 앱이 같이 쓰는 공용 `models/boccia`에 넣는다(2026-10-14 사용자 추가). 자동으로 등록하지 않는다.

## 범위 밖

RT-DETRv2·D-FINE·Faster R-CNN의 앱 모델 등록(앱 검출기가 YOLO 출력만 읽는다), 학습 결과 비교 표, 오프라인 설치, 분할(세그멘테이션)·조각 분류 모델, 여러 GPU와 원격 학습, 중단한 학습 이어 하기.

## 화면 (`shots/`, `index.html?screen=…`)

- **시작 화면**: 라벨러와 같다. 새 학습 프로젝트, 열기, 최근 목록.
- **자료** (`data.png`)
  - 내보내기 폴더별로 묶은 표: 자료 이름(촬영 01, 사진 폴더 이름), 이미지 수, 공 수, 배정(학습·검증·평가).
  - 위에 분할별 장수와 비율, 막대. 버튼은 자동 배분과 내보내기 추가 두 개.
  - 같은 이미지는 한 번만 센다. 상태 막대에 장수로만 보인다.
- **학습** (`run.png`, `result.png`)
  - 왼쪽 "새 학습": 모델 네 개 체크, 모델별 에폭·배치(YOLO26은 크기 n·s와 입력 크기), 분할별 장수, "학습 시작 · N개" 버튼. 학습 중이면 같은 자리에 "중단".
  - 오른쪽 위 학습 기록: 시작 시각, 모델·에폭, 상태(학습 중 17/40, 대기, 완료, 중단 · 22/40).
  - 그 아래 고른 학습: 진행 중이면 에폭 막대, 검증 mAP50-95, 최고 에폭, 지난·남은 시간, 검증 곡선. 끝났으면 평가 결과(mAP50, mAP50-95, 정밀도·재현율, 추론 ms/장, 중심 오차 중앙값·p95, 놓친 공, 오검출)와 카메라별 표. YOLO26 학습이면 그 아래 "앱 모델로 등록" 버튼, 등록한 뒤에는 파일 이름과 "폴더 열기".
- **학습 환경 설치** (`install.png`): 첫 실행 때 단계별 진행(Python, 가상환경, PyTorch·CUDA 12.8, Ultralytics·COCO 평가, D-FINE·RT-DETRv2 학습 코드, GPU 점검), GPU 정보, 중단.
- **공통**: 설명 문장 없이 라벨·숫자·버튼만 둔다. 상단 막대 오른쪽에 GPU 이름과 메모리를 보인다.

## 학습 프로젝트 폴더

```
<학습 프로젝트>/
├─ boccia-training.json    이름·ID, 내보내기 폴더 목록, 자료별 배정, 학습 기록
├─ data/<분할 지문 8자>/   합친 데이터 정의 (이미지는 복사하지 않음)
│  ├─ yolo/                train.txt·val.txt·test.txt(이미지 절대 경로), data.yaml
│  └─ coco/                train.json·val.json·test.json(file_name이 이미지 절대 경로)
└─ runs/<YYYY-MM-DD-HHMM>-<모델>/
   ├─ config.json          모델, 설정, 쓴 데이터 정의, 환경 버전
   ├─ log.txt, progress.jsonl
   ├─ weights/             best, last
   └─ eval/                predictions.json, metrics.json
```

기본 위치는 `문서\Boccia Training`이고 만들 때 바꿀 수 있다.

## 자료 합치기

- 내보내기 폴더는 `manifest.json`(`boccia-labeler-export-1`)으로 읽는다. 폴더가 옮겨졌거나 없으면 그 행을 "없음"으로 보이고 학습을 막는다.
- 자료(촬영·사진 폴더)는 (프로젝트 ID, 녹화 ID)로 구분한다. 같은 자료가 여러 내보내기에 있으면 하나로 합친다.
- 프레임 키가 같으면 같은 이미지다. 라벨은 가장 나중에 만든 내보내기(`created_at`)의 것을 쓴다. 같은 키인데 이미지 SHA-256이 다르면 상태 막대에 경고한다.
- 키가 달라도 이미지 SHA-256이 같으면 같은 이미지로 보고 한 번만 센다(같은 촬영을 옛 라벨 작업과 프로젝트 폴더에서 따로 내보낸 경우). 라벨은 가장 나중 내보내기의 것을 쓰고, 같은 이미지가 든 자료는 먼저 나온 자료 하나로 합쳐 같은 분할에 둔다. 합친 것은 상태 막대에 경고한다.
- 데이터 정의는 학습을 시작할 때 쓴다. 분할이나 자료, 쓰는 형식이 바뀌면 지문이 바뀌어 새 폴더가 생기고, 학습 기록은 자기가 쓴 데이터 정의를 가리킨다.
- 이미지는 복사하지 않는다(내보내기 한 번이 7~11 GB이고 이 PC의 C: 여유는 35 GB). YOLO는 이미지 절대 경로 목록을 쓰고, Ultralytics가 경로의 `images`를 `labels`로 바꿔 각 내보내기의 라벨을 찾는다. COCO는 `file_name`에 절대 경로를 적는다. D-FINE과 RT-DETR의 로더가 `os.path.join(img_folder, file_name)`을 쓰므로 절대 경로가 그대로 쓰인다(2026-10-14 D-FINE 코드로 확인). COCO 파일과 `dataset.json`은 한글을 `\uXXXX`로 적은 ASCII다. pycocotools가 인코딩 없이 파일을 열어, 한국어 Windows의 기본 Python은 cp949로 읽기 때문이다.

## 분할

- 자료마다 학습·검증·평가 중 하나를 고른다. 자료를 쪼개지 않는다(같은 촬영의 거의 같은 프레임이 학습과 평가에 갈라지면 평가가 부풀려진다).
- 자동 배분은 이미지 수 기준 약 80/10/10이다. 검증과 평가에 각각 그 비율에 가장 가까운 자료 조합을 고르고 나머지를 학습에 둔다. 라벨러에 남겨 둔 분할 코드(`labeler_native.cpp`의 배분안)를 옮겨 쓴다.
- 학습·검증·평가 중 하나라도 비어 있으면 학습을 막는다.

## 학습

| 모델 | 내보내기 | 학습 코드 | 사전 학습 가중치 | 기본 설정 | 바꿀 수 있는 것 |
| --- | --- | --- | --- | --- | --- |
| YOLO26 n·s | YOLO | Ultralytics (pip) | `yolo26n.pt`, `yolo26s.pt` | 40 에폭, 입력 1280, 배치 자동 | 크기, 에폭, 입력 |
| RT-DETRv2-S | COCO 검출 | lyuwenyu/RT-DETR `rtdetrv2_pytorch` (커밋 고정, Apache-2.0) | r18vd COCO | 24 에폭, 입력 1280, 배치 4 | 에폭, 배치 |
| D-FINE-S | COCO 검출 | Peterande/D-FINE (커밋 고정, Apache-2.0) | HGNetV2-S COCO | 24 에폭, 입력 1280, 배치 4 (`tools/train/dfine/dfine_hgnetv2_s_boccia_b4.yml`) | 에폭, 배치 |
| Faster R-CNN | COCO 검출 | torchvision `fasterrcnn_resnet50_fpn_v2` (`tools/train/train_frcnn.py`) | COCO | 12 에폭, 최대 1280, 배치 4 | 에폭, 배치 |

- 기본값은 10월 9일 학습과 같다. RT-DETRv2-S는 처음 학습하는 모델이라 같은 계열인 D-FINE-S 설정으로 시작한다.
- 배치 4는 16 GB 기준이다. GPU 메모리가 그보다 작으면 비율대로 줄여 기본값으로 둔다. 메모리가 모자라 학습이 멈추면 그 이유와 함께 "중단"으로 남는다.
- 진행: 작업 프로세스는 에폭이 끝날 때마다 JSON 한 줄(에폭, 손실, 검증 mAP50-95, 걸린 시간)을 표준 출력에 쓰고, 앱이 그 줄로 막대·곡선·남은 시간을 그린다. 원래 로그는 `log.txt`에 남긴다.
- 중단하면 프로세스 트리를 끝내고 그 학습을 "중단 · N/M"으로 남긴다. 그때까지의 가중치는 지우지 않고, 대기 중인 다음 학습은 시작하지 않는다. 학습 중에 창을 닫으면 "중단하고 종료"를 묻는다.

## 평가

- 학습이 끝나면 최고 가중치로 평가 세트의 모든 이미지를 예측해 COCO 결과 형식(`eval/predictions.json`)으로 저장한다. 네 모델이 같은 형식을 쓴다.
- 평가 코드는 하나다(Python, pycocotools). 10월 9일 보고서의 정의와 같다(`tools/train/coco_map.py`, `eval_centres_coco.py`).
  - mAP50, mAP50-95
  - 신뢰도 0.25에서 IoU 0.5로 짝지은 정밀도, 재현율, 놓친 공, 오검출
  - 짝지은 공의 상자 중심 거리로 잰 중심 오차 중앙값과 p95(px)
  - 카메라별(`manifest.json`의 camera) 같은 값
  - GPU 추론 시간: 장당 ms, 전후처리 포함, 처음 10장 제외
- 결과는 `eval/metrics.json`에 저장하고, 학습 기록에서 그 학습을 고르면 화면에 나온다.

## 앱 모델 등록 (YOLO26)

- 라벨러·Tracker·이미지 검출기의 검출기(`src/yolo_detector.cpp`)는 YOLO 출력(NMS를 넣은 `[N,K,6]`이나 원시 헤드)만 읽는다. 그래서 등록 버튼은 끝난 YOLO26 학습에만 있다.
- 최고 가중치를 지금 앱이 쓰는 모델과 같은 방식으로 내보낸다: Ultralytics export(`nms=True`, opset 17, 고정 입력), 바이트 입력 변환(`tools/train/onnx_variants.py`와 같음). 파일 셋:
  - `<모델>-<학습 날짜 YYYYMMDD>-1280x960-u8.onnx`: 전체 화면(입력 960×1280). 라벨러 초안, 이미지 검출기, Tracker 전체 검출
  - `<모델>-<날짜>-roi320-u8.onnx`, `<모델>-<날짜>-roi640-u8.onnx`: Tracker 추적 ROI
  - 같은 이름의 다른 파일이 있으면 `-2`, `-3`을 붙인다. 내용이 같은 파일이 이미 있으면 다시 쓰지 않는다.
- 넣는 곳은 앱들이 모델을 찾는 규칙(`src/model_paths.hpp`)에서 처음 있는 `models` 폴더의 `boccia/`다. 배포 폴더에서는 `bin/release/models/boccia`. 그 폴더에 `LICENSE-Ultralytics-AGPL-3.0.txt`가 없으면 함께 넣는다.
- 내보내기는 작업 프로세스가 하고(학습과 같은 대기열, GPU 하나), 결과 화면에 파일 이름과 "폴더 열기"를 보인다. 학습 기록(`boccia-training.json`의 runs, `runs/<…>/config.json`)에 등록한 파일과 시각을 남긴다.
- 등록한 뒤:
  - 라벨러의 새 프로젝트는 가장 최근 전체 화면 모델(ROI·fp16·raw 제외)을 기본으로 고르므로 이 모델이 기본이 된다.
  - 기존 라벨러 프로젝트(프로젝트 `models/`에 복사해 둔 모델), Tracker(설정의 절대 경로), 이미지 검출기(설정의 상대 경로)는 각자 설정에서 새 파일을 고른다.
- 트레이너만 다른 PC에 설치했다면 파일은 그 PC의 공용 폴더에 생긴다. "폴더 열기"로 앱이 있는 PC로 옮긴다.

## 학습 환경

- 배포 폴더 `bin/release/trainer/`(`design/release-layout/DESIGN.md`의 구조를 따름)
  - `boccia_trainer.exe`와 DLL
  - `python/`: 작업 스크립트
  - `vendor/`: RT-DETRv2·D-FINE 학습 코드. 구현할 때의 커밋으로 고정하고 그 해시와 라이선스를 함께 둔다.
  - `uv.exe`: 설치 도구(Astral, MIT/Apache-2.0)
  - `env/`: 설치되는 가상환경
  - `weights/`: 사전 학습 가중치. 처음 쓸 때 내려받는다.
- 첫 실행이거나 `env`의 버전이 앱과 다르면 설치 창을 연다.
  1. uv로 Python 3.12 설치
  2. `env` 만들기
  3. PyTorch·torchvision 설치(CUDA 12.8, download.pytorch.org)
  4. 고정 버전 목록(`requirements.txt`)의 Ultralytics, pycocotools 등 설치
  5. vendor 코드의 의존성 설치
  6. GPU 점검(`torch.cuda`, 이름, 메모리, 드라이버)
  - 내려받는 양은 약 3~4 GB, 설치 뒤 크기는 약 6 GB다.
- 버전은 이 PC에서 돌던 조합(PyTorch 2.11 cu128, Ultralytics 8.4.174)을 기준으로 고정한다.
- NVIDIA GPU가 없거나 드라이버가 CUDA 12.8을 돌리지 못하면 이유를 보이고 학습 버튼을 막는다. 자료 탭은 그대로 쓸 수 있다.

## 앱 구조

| 파일 | 내용 |
| --- | --- |
| `src/trainer_main.cpp` | 창, 실행 옵션, 숨긴 창 점검 |
| `src/trainer_app.cpp/.hpp` | 화면: 시작, 자료, 학습, 설치 창 |
| `src/trainer_project.cpp/.hpp` | 학습 프로젝트 파일, 내보내기 읽기·합치기, 분할, 데이터 정의 쓰기 |
| `src/trainer_runner.cpp/.hpp` | 환경 점검·설치, 학습 대기열, 작업 프로세스(파이프, 작업 개체), 진행 줄 읽기 |
| `src/native_labeler_theme.cpp` | 라벨러와 같은 색·글꼴·대화상자(같이 씀) |
| `trainer/python/` | `train_yolo.py`, `train_detr.py`(RT-DETRv2·D-FINE), `train_frcnn.py`, `evaluate.py`, `export_yolo.py`(앱 모델 등록), `common.py` |
| `trainer/requirements.txt`, `trainer/vendor/` | 고정 버전, RT-DETRv2·D-FINE 코드 |
| `tests/trainer_tests.cpp`, `trainer/python/tests/` | 합치기·분할·데이터 정의, 진행 줄, 평가 계산 |
| `tools/collect_trainer.ps1` | `bin/release/trainer` 배포 |

## 구현 순서

각 단계가 끝나면 빌드, 테스트, 숨긴 창 캡처를 시안과 비교해 보여 드리고 다음 단계로 간다.

1. 학습 프로젝트, 합치기, 분할, 데이터 정의(C++과 테스트). GPU 없이 확인한다.
2. 화면: 시작, 자료, 학습 틀. 가짜 작업으로 진행·결과 화면을 그린다.
3. 작업 프로세스와 진행 줄(C++), YOLO26 작업(Python)
4. 평가 코드(Python)와 결과 화면, 앱 모델 등록(YOLO26)
5. RT-DETRv2·D-FINE·Faster R-CNN 작업
6. 환경 설치(uv, requirements, vendor)와 설치 창
7. 배포 스크립트와 문서

## 확인 방법

- C++ 테스트
  - 합치기: 중복 이미지, 나중 라벨, 없는 폴더
  - 분할: 80/10/10, 자료를 쪼개지 않음, 빈 분할 거부
  - 데이터 정의: YOLO 목록과 COCO 절대 경로
- Python 테스트: 알려진 예측으로 mAP·중심 오차·놓침·오검출 계산, 진행 줄 형식
- 실제 학습: 사용자 작업 프로젝트의 복사본을 분할 없이 내보내 학습 01~06 / 검증 07 / 평가 08·09로 배정한다. 그 데이터로 YOLO26n을 짧게(3 에폭) 학습하고 평가해 10월 9일 연습 학습(3 에폭 검증 mAP50-95 0.973)과 비교한다. 네 모델 모두 1 에폭으로 전 과정이 도는지도 본다.
- 앱 모델 등록: 그 3 에폭 학습을 스크래치의 가짜 배포 폴더(`models/boccia`)에 등록해 세 파일이 생기는지, 이미지 검출기(`--headless`)가 그 모델로 공을 찾는지, 라벨러 새 프로젝트의 기본 모델이 되는지 본다.
- 숨긴 창 캡처를 시안과 비교한다(1280×720, 1440×850, 1920×1080).
- 다른 PC 설치는 이 PC에서 `env`를 지우고 새로 설치해 확인한다.
