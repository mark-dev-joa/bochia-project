# Boccia Trainer 1단계 구현 계획: 학습 프로젝트·자료 합치기·분할·데이터 정의

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 라벨러 내보내기 여러 개를 읽어 합치고, 촬영 단위로 학습·검증·평가를 나누고, 이미지를 복사하지 않는 데이터 정의(YOLO 목록·COCO JSON)를 쓰는 C++ 라이브러리 `trainer_core`와 그 테스트를 만든다. 실제 Ultralytics·pycocotools·D-FINE 로더가 이 정의를 읽는지 확인한다.

**Architecture:** `src/trainer_project.hpp/.cpp` 하나에 내보내기 읽기, 합치기, 분할, 데이터 정의, 프로젝트 파일을 둔다. 의존성은 nlohmann/json과 표준 라이브러리뿐이라 GPU 없이 테스트한다. 화면(2단계)과 학습 실행(3단계)이 이 라이브러리를 쓴다.

**Tech Stack:** C++20(MSVC, `std::filesystem`, `std::format`), nlohmann/json, CMake, 확인용 Python(`C:\boccia-train\.venv`: Ultralytics 8.4.174, pycocotools, D-FINE 코드).

**Spec:** `design/trainer/DESIGN.md`

## 전체 단계와 이 계획의 범위

설계 문서의 구현 순서 7단계 중 1단계다. 단계마다 계획을 따로 쓴다. 뒤 단계는 앞 단계의 코드가 나온 뒤 그 인터페이스에 맞춰 쓴다.

| 단계 | 결과 | 계획 |
| --- | --- | --- |
| 1 | `trainer_core`: 학습 프로젝트 파일, 내보내기 읽기·합치기, 분할, 데이터 정의 + 테스트 + 실제 로더 확인 | 이 문서 |
| 2 | `boccia_trainer` 앱 화면: 시작, 자료 탭, 학습 탭 틀(가짜 작업), 숨긴 창 캡처 | `PLAN-2.md` |
| 3 | 작업 프로세스와 진행 줄(C++), YOLO26 작업(Python), 대기열·중단 | `PLAN-3.md` |
| 4 | 공통 평가 코드(Python)와 결과 화면, 앱 모델 등록(YOLO26) | `PLAN-4.md` |
| 5 | RT-DETRv2·D-FINE·Faster R-CNN 작업 | `PLAN-5.md` |
| 6 | 학습 환경 설치(uv, requirements, vendor)와 설치 창 | `PLAN-6.md` |
| 7 | 배포 스크립트(`bin/release/trainer`)와 문서 | `PLAN-7.md` |

## Global Constraints

- 커밋하지 않는다. 사용자가 요청할 때만 커밋한다. `git add`·`git mv`처럼 인덱스를 바꾸는 명령도 쓰지 않는다(Codex의 커밋 안 된 변경이 같은 저장소에 있다).
- 빌드는 `build-labeler`에서만 한다. `build/`는 건드리지 않는다. `CMakeLists.txt`에는 끝에 트레이너 줄만 더한다.
- 소스 파일은 Write/Edit 도구로 쓴다. Bash heredoc은 `\\`를 `\`로 바꾼다.
- 사용자의 작업 프로젝트(`bin/release/labeler/data/labels/project.json`)와 `Documents/Boccia Projects` 아래 프로젝트는 열지 않는다. 실제 데이터 확인은 스크래치의 라벨러 내보내기 사본으로만 한다.
- 파일 형식 이름: 학습 프로젝트 파일 `boccia-training.json`의 `format`은 `boccia-training-1`, 라벨러 내보내기 `manifest.json`의 `format`은 `boccia-labeler-export-1`.
- 데이터 정의 위치: `<프로젝트>/data/<분할 지문 8자>/yolo/{train,val,test}.txt`, `data.yaml`, `<프로젝트>/data/<지문>/coco/{train,val,test}.json`, 마지막에 `dataset.json`. 이미지는 복사하지 않는다.
- 분할 이름은 `train`, `val`, `test` 세 가지다. 자료(촬영·사진 폴더)의 ID는 `<프로젝트 ID>/<녹화 ID>`, 프레임의 ID는 `<프로젝트 ID>/<프레임 키>`다. 프로젝트 ID가 빈 옛 라벨 작업은 `source_signature`를 대신 쓴다.
- 경로는 UTF-8로 쓴다(`generic_u8string`). 내보내기 폴더 경로에 한글과 빈칸이 들어갈 수 있다.
- 사용자에게 보이는 오류 문장은 한국어, 코드 주석은 영어(저장소 관례)다.
- `<scratch>`는 `C:/Users/PC/AppData/Local/Temp/claude/D--works-bochia/b2570059-eac3-42ee-af79-ab6aeafe57c5/scratchpad`다.

## Review Focus

1. **경로에 한글과 빈칸이 있는 내보내기**: 목록 파일과 JSON이 UTF-8이 아니면 Ultralytics와 pycocotools가 이미지를 못 찾는다. 기대: 그대로 읽힌다. → Task 6 Step 2(한글·빈칸 폴더로 실제 로더 확인).
2. **같은 프레임이 두 내보내기에 있고 라벨이 다를 때**: 기대: YOLO 목록과 COCO 주석 모두 나중 내보내기의 것을 쓴다. → Task 4 Step 1의 `later export gives the labels`.
3. **추가한 내보내기 폴더가 나중에 사라졌을 때**: 기대: 프로젝트 파일은 열리고, 그 폴더를 읽을 때 어떤 폴더인지 알리는 오류가 난다. → Task 1 Step 1(없는 폴더), Task 5 Step 1(프로젝트는 내보내기를 읽지 않고 열림).
4. **확인한 이미지가 없는 자료**(manifest의 items에는 있지만 프레임이 0장): 기대: 분할 대상에서 빠지고 배정이 없어도 학습을 막지 않는다. → Task 3 Step 1.
5. **데이터 정의를 쓰다 중간에 멈춘 폴더**: 기대: `dataset.json`이 없으면 다시 쓰고, 있으면 그대로 쓴다. → Task 4 Step 1.

---

### Task 1: 라이브러리 틀과 내보내기 읽기

**Files:**
- Create: `src/trainer_project.hpp`, `src/trainer_project.cpp`, `tests/trainer_tests.cpp`
- Modify: `CMakeLists.txt` (끝에 트레이너 줄)

**Interfaces:**
- Produces: 이 Task에서 헤더 전체를 쓴다(뒤 Task가 구현을 채운다). `ExportInfo boccia::trainer::readExport(const std::filesystem::path& folder)`.

- [ ] **Step 1: 헤더.** `src/trainer_project.hpp`:

```cpp
#pragma once
// The training project of Boccia Trainer (design/trainer/DESIGN.md): labeler exports read from their manifests, merged
// into one set of images, split by recording, and written as dataset definitions that point at the exported images.
#include <nlohmann/json.hpp>
#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace boccia::trainer {
using Json = nlohmann::json;

struct ExportItem {
    std::string recording, title, kind;
};
struct ExportFrame {
    std::string key, recording, camera, sha256;
    int frame = 0, boxes = 0;
    std::filesystem::path image;   // absolute path of the exported PNG
};
struct ExportInfo {
    std::filesystem::path folder;  // absolute
    std::string createdAt, fingerprint, projectId, projectName;
    bool yolo = false, cocoDetection = false;
    std::vector<ExportItem> items;
    std::vector<ExportFrame> frames;
};
// Reads <folder>/manifest.json of a labeler export (format boccia-labeler-export-1). Throws with a Korean message that
// names the folder when it or its manifest is missing, or when the manifest is of another format.
ExportInfo readExport(const std::filesystem::path& folder);

// One recording or photo folder, the unit a split assigns. Its id is "<project id>/<recording id>".
struct Unit {
    std::string id, title, projectName, kind;
    int images = 0, balls = 0;
    std::vector<std::string> cameras;
    std::vector<std::string> aliases;   // ids of units with the same images (the same recording under another project id), counted here
};
struct MergedFrame {
    std::string identity;          // "<project id>/<frame key>"
    std::string unit;              // the unit it counts in: after a join the first seen unit's id, maybe of another project
    std::string camera, sha256;
    int frame = 0, boxes = 0;
    size_t source = 0;             // index, in the exports given to merge, of the export whose labels are used
    std::filesystem::path image;
};
struct Merged {
    std::vector<Unit> units;         // first seen first, in the order of the exports given
    std::vector<MergedFrame> frames; // sorted by identity
    std::vector<std::string> warnings;
};
// One image per identity and per image hash. When several exports have the same frame, the latest export (created_at) gives
// its labels and names its unit; a different image hash for the same frame is reported in warnings. Units that share an
// image become one unit, named by the first seen, and each join is reported in warnings too.
Merged merge(const std::vector<ExportInfo>& exports);

inline constexpr std::array<const char*, 3> splitNames{"train", "val", "test"};
using Assignment = std::map<std::string, std::string>;   // unit id -> "train" | "val" | "test"
// About 80/10/10 by images. The test set, then the validation set, takes the units whose sum comes nearest 10% of all
// images; the rest is for training. Units are never divided, and units without images are left out. Needs three units
// with images.
Assignment proposeSplit(const std::vector<Unit>& units);
std::array<int, 3> splitImages(const Merged& merged, const Assignment& assignment);   // train, val, test
// Throws unless every unit with images is assigned and train, val and test all have images.
void checkAssignment(const Merged& merged, const Assignment& assignment);

struct Dataset {
    std::filesystem::path folder;  // <project>/data/<fingerprint>
    std::string fingerprint;       // 8 hex characters
    bool yolo = false, coco = false;
};
// Writes yolo/{train,val,test}.txt and yolo/data.yaml when every export used has YOLO labels, coco/{train,val,test}.json
// when every export used has COCO detection, then dataset.json. The images are not copied. The JSON files are ASCII, since
// pycocotools opens them with the default codec. The same exports, split and formats give the same fingerprint; a folder whose
// dataset.json has the same format and hash is reused as it is, any other is written again.
Dataset writeDataset(const std::filesystem::path& projectFolder, const std::vector<ExportInfo>& exports, const Merged& merged,
                     const Assignment& assignment);

struct TrainingProject {
    std::filesystem::path folder;  // absolute
    std::string id, name, createdAt;
    std::vector<std::filesystem::path> exports;   // absolute export folders; an export folder never changes after it is made
    Assignment assignment;
    Json runs = Json::array();
};
TrainingProject createProject(const std::filesystem::path& folder, const std::string& name);
TrainingProject loadProject(const std::filesystem::path& folder);   // does not read the exports
void saveProject(const TrainingProject& project);                   // boccia-training.json, replaced in one step
}
```

- [ ] **Step 2: 실패하는 테스트.** `tests/trainer_tests.cpp`:

```cpp
// Tests of the training project core (design/trainer/DESIGN.md). The exports here are small fakes: the core never
// decodes an image, so the PNG files hold a few bytes.
#include "trainer_project.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

using namespace boccia::trainer;
namespace fs = std::filesystem;

void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
template <class F> void fails(F action, const char* message) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}
// A labeler export with `count` frames per recording on camera-0, one ball each. `salt` changes the image hashes.
fs::path fakeExport(const fs::path& root, const std::string& name, const std::string& created, const std::string& project,
                    const std::vector<std::pair<std::string, int>>& recordings, bool yolo = true, bool coco = true,
                    const std::string& salt = "", double x = .5) {
    const fs::path folder = root / name;
    fs::create_directories(folder / "images"); fs::create_directories(folder / "labels"); fs::create_directories(folder / "annotations");
    Json frames = Json::array(), items = Json::array(), images = Json::array(), annotations = Json::array();
    int imageId = 0;
    for (const auto& [recording, count] : recordings) {
        items.push_back({{"recording", recording}, {"title", "촬영 " + recording}, {"name", recording}, {"kind", "capture"}});
        for (int i = 0; i < count; ++i) {
            const std::string stem = recording + "_camera-0_" + std::to_string(i), file = "images/" + stem + ".png";
            std::ofstream(folder / file, std::ios::binary) << "png";
            if (yolo) std::ofstream(folder / "labels" / (stem + ".txt"), std::ios::binary) << "0 " << x << " 0.5 0.1 0.1\n";
            frames.push_back({{"key", recording + "/camera-0/" + std::to_string(i)}, {"recording", recording}, {"camera", "camera-0"},
                              {"frame", i}, {"file_name", file}, {"sha256", recording + std::to_string(i) + salt}, {"boxes", 1}});
            images.push_back({{"id", ++imageId}, {"file_name", file}, {"width", 1440}, {"height", 1080}, {"camera_id", "camera-0"},
                              {"recording_id", recording}, {"frame_index", i}});
            annotations.push_back({{"id", imageId}, {"image_id", imageId}, {"category_id", 1}, {"bbox", {x * 1440, 20, 30, 30}},
                                   {"area", 900}, {"iscrowd", 0}, {"occluded", false}});
        }
    }
    if (coco) std::ofstream(folder / "annotations/instances_detection.json", std::ios::binary)
                  << Json({{"images", images}, {"annotations", annotations}, {"categories", Json::array({{{"id", 1}, {"name", "boccia_ball"}}})}}).dump();
    std::ofstream(folder / "manifest.json", std::ios::binary)
        << Json({{"format", "boccia-labeler-export-1"}, {"created_at", created}, {"fingerprint", name},
                 {"project", {{"id", project}, {"name", "프로젝트 " + project}, {"source_signature", "signature-" + project}}},
                 {"items", items}, {"formats", {{"yolo", yolo}, {"coco_detection", coco}}}, {"frames", frames}}).dump();
    return folder;
}

void exportTests(const fs::path& root) {
    const auto folder = fakeExport(root, "2026-10-14-0930-aaaa", "2026-10-14T00:30:00Z", "p1", {{"r1", 2}}, true, false);
    const auto info = readExport(folder);
    check(info.folder == fs::absolute(folder).lexically_normal() && info.projectId == "p1" && info.projectName == "프로젝트 p1",
          "an export must give its folder and project");
    check(info.yolo && !info.cocoDetection && info.items.size() == 1 && info.items[0].title == "촬영 r1", "an export must give its formats and items");
    check(info.frames.size() == 2 && info.frames[1].key == "r1/camera-0/1" && info.frames[1].image == info.folder / "images" / "r1_camera-0_1.png",
          "an export must give every frame with the absolute image path");
    fails([&] { readExport(root / u8"없는 내보내기"); }, "a missing export folder must be refused");
    const auto other = root / "not-an-export";
    fs::create_directories(other);
    std::ofstream(other / "manifest.json", std::ios::binary) << Json({{"format", "something-else"}}).dump();
    fails([&] { readExport(other); }, "a manifest of another format must be refused");
    // The legacy label work has no project id; its source signature stands in.
    const auto legacy = fakeExport(root, "legacy", "2026-10-14T00:31:00Z", "", {{"r9", 1}});
    check(readExport(legacy).projectId == "signature-", "an export without a project id must use the source signature");
}

int main() {
    try {
        const auto root = fs::temp_directory_path() / ("boccia-trainer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
        exportTests(root);
        fs::remove_all(root);
        std::cout << "PASS: export manifests\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
```

- [ ] **Step 3: CMake.** `CMakeLists.txt` 끝에 더한다:

```cmake
# Boccia Trainer (design/trainer/DESIGN.md): the training project core and its tests.
add_library(trainer_core STATIC src/trainer_project.cpp)
target_include_directories(trainer_core PUBLIC src "${DEPENDENCY_ROOT}/nlohmann/include")
add_executable(trainer_tests tests/trainer_tests.cpp)
target_link_libraries(trainer_tests PRIVATE trainer_core)
if(MSVC)
  target_compile_options(trainer_core PRIVATE /utf-8 /W4)
  target_compile_options(trainer_tests PRIVATE /utf-8 /W4)
endif()
add_test(NAME trainer_project COMMAND trainer_tests)
```

`src/trainer_project.cpp`는 아직 include 한 줄(`#include "trainer_project.hpp"`)만 둔다.

- [ ] **Step 4: 실패 확인.**
Run: `cmake -S . -B build-labeler` 후 `cmake --build build-labeler --config Release --target trainer_tests`
Expected: `readExport`의 링크 오류(LNK2019, unresolved external symbol).

- [ ] **Step 5: 구현.** `src/trainer_project.cpp`:

```cpp
#include "trainer_project.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>

namespace boccia::trainer {
namespace fs = std::filesystem;
namespace {
std::string utf8(const fs::path& path) { const auto text = path.u8string(); return {text.begin(), text.end()}; }
fs::path fromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
Json readJson(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("파일을 열 수 없습니다: " + utf8(file));
    return Json::parse(input);
}
}

ExportInfo readExport(const fs::path& folder) {
    const fs::path manifestPath = folder / "manifest.json";
    if (!fs::is_regular_file(manifestPath)) throw std::runtime_error("내보내기 폴더가 없거나 내보내기가 아닙니다: " + utf8(folder));
    const Json manifest = readJson(manifestPath);
    if (manifest.value("format", "") != "boccia-labeler-export-1") throw std::runtime_error("라벨러 내보내기 형식이 아닙니다: " + utf8(folder));
    ExportInfo info;
    info.folder = fs::absolute(folder).lexically_normal();
    info.createdAt = manifest.value("created_at", "");
    info.fingerprint = manifest.value("fingerprint", "");
    const Json project = manifest.value("project", Json::object());
    info.projectId = project.value("id", "");
    if (info.projectId.empty()) info.projectId = project.value("source_signature", "");   // the legacy label work
    info.projectName = project.value("name", "");
    const Json formats = manifest.value("formats", Json::object());
    info.yolo = formats.value("yolo", false);
    info.cocoDetection = formats.value("coco_detection", false);
    for (const auto& item : manifest.value("items", Json::array()))
        info.items.push_back({item.value("recording", ""), item.value("title", ""), item.value("kind", "")});
    for (const auto& frame : manifest.value("frames", Json::array())) {
        ExportFrame entry;
        entry.key = frame.at("key").get<std::string>();
        entry.recording = frame.at("recording").get<std::string>();
        entry.camera = frame.value("camera", "");
        entry.sha256 = frame.value("sha256", "");
        entry.frame = frame.value("frame", 0);
        entry.boxes = frame.value("boxes", 0);
        entry.image = (info.folder / fromUtf8(frame.at("file_name").get<std::string>())).lexically_normal();
        info.frames.push_back(std::move(entry));
    }
    return info;
}
}
```

익명 namespace의 도우미는 이 Task가 쓰는 세 개(`utf8`, `fromUtf8`, `readJson`)만 둔다. 쓰지 않는 내부 함수는 /W4에서 C4505 경고가 되므로 `genericUtf8`·`writeText`·`shortHash`는 Task 4, `randomId`·`nowIso`는 Task 5에서 더한다.

- [ ] **Step 6: 통과 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests` 후 `build-labeler/Release/trainer_tests.exe`
Expected: 경고 없이 빌드, `PASS: export manifests`

---

### Task 2: 합치기

**Files:**
- Modify: `src/trainer_project.cpp`, `tests/trainer_tests.cpp`

**Interfaces:**
- Consumes: Task 1의 `readExport`, `ExportInfo`.
- Produces: `Merged boccia::trainer::merge(const std::vector<ExportInfo>& exports)`.

- [ ] **Step 1: 실패하는 테스트.** `tests/trainer_tests.cpp`의 `exportTests` 뒤에 더하고 `main`에서 `exportTests(root);` 다음에 `mergeTests(root);`를 부른다. 출력 줄은 `PASS: export manifests, merge`로 바꾼다.

```cpp
std::string slurp(const fs::path& file) { std::ifstream input(file, std::ios::binary); return {std::istreambuf_iterator<char>(input), {}}; }
// An export held in memory, which merge never opens: one frame per (recording, image hash) pair.
ExportInfo memoryExport(const std::string& created, const std::string& project, const std::vector<std::pair<std::string, std::string>>& frames) {
    ExportInfo info;
    info.createdAt = created; info.projectId = project; info.projectName = "프로젝트 " + project;
    for (const auto& [recording, hash] : frames) {
        if (std::none_of(info.items.begin(), info.items.end(), [&](const ExportItem& item) { return item.recording == recording; }))
            info.items.push_back({recording, recording, "capture"});
        info.frames.push_back({recording + "/" + hash, recording, "camera-0", hash, 0, 1, {}});
    }
    return info;
}

void mergeTests(const fs::path& root) {
    // B is newer than A and has r2 again, with other image hashes and another title, kind and project name; r3 is only in B.
    const auto a = readExport(fakeExport(root, "merge-a", "2026-10-14T01:00:00Z", "p1", {{"r1", 4}, {"r2", 3}}));
    const auto folderB = fakeExport(root, "merge-b", "2026-10-14T02:00:00Z", "p1", {{"r2", 3}, {"r3", 2}}, true, true, "x");
    auto manifestB = Json::parse(slurp(folderB / "manifest.json"));
    manifestB["items"][0]["title"] = "촬영 r2 (다시)"; manifestB["items"][0]["kind"] = "images"; manifestB["project"]["name"] = "프로젝트 p1 (바뀜)";
    std::ofstream(folderB / "manifest.json", std::ios::binary) << manifestB.dump();
    const auto b = readExport(folderB);
    for (const auto& merged : {merge({a, b}), merge({b, a})}) {
        const auto named = std::find_if(merged.units.begin(), merged.units.end(), [](const Unit& unit) { return unit.id == "p1/r2"; });
        check(named != merged.units.end() && named->title == "촬영 r2 (다시)" && named->kind == "images" && named->projectName == "프로젝트 p1 (바뀜)",
              "the newest export must name a unit: its title, kind and project name");
        check(merged.frames.size() == 9, "a frame in two exports must be counted once");
        check(merged.units.size() == 3 && merged.units[0].id.starts_with("p1/r"), "units must be <project>/<recording>, once each");
        const auto newer = std::count_if(merged.frames.begin(), merged.frames.end(),
                                         [](const MergedFrame& frame) { return frame.unit == "p1/r2" && frame.sha256.ends_with("x"); });
        check(newer == 3, "the latest export must give the frames it shares with an older one");
        check(merged.warnings.size() == 3, "a frame whose image hash differs between exports must be reported");
        int images = 0, balls = 0;
        for (const auto& unit : merged.units) { images += unit.images; balls += unit.balls; }
        check(images == 9 && balls == 9, "units must count their images and balls");
        check(std::is_sorted(merged.frames.begin(), merged.frames.end(), [](const MergedFrame& x, const MergedFrame& y) { return x.identity < y.identity; }),
              "frames must be sorted by identity");
    }
    const auto merged = merge({a, b});
    check(merged.units[0].id == "p1/r1" && merged.units[0].title == "촬영 r1" && merged.units[0].projectName == "프로젝트 p1" &&
          merged.units[0].cameras == std::vector<std::string>{"camera-0"}, "a unit must carry its title, project and cameras");
    // Two projects with the same recording id are different units, as long as their images differ.
    const auto c = readExport(fakeExport(root, "merge-c", "2026-10-14T03:00:00Z", "p2", {{"r1", 1}}, true, true, "c"));
    check(merge({a, c}).units.size() == 3, "the same recording id in two projects must be two units");
    // The same recording from the legacy label work (its id is the source signature) has the same images as A, and D is
    // newer: one unit, named by the first seen, with every image counted once and D's labels used.
    const auto d = readExport(fakeExport(root, "merge-d", "2026-10-14T01:30:00Z", "", {{"r1", 4}, {"r2", 3}}));
    const auto joined = merge({a, d});
    check(joined.units.size() == 2 && joined.units[0].id == "p1/r1" && joined.units[1].id == "p1/r2", "units with the same images must be one unit, named by the first seen");
    check(joined.units[0].aliases == std::vector<std::string>{"signature-/r1"}, "a unit must list the ids of the units that joined it");
    check(joined.frames.size() == 7 && joined.units[0].images == 4 && joined.warnings.size() == 2, "an image in two units must be counted once, and the join reported");
    check(std::all_of(joined.frames.begin(), joined.frames.end(), [](const MergedFrame& frame) { return frame.source == 1 && frame.unit.starts_with("p1/"); }),
          "the joined unit must hold the frames of the newer export");
    const auto reversed = merge({d, a});
    check(reversed.units.size() == 2 && reversed.units[0].id == "signature-/r1" && reversed.units[0].aliases == std::vector<std::string>{"p1/r1"},
          "the unit that comes first in the exports given must name the joined unit");
    check(reversed.frames.size() == 7 && std::all_of(reversed.frames.begin(), reversed.frames.end(), [](const MergedFrame& frame) { return frame.source == 0; }),
          "the newer export must give the labels whichever way round the exports come");
    // E has the first two images of A's r1: A's r1 keeps its other two, and counts them with E's.
    const auto e = readExport(fakeExport(root, "merge-e", "2026-10-14T01:40:00Z", "p9", {{"r1", 2}}));
    const auto partial = merge({a, e});
    check(partial.units.size() == 2 && partial.units[0].id == "p1/r1" && partial.units[0].aliases == std::vector<std::string>{"p9/r1"} && partial.units[0].images == 4 &&
          partial.frames.size() == 7, "units that share some images must be one unit with every image once");
    check(partial.warnings == std::vector<std::string>{"같은 이미지가 있는 자료를 하나로 셉니다: 촬영 r1 ← 촬영 r1 (프로젝트 p9)"}, "a join must be reported once, naming both units");
    // Within one export the first frame by identity keeps an image that two recordings share; a frame without a hash is no image.
    const auto twice = merge({memoryExport("2026-10-14T01:00:00Z", "p", {{"rA", "h1"}, {"rB", "h1"}, {"rB", "h2"}})});
    check(twice.units.size() == 1 && twice.units[0].aliases == std::vector<std::string>{"p/rB"} && twice.frames.size() == 2 && twice.frames[0].identity == "p/rA/h1" &&
          twice.frames[1].identity == "p/rB/h2" && twice.frames[1].unit == "p/rA", "the first frame by identity must keep an image that two recordings of one export share");
    const auto blank = merge({memoryExport("2026-10-14T01:00:00Z", "p", {{"rA", ""}, {"rB", ""}})});
    check(blank.units.size() == 2 && blank.frames.size() == 2 && blank.warnings.empty(), "frames without an image hash must not be taken for the same image");
    // A chain: X's image is in Y, and Y's other image is in Z. The three units are one, named by the first seen either way.
    auto x = memoryExport("2026-10-14T01:00:00Z", "px", {{"rX", "h1"}}), y = memoryExport("2026-10-14T02:00:00Z", "py", {{"rY", "h1"}, {"rY", "h2"}}),
         z = memoryExport("2026-10-14T03:00:00Z", "pz", {{"rZ", "h2"}});
    z.projectName.clear();
    const auto chain = merge({x, y, z}), backwards = merge({z, y, x});
    check(chain.units.size() == 1 && chain.units[0].id == "px/rX" && chain.units[0].aliases == std::vector<std::string>{"py/rY", "pz/rZ"} && chain.units[0].images == 2 &&
          chain.frames.size() == 2 && chain.frames[0].unit == "px/rX" && chain.frames[1].unit == "px/rX", "units joined through a chain of shared images must be one unit");
    check(chain.warnings.size() == 2 && chain.warnings[1] == "같은 이미지가 있는 자료를 하나로 셉니다: rX ← rZ (pz/rZ)", "a unit without a project name must be named by its id in the report");
    check(backwards.units.size() == 1 && backwards.units[0].id == "pz/rZ" && backwards.units[0].aliases == std::vector<std::string>{"py/rY", "px/rX"},
          "the aliases of a joined unit must come in their former order");
    // One image in three exports (legacy work before and after a move, and a project): the first seen names the unit, the
    // newest export gives the labels.
    const auto three = merge({memoryExport("2026-10-14T02:00:00Z", "p0", {{"r1", "h"}}), memoryExport("2026-10-14T01:00:00Z", "p1", {{"r1", "h"}}),
                              memoryExport("2026-10-14T05:00:00Z", "p2", {{"r1", "h"}})});
    check(three.units.size() == 1 && three.units[0].id == "p0/r1" && three.units[0].aliases == std::vector<std::string>{"p1/r1", "p2/r1"} &&
          three.units[0].images == 1 && three.frames.size() == 1 && three.frames[0].unit == "p0/r1" && three.frames[0].source == 2,
          "one image in three exports must be one unit, named by the first seen, with the newest export's labels");
    // Joins that meet in a newer middle export: B's image is kept in C, and C's other image in A.
    const auto meet = merge({memoryExport("2026-10-14T03:00:00Z", "pA", {{"rA", "h2"}}), memoryExport("2026-10-14T01:00:00Z", "pB", {{"rB", "h1"}}),
                             memoryExport("2026-10-14T02:00:00Z", "pC", {{"rC", "h1"}, {"rC", "h2"}})});
    check(meet.units.size() == 1 && meet.units[0].id == "pA/rA" && meet.units[0].aliases == std::vector<std::string>{"pB/rB", "pC/rC"} && meet.units[0].images == 2,
          "units joined through a middle export must be one unit, named by the first seen");
}
```

`merge({a, b})`와 `merge({b, a})`에서 각 프레임의 `source`는 그 호출에 준 목록의 순서를 따르므로, 검사는 `sha256` 끝의 `x`로 나중 내보내기를 알아본다.

- [ ] **Step 2: 실패 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests`
Expected: `merge`의 링크 오류.

- [ ] **Step 3: 구현.** `src/trainer_project.cpp`의 `readExport` 뒤에 더한다:

```cpp
Merged merge(const std::vector<ExportInfo>& exports) {
    Merged merged;
    // Oldest first, so a newer export replaces the frames it shares with an older one; age is the position in that order.
    std::vector<size_t> order(exports.size()), age(exports.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return exports[x].createdAt < exports[y].createdAt; });
    for (size_t i = 0; i < order.size(); ++i) age[order[i]] = i;
    // The units are in the order first seen in the exports given; the newest export that has the item names the unit.
    std::map<std::string, size_t> unitIndex;
    for (const auto& info : exports)
        for (const auto& item : info.items)
            if (const std::string id = info.projectId + "/" + item.recording; unitIndex.emplace(id, merged.units.size()).second) merged.units.push_back({id});
    for (const size_t source : order)
        for (const auto& item : exports[source].items) {
            Unit& unit = merged.units[unitIndex.at(exports[source].projectId + "/" + item.recording)];
            unit.title = item.title.empty() ? item.recording : item.title;
            unit.projectName = exports[source].projectName;
            unit.kind = item.kind;
        }
    // One frame per identity.
    std::map<std::string, MergedFrame> frames;
    for (const size_t source : order)
        for (const auto& frame : exports[source].frames) {
            const auto& info = exports[source];
            MergedFrame entry{info.projectId + "/" + frame.key, info.projectId + "/" + frame.recording, frame.camera, frame.sha256,
                              frame.frame, frame.boxes, source, frame.image};
            if (const auto found = frames.find(entry.identity); found != frames.end() && found->second.sha256 != entry.sha256)
                merged.warnings.push_back("같은 프레임의 이미지가 내보내기마다 다릅니다: " + entry.identity);
            frames[entry.identity] = std::move(entry);
        }
    // A frame of a recording no item names has its unit too, so that every frame can be joined to its unit below.
    for (const auto& [identity, frame] : frames)
        if (unitIndex.emplace(frame.unit, merged.units.size()).second) merged.units.push_back({frame.unit, frame.unit, exports[frame.source].projectName, ""});
    // One frame per image: of frames with the same non-empty hash the newest export's stays, and within one export the first
    // by identity (the map is in that order, and only a newer export replaces).
    std::map<std::string, const MergedFrame*> keeper;
    for (const auto& [identity, frame] : frames)
        if (!frame.sha256.empty())
            if (auto [found, added] = keeper.emplace(frame.sha256, &frame); !added && age[frame.source] > age[found->second->source]) found->second = &frame;
    const auto dropped = [&](const MergedFrame& frame) { return !frame.sha256.empty() && keeper.at(frame.sha256) != &frame; };
    // Units with an image in common become one: the first seen stays and the others join it, also through a chain of shared
    // images. parent[i] is the unit i has joined (itself while it stays).
    std::vector<size_t> parent(merged.units.size());
    std::iota(parent.begin(), parent.end(), size_t{0});
    const auto stays = [&](size_t unit) { while (parent[unit] != unit) unit = parent[unit]; return unit; };
    for (const auto& [identity, frame] : frames)
        if (dropped(frame)) {
            const size_t first = stays(unitIndex.at(keeper.at(frame.sha256)->unit)), second = stays(unitIndex.at(frame.unit));
            parent[std::max(first, second)] = std::min(first, second);
        }
    for (size_t i = 0; i < merged.units.size(); ++i)
        if (const size_t joined = stays(i); joined != i) {
            merged.warnings.push_back("같은 이미지가 있는 자료를 하나로 셉니다: " + merged.units[joined].title + " ← " + merged.units[i].title + " (" +
                                      (merged.units[i].projectName.empty() ? merged.units[i].id : merged.units[i].projectName) + ")");
            merged.units[joined].aliases.push_back(merged.units[i].id);
        }
    // Count what is left: the images, balls and cameras of the frames that stay, in the unit that stays.
    for (auto& [identity, frame] : frames) {
        if (dropped(frame)) continue;
        Unit& unit = merged.units[stays(unitIndex.at(frame.unit))];
        frame.unit = unit.id;
        ++unit.images;
        unit.balls += frame.boxes;
        if (std::find(unit.cameras.begin(), unit.cameras.end(), frame.camera) == unit.cameras.end()) unit.cameras.push_back(frame.camera);
        merged.frames.push_back(std::move(frame));
    }
    std::vector<Unit> remaining;
    for (size_t i = 0; i < merged.units.size(); ++i)
        if (stays(i) == i) remaining.push_back(std::move(merged.units[i]));
    merged.units = std::move(remaining);
    return merged;
}
```

- [ ] **Step 4: 통과 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests` 후 `build-labeler/Release/trainer_tests.exe`
Expected: 경고 없이 빌드, `PASS: export manifests, merge`

---

### Task 3: 분할

**Files:**
- Modify: `src/trainer_project.cpp`, `tests/trainer_tests.cpp`

**Interfaces:**
- Consumes: Task 2의 `Merged`, `Unit`.
- Produces: `proposeSplit`, `splitImages`, `checkAssignment`(헤더 그대로).

- [ ] **Step 1: 실패하는 테스트.** `mergeTests` 뒤에 더하고 `main`에서 부른다. 출력 줄은 `PASS: export manifests, merge, split`.

```cpp
Unit unit(const std::string& id, int images) { Unit result; result.id = id; result.title = id; result.images = images; return result; }
void splitTests(const fs::path& root) {
    // The 2026-10-09 data: recordings 01-09 and a photo folder.
    const std::vector<Unit> units{unit("p/01", 612), unit("p/02", 598), unit("p/03", 604), unit("p/04", 588), unit("p/05", 611),
                                  unit("p/06", 608), unit("p/07", 498), unit("p/08", 528), unit("p/09", 522), unit("p/photos", 48),
                                  unit("p/empty", 0)};
    const auto assignment = proposeSplit(units);
    check(assignment.at("p/09") == "test" && assignment.at("p/08") == "val", "test and val must take the units nearest 10% of the images");
    check(std::count_if(assignment.begin(), assignment.end(), [](const auto& entry) { return entry.second == "train"; }) == 8,
          "every other unit with images must be for training");
    check(!assignment.contains("p/empty"), "a unit without images must be left out");
    check(proposeSplit({units.rbegin(), units.rend()}) == assignment, "the proposal must not depend on the order of the units");
    // Small units are combined toward 10%; three large ones still give one unit to each split.
    const auto combined = proposeSplit({unit("a", 900), unit("b", 40), unit("c", 30), unit("d", 30), unit("e", 20)});
    // 10% of 1,020 is 102: the test set takes b (40), then c (70) and d (100); the validation set takes e; a trains.
    check(combined.at("a") == "train" && combined.at("b") == "test" && combined.at("c") == "test" && combined.at("d") == "test" &&
          combined.at("e") == "val", "several small units must be combined to come near 10%");
    const auto three = proposeSplit({unit("x", 100), unit("y", 100), unit("z", 100)});
    check(three.at("x") == "test" && three.at("y") == "val" && three.at("z") == "train", "three units must give one to each split");
    fails([&] { proposeSplit({unit("x", 10), unit("y", 10), unit("none", 0)}); }, "fewer than three units with images must be refused");
    // splitImages and checkAssignment on merged frames.
    const auto merged = merge({readExport(fakeExport(root, "split-a", "2026-10-14T04:00:00Z", "p1", {{"r1", 5}, {"r2", 2}, {"r3", 1}, {"r4", 0}}))});
    Assignment chosen{{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "test"}};
    check(splitImages(merged, chosen) == std::array<int, 3>{5, 2, 1}, "split counts must follow the assignment");
    checkAssignment(merged, chosen);   // r4 has no images and needs no split
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "val"}}); }, "an unassigned unit with images must be refused");
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "train"}, {"p1/r3", "test"}}); }, "an empty validation set must be refused");
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "holdout"}}); }, "an unknown split must be refused");
}
```

- [ ] **Step 2: 실패 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests`
Expected: `proposeSplit` 등의 링크 오류.

- [ ] **Step 3: 구현.** `merge` 뒤에 더한다:

```cpp
Assignment proposeSplit(const std::vector<Unit>& units) {
    std::vector<const Unit*> left;   // units still for training, by id
    int total = 0;
    for (const auto& unit : units)
        if (unit.images > 0) { left.push_back(&unit); total += unit.images; }
    if (left.size() < 3) throw std::runtime_error("학습·검증·평가로 나누려면 이미지가 있는 자료가 3개 이상 필요합니다.");
    std::sort(left.begin(), left.end(), [](const Unit* x, const Unit* y) { return x->id < y->id; });
    Assignment assignment;
    for (const Unit* unit : left) assignment[unit->id] = "train";
    const double goal = total * .1;
    // The test set, then the validation set: add the unit that brings the sum nearest the goal while that gets nearer.
    // The first unit is always taken, and enough units stay behind for the sets still to fill.
    for (const auto& [split, keep] : {std::pair<const char*, size_t>{"test", 2}, std::pair<const char*, size_t>{"val", 1}}) {
        double sum = 0;
        while (left.size() > keep) {
            auto best = left.end();
            double bestGap = 0;
            for (auto it = left.begin(); it != left.end(); ++it)
                if (const double gap = std::abs(sum + (*it)->images - goal); best == left.end() || gap < bestGap) { best = it; bestGap = gap; }
            if (sum > 0 && bestGap >= std::abs(sum - goal)) break;
            assignment[(*best)->id] = split;
            sum += (*best)->images;
            left.erase(best);
        }
    }
    return assignment;
}
std::array<int, 3> splitImages(const Merged& merged, const Assignment& assignment) {
    std::array<int, 3> counts{};
    for (const auto& frame : merged.frames)
        if (const auto found = assignment.find(frame.unit); found != assignment.end())
            for (size_t i = 0; i < splitNames.size(); ++i)
                if (found->second == splitNames[i]) ++counts[i];
    return counts;
}
void checkAssignment(const Merged& merged, const Assignment& assignment) {
    for (const auto& unit : merged.units) {
        if (unit.images == 0) continue;
        const auto found = assignment.find(unit.id);
        if (found == assignment.end() || std::find_if(splitNames.begin(), splitNames.end(), [&](const char* name) { return found->second == name; }) == splitNames.end())
            throw std::runtime_error("학습·검증·평가를 고르지 않은 자료가 있습니다: " + unit.title);
    }
    const auto counts = splitImages(merged, assignment);
    if (counts[0] == 0 || counts[1] == 0 || counts[2] == 0) throw std::runtime_error("학습·검증·평가에 모두 이미지가 있어야 합니다.");
}
```

- [ ] **Step 4: 통과 확인.**
Run: 빌드 후 `build-labeler/Release/trainer_tests.exe`
Expected: 경고 없이 빌드, `PASS: export manifests, merge, split`

---

### Task 4: 데이터 정의 쓰기

**Files:**
- Modify: `src/trainer_project.cpp`, `tests/trainer_tests.cpp`

**Interfaces:**
- Consumes: Task 1~3의 `ExportInfo`, `Merged`, `Assignment`, `checkAssignment`.
- Produces: `Dataset boccia::trainer::writeDataset(projectFolder, exports, merged, assignment)`.

- [ ] **Step 1: 실패하는 테스트.** `splitTests` 뒤에 더하고 `main`에서 부른다. 출력 줄은 `PASS: export manifests, merge, split, dataset`. 도우미 `entries`는 폴더 안 항목 수를 센다(거절한 데이터 정의가 폴더를 남기지 않는지 본다).

```cpp
std::vector<std::string> lines(const fs::path& file) {
    std::vector<std::string> result; std::ifstream input(file, std::ios::binary);
    for (std::string line; std::getline(input, line);) if (!line.empty()) result.push_back(line);
    return result;
}
fs::path fromText(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
auto entries(const fs::path& folder) { return std::distance(fs::directory_iterator(folder), fs::directory_iterator{}); }
void datasetTests(const fs::path& root) {
    // B is newer and relabels r2: its balls sit at x = 0.25 instead of 0.5. The folder name has Korean and a space.
    const auto base = root / u8"내보내기 모음";
    const std::vector<ExportInfo> exports{readExport(fakeExport(base, "ds-a", "2026-10-14T05:00:00Z", "p1", {{"r1", 4}, {"r2", 3}})),
                                          readExport(fakeExport(base, "ds-b", "2026-10-14T06:00:00Z", "p1", {{"r2", 3}, {"r3", 2}}, true, true, "x", .25))};
    const auto merged = merge(exports);
    const Assignment assignment{{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "test"}};
    const auto project = root / u8"학습 프로젝트";
    const auto dataset = writeDataset(project, exports, merged, assignment);
    check(dataset.fingerprint.size() == 8 && dataset.folder == project / "data" / dataset.fingerprint && dataset.yolo && dataset.coco,
          "a dataset must go to data/<fingerprint> with both formats");
    // YOLO: absolute image paths in UTF-8; the labels are found beside them, so r2's come from the newer export.
    const auto val = lines(dataset.folder / "yolo" / "val.txt");
    check(lines(dataset.folder / "yolo" / "train.txt").size() == 4 && val.size() == 3 && lines(dataset.folder / "yolo" / "test.txt").size() == 2,
          "the YOLO lists must follow the split");
    for (const auto& line : val) {
        const auto image = fromText(line);
        check(image.is_absolute() && fs::exists(image) && image.parent_path().parent_path().filename() == "ds-b", "later export gives the labels (YOLO)");
    }
    // No path: line, so Ultralytics looks for the lists beside data.yaml: a project folder that is moved keeps working
    // while its exports stay where they are.
    const auto yaml = slurp(dataset.folder / "yolo" / "data.yaml");
    const auto yamlLines = lines(dataset.folder / "yolo" / "data.yaml");
    check(yaml.find("train: train.txt") != std::string::npos && yaml.find("0: boccia_ball") != std::string::npos &&
          std::none_of(yamlLines.begin(), yamlLines.end(), [](const std::string& line) { return line.starts_with("path:"); }),
          "data.yaml must name the lists and the class, and no path");
    // COCO: absolute file names; r2's annotations come from the newer export (x = 0.25 * 1440 = 360).
    const auto coco = Json::parse(slurp(dataset.folder / "coco" / "val.json"));
    check(coco["images"].size() == 3 && coco["annotations"].size() == 3 && coco["categories"][0]["name"] == "boccia_ball", "the COCO split must hold its images");
    for (const auto& image : coco["images"]) check(fromText(image["file_name"].get<std::string>()).is_absolute() && fs::exists(fromText(image["file_name"].get<std::string>())),
                                                   "a COCO image must name an existing absolute file");
    for (const auto& annotation : coco["annotations"]) check(annotation["bbox"][0].get<double>() == 360., "later export gives the labels (COCO)");
    std::set<int> ids; for (const auto& image : coco["images"]) ids.insert(image["id"].get<int>());
    for (const auto& annotation : coco["annotations"]) check(ids.contains(annotation["image_id"].get<int>()), "COCO annotations must point at the split's images");
    // The JSON that Python reads is ASCII: pycocotools opens a file with the default codec (cp949 on a Korean PC), which
    // cannot decode a Korean folder name. Parsed back, the escaped file_name still names the file.
    for (const char* name : {"coco/train.json", "coco/val.json", "coco/test.json", "dataset.json"}) {
        const auto text = slurp(dataset.folder / name);
        check(std::all_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; }), "the JSON files Python reads must be ASCII");
    }
    const auto firstImage = fromText(Json::parse(slurp(dataset.folder / "coco" / "train.json"))["images"][0]["file_name"].get<std::string>());
    check(firstImage.is_absolute() && fs::exists(firstImage), "an escaped COCO file_name must still name an existing absolute file");
    // dataset.json names its format and the full hash, of which the folder name is the start.
    const auto info = Json::parse(slurp(dataset.folder / "dataset.json"));
    const auto hash = info.value("hash", std::string());
    check(info.value("format", "") == "boccia-dataset-1" && hash.size() == 16 && hash.find_first_not_of("0123456789abcdef") == std::string::npos &&
          hash.starts_with(dataset.fingerprint), "dataset.json must name its format and the full hash");
    for (const auto& source : info.at("exports"))
        check(source.at("folder").get<std::string>().find('\\') == std::string::npos, "dataset.json must write its export folders with forward slashes");
    // The same data gives the same folder, which is reused; a folder without dataset.json is written again.
    const auto written = fs::last_write_time(dataset.folder / "dataset.json");
    check(writeDataset(project, exports, merged, assignment).fingerprint == dataset.fingerprint && fs::last_write_time(dataset.folder / "dataset.json") == written,
          "the same data must reuse its dataset folder");
    fs::remove(dataset.folder / "dataset.json"); fs::remove(dataset.folder / "yolo" / "test.txt");
    writeDataset(project, exports, merged, assignment);
    check(fs::exists(dataset.folder / "yolo" / "test.txt") && fs::exists(dataset.folder / "dataset.json"), "an unfinished dataset folder must be written again");
    // A dataset.json of another hash or format, or one that does not parse, is not a finished dataset of this data: written again.
    auto otherHash = info, otherFormat = info;
    otherHash["hash"] = "0000000000000000"; otherFormat["format"] = "boccia-dataset-0";
    for (const std::string& text : {otherHash.dump(), otherFormat.dump(), std::string("{\"format\": ")}) {
        std::ofstream(dataset.folder / "dataset.json", std::ios::binary | std::ios::trunc) << text;
        fs::remove(dataset.folder / "yolo" / "test.txt");
        writeDataset(project, exports, merged, assignment);
        check(Json::parse(slurp(dataset.folder / "dataset.json")).value("hash", "") == hash && fs::exists(dataset.folder / "yolo" / "test.txt"),
              "a dataset.json of another hash or format, or a damaged one, must be written again");
    }
    // The same frames in fewer formats are another dataset, not the same folder with files missing.
    auto withoutCoco = exports;
    for (auto& exported : withoutCoco) exported.cocoDetection = false;
    const auto fewer = writeDataset(project, withoutCoco, merged, assignment);
    check(fewer.fingerprint != dataset.fingerprint && fewer.yolo && !fewer.coco && !fs::exists(fewer.folder / "coco"),
          "the same frames in other formats must be another dataset folder");
    // Another split is another dataset.
    check(writeDataset(project, exports, merged, {{"p1/r1", "train"}, {"p1/r2", "test"}, {"p1/r3", "val"}}).fingerprint != dataset.fingerprint,
          "another split must give another fingerprint");
    // An export folder that was moved or copied is another place for the same images: the dataset must point at the copies.
    const auto moved = base / u8"옮긴 사본";
    fs::create_directories(moved);
    for (const char* name : {"ds-a", "ds-b"}) fs::copy(base / name, moved / name, fs::copy_options::recursive);
    const std::vector<ExportInfo> copies{readExport(moved / "ds-a"), readExport(moved / "ds-b")};
    const auto relocated = writeDataset(project, copies, merge(copies), assignment);
    check(relocated.fingerprint != dataset.fingerprint, "exports in another folder must give another fingerprint");
    for (const auto& line : lines(relocated.folder / "yolo" / "val.txt"))
        check(fs::exists(fromText(line)) && fromText(line).parent_path().parent_path().parent_path() == moved, "a dataset must name the images where its exports are");
    // An export without COCO detection: no coco folder.
    const std::vector<ExportInfo> yoloOnly{readExport(fakeExport(base, "ds-c", "2026-10-14T07:00:00Z", "p3", {{"r1", 2}, {"r2", 1}, {"r3", 1}}, true, false))};
    const auto partial = writeDataset(project, yoloOnly, merge(yoloOnly), {{"p3/r1", "train"}, {"p3/r2", "val"}, {"p3/r3", "test"}});
    check(partial.yolo && !partial.coco && !fs::exists(partial.folder / "coco"), "a format an export lacks must not be written");
    // Exports with neither format leave nothing to train on: refused before a dataset folder is made.
    const std::vector<ExportInfo> bare{readExport(fakeExport(base, "ds-d", "2026-10-14T08:00:00Z", "p4", {{"r1", 2}, {"r2", 1}, {"r3", 1}}, false, false))};
    const auto folders = entries(project / "data");
    fails([&] { writeDataset(project, bare, merge(bare), {{"p4/r1", "train"}, {"p4/r2", "val"}, {"p4/r3", "test"}}); }, "exports with neither YOLO nor COCO must be refused");
    check(entries(project / "data") == folders, "a refused dataset must not leave a folder");
    fails([&] { writeDataset(project, exports, merged, {{"p1/r1", "train"}}); }, "an incomplete split must be refused before writing");
}
```

한글 폴더 이름은 `u8"…"` 리터럴로 쓴다. `/utf-8`로 컴파일해도 `std::filesystem::path`는 좁은 문자열을 ANSI(CP949)로 읽기 때문이다.

- [ ] **Step 2: 실패 확인.**
Run: 빌드
Expected: `writeDataset`의 링크 오류.

- [ ] **Step 3: 구현.** `checkAssignment` 뒤에 더한다. 이 Task에서 쓰기 시작하는 도우미 셋(`genericUtf8`, `writeText`, `shortHash`)을 함께 둔다:

```cpp
namespace {
std::string genericUtf8(const fs::path& path) { const auto text = path.generic_u8string(); return {text.begin(), text.end()}; }
// Writes beside the target, then replaces it in one step. The stream is closed before it is checked: a write that fails
// on its way to the disk is an error, never a short file put in place.
void writeText(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    const fs::path temporary = file.parent_path() / (file.filename().wstring() + L".tmp");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << text;
        output.close();
        if (!output) {
            std::error_code ignored;
            fs::remove(temporary, ignored);
            throw std::runtime_error("파일을 쓸 수 없습니다: " + utf8(file));
        }
    }
    fs::rename(temporary, file);
}
// FNV-1a, 64 bits: names the dataset folder (its first 8 hex) and, whole, tells whether a finished folder holds the same
// data. Nobody makes collisions on purpose here, so it need not resist them.
std::string shortHash(const std::string& text) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char c : text) { hash ^= c; hash *= 1099511628211ull; }
    return std::format("{:016x}", hash);
}
// The format of what a dataset folder holds. Change it whenever the files written change: a folder written before is then not reused.
constexpr const char* datasetFormat = "boccia-dataset-1";
// A dataset folder is finished when its dataset.json, written last, is of this format and hash. One that does not parse is not.
bool finished(const fs::path& folder, const std::string& hash) {
    if (!fs::is_regular_file(folder / "dataset.json")) return false;
    try {
        const Json written = readJson(folder / "dataset.json");
        return written.value("format", "") == datasetFormat && written.value("hash", "") == hash;
    } catch (const std::exception&) { return false; }
}
}
Dataset writeDataset(const fs::path& projectFolder, const std::vector<ExportInfo>& exports, const Merged& merged, const Assignment& assignment) {
    checkAssignment(merged, assignment);
    std::set<size_t> used;
    for (const auto& frame : merged.frames) used.insert(frame.source);
    Dataset dataset;
    dataset.yolo = std::all_of(used.begin(), used.end(), [&](size_t source) { return exports[source].yolo; });
    dataset.coco = std::all_of(used.begin(), used.end(), [&](size_t source) { return exports[source].cocoDetection; });
    if (!dataset.yolo && !dataset.coco) throw std::runtime_error("YOLO나 COCO 검출 형식이 있는 내보내기가 필요합니다.");
    // What names the folder: the format of the files and which of them are written, then which image, in which split, with whose
    // labels, and where that export is.
    std::string canonical = std::format("{}\nyolo={} coco={}\n", datasetFormat, int(dataset.yolo), int(dataset.coco));
    for (const auto& frame : merged.frames)
        canonical += assignment.at(frame.unit) + '\t' + frame.identity + '\t' + frame.sha256 + '\t' + exports[frame.source].fingerprint + '\t' +
                     genericUtf8(exports[frame.source].folder) + '\n';
    const std::string hash = shortHash(canonical);
    dataset.fingerprint = hash.substr(0, 8);
    dataset.folder = fs::absolute(projectFolder).lexically_normal() / "data" / dataset.fingerprint;
    if (finished(dataset.folder, hash)) return dataset;   // written before, by this format, and finished
    if (dataset.yolo) {
        // Ultralytics finds each label by turning .../images/<name>.png into .../labels/<name>.txt, in the export.
        std::map<std::string, std::string> lists;
        for (const auto& frame : merged.frames) lists[assignment.at(frame.unit)] += genericUtf8(frame.image) + "\n";
        for (const char* split : splitNames) writeText(dataset.folder / "yolo" / (std::string(split) + ".txt"), lists[split]);
        // No path: line, so Ultralytics resolves the lists beside data.yaml: a project folder that is moved keeps working
        // while its exports stay where they are.
        writeText(dataset.folder / "yolo" / "data.yaml", "train: train.txt\nval: val.txt\ntest: test.txt\nnc: 1\nnames:\n  0: boccia_ball\n");
    }
    if (dataset.coco) {
        // Each export's COCO detection file, its images by file name and its annotations by image.
        std::map<size_t, Json> documents;
        std::map<size_t, std::map<std::string, const Json*>> imageByFile;
        std::map<size_t, std::map<int, std::vector<const Json*>>> annotationsByImage;
        for (const size_t source : used) documents[source] = readJson(exports[source].folder / "annotations" / "instances_detection.json");
        for (const auto& [source, document] : documents) {
            for (const auto& image : document.at("images")) imageByFile[source][image.at("file_name").get<std::string>()] = &image;
            for (const auto& annotation : document.at("annotations")) annotationsByImage[source][annotation.at("image_id").get<int>()].push_back(&annotation);
        }
        std::map<std::string, Json> outputs;
        for (const char* split : splitNames)
            outputs[split] = {{"images", Json::array()}, {"annotations", Json::array()},
                              {"categories", Json::array({{{"id", 1}, {"name", "boccia_ball"}, {"supercategory", "ball"}}})}};
        int imageId = 0, annotationId = 0;
        for (const auto& frame : merged.frames) {
            const auto relative = genericUtf8(frame.image.lexically_relative(exports[frame.source].folder));
            const auto found = imageByFile[frame.source].find(relative);
            if (found == imageByFile[frame.source].end()) throw std::runtime_error("COCO 검출 파일에 없는 이미지입니다: " + frame.identity);
            Json& output = outputs[assignment.at(frame.unit)];
            Json image = *found->second;
            image["id"] = ++imageId;
            image["file_name"] = genericUtf8(frame.image);   // absolute: the loaders join it to an image folder, which keeps it as it is
            output["images"].push_back(std::move(image));
            for (const Json* source : annotationsByImage[frame.source][found->second->at("id").get<int>()]) {
                Json annotation = *source;
                annotation["id"] = ++annotationId;
                annotation["image_id"] = imageId;
                output["annotations"].push_back(std::move(annotation));
            }
        }
        // ASCII: pycocotools opens the file with the default codec (cp949 on a Korean PC), which fails on a Korean folder name.
        for (const char* split : splitNames) writeText(dataset.folder / "coco" / (std::string(split) + ".json"), outputs[split].dump(-1, ' ', true));
    }
    // Last, so a folder without it is a write that did not finish.
    const auto counts = splitImages(merged, assignment);
    Json sources = Json::array();
    for (const size_t source : used) sources.push_back({{"folder", genericUtf8(exports[source].folder)}, {"fingerprint", exports[source].fingerprint}});
    const Json document = {{"format", datasetFormat}, {"hash", hash}, {"fingerprint", dataset.fingerprint}, {"yolo", dataset.yolo}, {"coco", dataset.coco},
                           {"images", {{"train", counts[0]}, {"val", counts[1]}, {"test", counts[2]}}}, {"exports", sources}};
    writeText(dataset.folder / "dataset.json", document.dump(2, ' ', true));   // ASCII, like the COCO files
    return dataset;
}
```

- [ ] **Step 4: 통과 확인.**
Run: 빌드 후 `build-labeler/Release/trainer_tests.exe`
Expected: 경고 없이 빌드, `PASS: export manifests, merge, split, dataset`

---

### Task 5: 학습 프로젝트 파일

**Files:**
- Modify: `src/trainer_project.cpp`, `tests/trainer_tests.cpp`

**Interfaces:**
- Produces: `createProject`, `loadProject`, `saveProject`(헤더 그대로). 파일은 `<폴더>/boccia-training.json`:
  `{"format":"boccia-training-1","id":"<32 hex>","name":…,"created_at":"<UTC ISO>","exports":[{"folder":"<절대 경로, UTF-8>"}],"assignment":{"<unit id>":"train|val|test"},"runs":[]}`

- [ ] **Step 1: 실패하는 테스트.** `datasetTests` 뒤에 더하고 `main`에서 부른다. 출력 줄은 `PASS: export manifests, merge, split, dataset, project file`.

```cpp
void projectTests(const fs::path& root) {
    const auto folder = root / u8"프로젝트 파일";
    auto project = createProject(folder, "공 검출 2026-10");
    check(project.id.size() == 32 && project.name == "공 검출 2026-10" && fs::exists(folder / "boccia-training.json"), "a new project must be written at once");
    fails([&] { createProject(folder, "again"); }, "a folder that has a project must be refused");
    project.exports = {root / u8"내보내기 모음" / "ds-a", root / "gone"};   // the second folder does not exist
    project.assignment = {{"p1/r1", "train"}, {"p1/r2", "val"}};
    project.runs.push_back({{"model", "yolo26n"}});
    saveProject(project);
    check(slurp(folder / "boccia-training.json").find('\\') == std::string::npos, "a saved project must write its paths with forward slashes");
    const auto loaded = loadProject(folder);
    check(loaded.id == project.id && loaded.name == project.name && loaded.createdAt == project.createdAt, "a project must keep its identity");
    check(loaded.exports == project.exports && loaded.assignment == project.assignment && loaded.runs == project.runs,
          "a project must keep its exports, split and runs, even an export folder that is gone");
    check(!fs::exists(folder / "boccia-training.json.tmp"), "saving must not leave its temporary file");
    std::ofstream(root / "wrong.json", std::ios::binary) << "{}";
    fs::create_directories(root / "wrong"); fs::copy_file(root / "wrong.json", root / "wrong" / "boccia-training.json");
    fails([&] { loadProject(root / "wrong"); }, "a file of another format must be refused");
    fails([&] { loadProject(root / "nowhere"); }, "a folder without a project must be refused");
}
```

- [ ] **Step 2: 실패 확인.**
Run: 빌드
Expected: `createProject` 등의 링크 오류.

- [ ] **Step 3: 구현.** `writeDataset` 뒤에 더하고, 익명 namespace에 `randomId`·`nowIso`를 더한다:

```cpp
namespace {
std::string randomId() {
    std::random_device device;
    std::string id;
    for (int i = 0; i < 32; ++i) id += "0123456789abcdef"[device() & 15];
    return id;
}
std::string nowIso() { return std::format("{:%Y-%m-%dT%H:%M:%S}Z", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())); }
}
TrainingProject createProject(const fs::path& folder, const std::string& name) {
    if (fs::exists(folder / "boccia-training.json")) throw std::runtime_error("이미 학습 프로젝트가 있는 폴더입니다: " + utf8(folder));
    TrainingProject project;
    project.folder = fs::absolute(folder).lexically_normal();
    project.id = randomId();
    project.name = name;
    project.createdAt = nowIso();
    fs::create_directories(project.folder);
    saveProject(project);
    return project;
}
TrainingProject loadProject(const fs::path& folder) {
    if (!fs::is_regular_file(folder / "boccia-training.json")) throw std::runtime_error("학습 프로젝트 폴더가 아닙니다: " + utf8(folder));
    const Json document = readJson(folder / "boccia-training.json");
    if (document.value("format", "") != "boccia-training-1") throw std::runtime_error("학습 프로젝트 형식이 아닙니다: " + utf8(folder));
    TrainingProject project;
    project.folder = fs::absolute(folder).lexically_normal();
    project.id = document.value("id", "");
    project.name = document.value("name", "");
    project.createdAt = document.value("created_at", "");
    for (const auto& item : document.value("exports", Json::array())) project.exports.push_back(fromUtf8(item.at("folder").get<std::string>()));
    const Json assignment = document.value("assignment", Json::object());   // named: items() must not outlive a temporary
    for (const auto& [unit, split] : assignment.items()) project.assignment[unit] = split.get<std::string>();
    project.runs = document.value("runs", Json::array());
    return project;
}
void saveProject(const TrainingProject& project) {
    Json exports = Json::array();
    for (const auto& folder : project.exports) exports.push_back({{"folder", genericUtf8(folder)}});
    writeText(project.folder / "boccia-training.json", Json({{"format", "boccia-training-1"}, {"id", project.id}, {"name", project.name},
                                                             {"created_at", project.createdAt}, {"exports", exports},
                                                             {"assignment", project.assignment}, {"runs", project.runs}}).dump(2));
}
```

- [ ] **Step 4: 통과 확인.**
Run: 빌드 후 `build-labeler/Release/trainer_tests.exe`, `ctest --test-dir build-labeler -C Release -R trainer --output-on-failure`
Expected: 경고 없이 빌드, `PASS: export manifests, merge, split, dataset, project file`, `100% tests passed`

---

### Task 6: 실제 내보내기와 실제 로더로 확인

**Files:**
- Modify: `tests/trainer_tests.cpp` (`--write` 모드)
- Create (스크래치, 저장소 밖): `<scratch>/trainer-plan/split_export.py`, `<scratch>/trainer-plan/check_loaders.py`

**Interfaces:**
- Consumes: Task 1~5 전부.
- Produces: `trainer_tests.exe --write <프로젝트 폴더> <내보내기 폴더>...`: 내보내기를 읽고 합치고 자동 배분으로 데이터 정의를 쓴 뒤 JSON 한 줄(`fingerprint`, `folder`, `yolo`, `coco`, `images`, `warnings`)을 출력한다.

- [ ] **Step 1: `--write` 모드.** `main`은 인수 없는 모양 그대로 두고, 인수는 `CommandLineToArgvW(GetCommandLineW(), &count)`로 받는다. `/utf-8`로 컴파일해도 `argv`는 ANSI라 한글 경로가 깨지기 때문이다(`#include <windows.h>`, `#include <shellapi.h>`).

```cpp
// --write <project folder> <export folder>...: the dataset definition of real exports, for the loader check (Task 6).
int writeMode(int count, wchar_t** arguments) {
    if (count < 4) throw std::runtime_error("사용법: trainer_tests.exe --write <프로젝트 폴더> <내보내기 폴더>...");
    std::vector<ExportInfo> exports;
    for (int i = 3; i < count; ++i) exports.push_back(readExport(arguments[i]));
    const auto merged = merge(exports);
    const auto assignment = proposeSplit(merged.units);
    const auto dataset = writeDataset(arguments[2], exports, merged, assignment);
    const auto folder = dataset.folder.generic_u8string();
    const auto counts = splitImages(merged, assignment);
    std::cout << Json({{"fingerprint", dataset.fingerprint}, {"folder", std::string(folder.begin(), folder.end())}, {"yolo", dataset.yolo},
                       {"coco", dataset.coco}, {"images", {{"train", counts[0]}, {"val", counts[1]}, {"test", counts[2]}}},
                       {"warnings", merged.warnings}}).dump() << "\n";
    return 0;
}
```

`main`(예외는 기존처럼 출력하고 1을 돌려준다):

```cpp
int main() {
    try {
        int count = 0;
        const auto freeArguments = [](wchar_t** list) { LocalFree(list); };
        const std::unique_ptr<wchar_t*[], decltype(freeArguments)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), freeArguments);
        if (count >= 2 && std::wstring(arguments[1]) == L"--write") return writeMode(count, arguments.get());
        const auto root = fs::temp_directory_path() / ("boccia-trainer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
        exportTests(root);
        mergeTests(root);
        splitTests(root);
        datasetTests(root);
        projectTests(root);
        fs::remove_all(root);
        std::cout << "PASS: export manifests, merge, split, dataset, project file\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
```

CMake는 이렇게 바꾼다:

```cmake
target_link_libraries(trainer_tests PRIVATE trainer_core shell32)
target_compile_definitions(trainer_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
```

- [ ] **Step 2: 실제 이미지로 된 내보내기 세 개.** 자료가 세 개 이상 있어야 분할된다. 스크래치의 실제 내보내기(`<scratch>/step3/yolo-project/exports/`의 가장 최근 폴더, 촬영 하나·이미지 47장)를 파일 이름 순서로 세 덩어리로 나눠 녹화 ID가 다른 내보내기 세 개로 만든다. 폴더 이름에 한글과 빈칸을 넣어 경로 처리도 함께 본다. `<scratch>/trainer-plan/split_export.py`(Write 도구로 쓴다):

```python
"""Splits one labeler export into three exports of one recording each, in file order, so the trainer's split has
three units of real images. python split_export.py <export folder> <output folder>"""
import json, pathlib, shutil, sys

source, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
manifest = json.loads((source / "manifest.json").read_text(encoding="utf-8"))
coco = json.loads((source / "annotations/instances_detection.json").read_text(encoding="utf-8"))
frames = sorted(manifest["frames"], key=lambda frame: frame["file_name"])
size = -(-len(frames) // 3)
image_by_file = {image["file_name"]: image for image in coco["images"]}
annotations_by_image = {}
for annotation in coco["annotations"]:
    annotations_by_image.setdefault(annotation["image_id"], []).append(annotation)
for n in range(3):
    recording, folder = f"part{n + 1}", out / f"part-{n + 1}"
    for sub in ("images", "labels", "annotations"):
        (folder / sub).mkdir(parents=True, exist_ok=True)
    new_frames, images, annotations = [], [], []
    for frame in frames[n * size:(n + 1) * size]:
        stem = pathlib.Path(frame["file_name"]).stem
        shutil.copy2(source / frame["file_name"], folder / frame["file_name"])
        shutil.copy2(source / "labels" / f"{stem}.txt", folder / "labels" / f"{stem}.txt")
        camera_and_index = frame["key"].split("/", 1)[1]
        new_frames.append({**frame, "recording": recording, "key": f"{recording}/{camera_and_index}"})
        image = dict(image_by_file[frame["file_name"]])
        old_id, image["id"], image["recording_id"] = image["id"], len(images) + 1, recording
        images.append(image)
        for annotation in annotations_by_image.get(old_id, []):
            annotations.append({**annotation, "id": len(annotations) + 1, "image_id": image["id"]})
    (folder / "annotations/instances_detection.json").write_text(
        json.dumps({**coco, "images": images, "annotations": annotations}), encoding="utf-8")
    part = {**manifest, "fingerprint": f"{manifest['fingerprint'][:56]}{n + 1:08d}",
            "items": [{"recording": recording, "title": f"부분 {n + 1}", "name": recording, "import_id": "", "kind": "capture"}],
            "frames": new_frames, "crops": [], "counts": {"images": len(new_frames), "boxes": len(annotations), "crops": 0}}
    (folder / "manifest.json").write_text(json.dumps(part, ensure_ascii=False), encoding="utf-8")
    print(folder.name, len(new_frames))
```
Run: `python <scratch>/trainer-plan/split_export.py <원본 내보내기> "<scratch>/trainer-plan/내보내기 사본"`
Expected: 세 폴더, 이미지 16·16·15장.

- [ ] **Step 3: 데이터 정의 쓰기.**
Run: `build-labeler/Release/trainer_tests.exe --write "<scratch>/trainer-plan/학습 프로젝트" "<scratch>/trainer-plan/내보내기 사본/part-1" "<scratch>/trainer-plan/내보내기 사본/part-2" "<scratch>/trainer-plan/내보내기 사본/part-3"`
Expected: `{"coco":true,"fingerprint":"…","folder":"…/학습 프로젝트/data/…","images":{"test":15,"train":16,"val":16},"warnings":[],"yolo":true}`

- [ ] **Step 4: 실제 로더.** `<scratch>/trainer-plan/check_loaders.py`(Write 도구로 쓴다):

```python
"""Reads a trainer dataset definition with the loaders training uses: Ultralytics for the YOLO lists, pycocotools and
D-FINE for the COCO files. C:/boccia-train/.venv/Scripts/python.exe check_loaders.py <dataset folder>"""
import os, pathlib, sys

folder = pathlib.Path(sys.argv[1])
from ultralytics.data import YOLODataset
from ultralytics.data.utils import check_det_dataset, img2label_paths

data = check_det_dataset(str(folder / "yolo/data.yaml"))
# data.yaml has no path: line, so Ultralytics resolves each list beside data.yaml.
print("yolo root:", data["path"])
for split in ("train", "val", "test"):
    expected = (folder / f"yolo/{split}.txt").resolve()
    print(f"yolo {split} list:", data[split])
    assert pathlib.Path(data[split]) == expected, f"{split} list {data[split]} is not {expected}"
total = 0
for split in ("train", "val", "test"):
    # The lists hold "/" paths; Ultralytics turns them into os.sep before mapping images to labels (BaseDataset.get_img_files),
    # and img2label_paths only maps os.sep paths, so the check does the same.
    images = [line.strip().replace("/", os.sep) for line in open(data[split], encoding="utf-8") if line.strip()]
    gone = [image for image in images if not os.path.exists(image)]
    missing = [label for label in img2label_paths(images) if not os.path.exists(label)]
    print(f"yolo {split}: {len(images)} images, {len(gone)} images missing, {len(missing)} labels missing")
    total += len(images)
for split in ("train", "val", "test"):
    dataset = YOLODataset(img_path=data[split], data=data, task="detect", imgsz=1280, augment=False)
    print("YOLODataset", split, len(dataset), dataset.labels[0]["bboxes"].shape)

from pycocotools.coco import COCO
for split in ("train", "val", "test"):
    coco = COCO(str(folder / f"coco/{split}.json"))
    images = coco.dataset["images"]
    gone = sum(not os.path.exists(image["file_name"]) for image in images)
    print(f"coco {split}: {len(images)} images, {len(coco.dataset['annotations'])} boxes, {gone} files missing")

sys.path.insert(0, "C:/boccia-train/D-FINE")
from src.data.dataset.coco_dataset import CocoDetection
image, target = CocoDetection(img_folder="C:/does-not-matter", ann_file=str(folder / "coco/train.json"), transforms=None)[0]
print("D-FINE", image.size, len(target["boxes"]), "images", total)
```

Run: `env -u PYTHONUTF8 C:/boccia-train/.venv/Scripts/python.exe -I <scratch>/trainer-plan/check_loaders.py "<--write 결과의 folder>"` (`-X utf8` 없이: 학습 PC의 기본 Python과 같은 cp949 조건)
Expected: 세 로더 모두 오류 없이 읽는다. 목록 세 개는 `data.yaml` 옆의 `yolo/{train,val,test}.txt`로 풀린다. 라벨·이미지 누락 0, 이미지 합 47(`--write` 결과와 같음), D-FINE이 이미지 크기 `(1440, 1080)`과 상자 수를 찍는다(`os.path.join`이 절대 `file_name`을 그대로 씀). Ultralytics는 각 목록의 첫 이미지가 있는 내보내기 폴더에 `labels.cache`를 남긴다. 이것은 Ultralytics의 동작이고 지워도 다시 만든다. 보고서에 적는다.

- [ ] **Step 5: 마무리 확인.**
Run: `ctest --test-dir build-labeler -C Release -R "trainer|labeler_engine|native_labeler" --output-on-failure`
Expected: `100% tests passed`. 스크래치 결과 폴더는 남겨 두고(2단계 화면 확인에 다시 쓴다) 저장소에는 새 파일 셋(`src/trainer_project.hpp`, `src/trainer_project.cpp`, `tests/trainer_tests.cpp`)과 `CMakeLists.txt` 끝의 트레이너 줄만 생긴다.

---

## 실행 기록 (2026-10-14)

여섯 Task, 최종 전체 검토, 그 수정과 확인 검토까지 끝났다(커밋은 하지 않음). 위 코드 블록은 실제로 들어간 코드로 맞췄다. 계획에서 달라진 결정:

- `writeText`는 스트림을 닫은 뒤 확인하고, 실패하면 `.tmp`를 지우고 파일 이름을 담은 한국어 오류를 낸다. 디스크에 덜 쓴 파일이 `dataset.json`·`boccia-training.json` 자리에 들어가지 않게 하려는 것이다.
- 분할 지문은 쓰는 형식 줄(`boccia-dataset-1`)과 형식 플래그로 시작하고, 프레임마다 내보내기 폴더 경로도 담는다. 옮기거나 다시 만든 내보내기가 옛 목록을 다시 쓰지 않는다. `dataset.json`에 형식과 16자리 해시를 적고, 둘 다 맞을 때만 폴더를 다시 쓴다. 쓰는 파일이 바뀌면 형식 이름을 올린다. FNV-1a는 64비트 표준 기준값을 쓴다.
- 쓰는 내보내기에 YOLO도 COCO 검출도 없으면 폴더를 만들기 전에 거절한다.
- `data.yaml`에 `path:`가 없다. Ultralytics가 목록을 `data.yaml` 옆에서 찾으므로 학습 프로젝트 폴더를 통째로 옮겨도 읽힌다(내보내기는 제자리에 있어야 한다).
- COCO 파일과 `dataset.json`은 한글을 `\uXXXX`로 적은 ASCII다. pycocotools가 인코딩 없이 파일을 열어, 학습 PC의 기본 Python(cp949)에서 한글 경로가 든 파일을 읽지 못했다(재현함). `boccia-training.json`은 앱만 읽으므로 UTF-8 그대로다. 경로는 모두 `/`로 적는다.
- 키가 달라도 이미지 SHA-256이 같으면 한 장으로 센다(가장 나중 내보내기의 라벨). 같은 이미지가 든 자료는 먼저 나온 자료 하나로 합치고 `Unit::aliases`에 합친 ID를 남기며 경고한다. 같은 촬영을 옛 라벨 작업(서명이 입력 폴더 절대 경로를 담음)과 프로젝트 폴더에서 따로 내보내면 학습과 평가에 같은 이미지가 갈라질 수 있어서다. 거절하지 않고 합쳐서 자동 배분안이 늘 유효하다.
- 자료의 이름·프로젝트 이름·종류는 가장 나중 내보내기의 것을 쓴다.
- `loadProject`는 `assignment`를 이름 있는 값에 받은 뒤 돈다(C++20에서 임시 객체의 `items()`를 range-for로 돌면 정의되지 않은 동작).
- `--write`는 내보내기 폴더가 없으면 사용법을 찍고 1로 끝나며, `images`(분할별 장수)도 출력한다.
- 빌드는 지정한 대상만 한다. `--clean-first`는 `build-labeler/Release`의 다른 실행 파일까지 지운다.

확인: `trainer_tests` 통과(경고 0). 합치기·재사용 판정의 돌연변이 12개를 테스트가 모두 잡는다. 실제 내보내기 사본 세 개(16·16·15장, 한글·빈칸 폴더)로 쓴 데이터 정의를 기본 설정 Python에서 Ultralytics·pycocotools·D-FINE이 모두 읽었다(누락 0, 47장). ASCII로 바꾸기 전 폴더는 같은 조건에서 pycocotools가 cp949 오류를 낸다.

2단계 이후로 넘긴 것:
- 저장된 배정이 합쳐진 자료의 별칭 ID로 되어 있으면 화면이 `aliases`로 찾아 옮긴다. 대표와 별칭에 다른 배정이 있으면 사람이 고르게 한다(아무거나 고르면 학습·평가 누설이 다시 생긴다).
- 손상된 `manifest.json`·`boccia-training.json`은 nlohmann의 영어 오류가 난다. 화면이 `what()`을 보이기 전에 폴더 이름이 든 한국어로 감싼다.
- 합치기 경고는 프레임마다 나와 많을 수 있다. 상태 막대에서 묶어 보인다.
- 자동 배분은 탐욕법이라 "가장 가까운 조합"이 아닐 때가 있다(사람이 고치는 제안). 자료가 적으면 완전 탐색을 검토한다.
- `INCOMPLETE.txt`가 있는 내보내기 폴더도 지금은 읽는다(라벨러의 내보내기 기록은 건너뜀).
- Ultralytics가 내보내기 폴더에 `labels.cache`를 남긴다. 내보내기가 바뀌었는지 보는 검사를 만들면 이 파일은 뺀다. Ultralytics를 올리면 `check_loaders.py`를 다시 돌린다.
- 테스트 보강: 거절 메시지 문구, `created_at` 형식, 분할의 일부 분기, `--write` 자동 테스트.
