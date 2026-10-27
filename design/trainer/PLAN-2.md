# Boccia Trainer 2단계 구현 계획: 앱 화면(시작·자료·학습 틀)과 가짜 작업

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `boccia_trainer.exe`를 만든다. 라벨러와 같은 모양의 시작 화면(새 학습 프로젝트, 폴더에서 열기, 최근 목록), 자료 탭(내보내기 폴더별 표, 촬영 단위 배정, 자동 배분, 장수·비율 막대, 내보내기 추가), 학습 탭 틀(모델 고르기, 학습 기록, 진행·결과 패널)을 그리고, 학습 탭은 가짜 작업(`FakeJobs`)으로 채운다. 3단계는 같은 인터페이스(`Jobs`)에 실제 작업 프로세스를 끼운다. 화면마다 숨긴 창 캡처를 세 크기로 찍어 시안과 비교한다.

**Architecture:** 라벨러의 테마와 시작 화면 조각을 공용 정적 라이브러리 `app_ui`로 옮기고 두 앱이 함께 링크한다. 화면이 쓰는 계산(내보내기 폴더 찾기, 배정 풀기, 자료 표, 모델 기본값, 진행 문구, 가짜 작업)은 ImGui 없이 `trainer_core`에 두어 `trainer_tests`로 확인한다. 앱(`src/trainer_main.cpp`, `src/trainer_app.hpp/.cpp`)은 그 결과를 그리기만 한다.

**Tech Stack:** C++20(MSVC), Dear ImGui + GLFW + OpenGL 3.3(라벨러와 같은 백엔드), nlohmann/json, OpenCV(캡처 PNG 저장, `native_labeler_model`을 통해), DXGI(GPU 이름·메모리), CMake. Python과 학습 프로세스는 쓰지 않는다(3단계부터).

**Spec:** `design/trainer/DESIGN.md`, 시안 `design/trainer/shots/{data,run,result}.png`, `design/trainer/index.html?screen=data|run|result`, 시작 화면은 라벨러 `design/labeler-v3/shots/welcome.png`·`newproject.png`.

## 전체 단계와 이 계획의 범위

| 단계 | 결과 | 계획 |
| --- | --- | --- |
| 1 | `trainer_core`: 학습 프로젝트 파일, 내보내기 읽기·합치기, 분할, 데이터 정의 + 테스트 | `PLAN-1.md` (완료, bb41d19) |
| 2 | `boccia_trainer` 앱: 공용 화면 라이브러리, 시작 화면, 자료 탭, 학습 탭 틀(가짜 작업), 숨긴 창 캡처 | 이 문서 |
| 3 | 작업 프로세스와 진행 줄(C++), YOLO26 작업(Python), 대기열·중단 — `Jobs`를 구현 | `PLAN-3.md` |
| 4 | 공통 평가 코드와 결과 화면 채우기, 앱 모델 등록(YOLO26) | `PLAN-4.md` |
| 5 | RT-DETRv2·D-FINE·Faster R-CNN 작업 | `PLAN-5.md` |
| 6 | 학습 환경 설치와 설치 창(`install.png`) | `PLAN-6.md` |
| 7 | 배포 스크립트(`bin/release/trainer`)와 문서 | `PLAN-7.md` |

이 단계에 넣지 않는 것: 설치 창(6단계), "앱 모델로 등록" 버튼과 폴더 열기(4단계, 시안 `result.png`에도 아직 없음), 시안 HTML의 작업자 탭(허브가 네 번째 앱으로 맡음, `design/hub`), 배포 폴더 반영(7단계).

## 1단계에서 넘어온 것과 이 계획의 처리

| 넘어온 것(PLAN-1 실행 기록) | 처리 |
| --- | --- |
| 저장된 배정이 합쳐진 자료의 별칭 ID로 되어 있음 | `resolveAssignment`가 대표 ID로 옮긴다. 대표와 별칭의 배정이 다르면 배정하지 않고 `conflicts`로 돌려준다(Task 2) |
| 손상된 `manifest.json`·`boccia-training.json`의 영어 오류 | `readExports`와 앱의 열기가 폴더 이름이 든 한국어로 감싼다(Task 2, Task 4) |
| 합치기 경고가 프레임마다 나옴 | 자료 보기가 종류별 개수로 묶고, 상태 막대에는 개수만, 툴팁에 목록(최대 20줄)(Task 2, Task 5) |
| `INCOMPLETE.txt`가 있는 내보내기 | `exportFoldersIn`이 건너뛰고, 직접 고른 폴더면 한국어 오류(Task 2) |
| 자동 배분이 탐욕법 | 그대로 둔다. 사람이 고치는 제안이고 시안의 숫자도 사람이 고친 배정이다 |

## 허브 수집 폴더 (2026-10-26 사용자 추가)

`D:\Boccia Hub\exports\<작업자>\<YYYY-MM-DD-HHMM-지문>\`은 라벨러 평면 내보내기와 같은 구조다. 2026-10-27에 실제 폴더(`김주년@Joonyeon\2026-10-26-2111-af77368a`, 2,568장)를 읽어 확인했다:

- `manifest.json`의 `format`은 `boccia-labeler-export-1`, `project.id`·`name`·`source_signature`, `items[].recording/title/kind`, `frames[].key/recording/camera/file_name/sha256/boxes`가 모두 있다. 1단계 `readExport`가 그대로 읽는다(남는 키 `counts`, `crops`, `project_revision`, `host_ns`, `propagated`는 무시). **코드 변경 없이 받아들인다.**
- `images/`의 파일은 허브 저장소(`exports\files\<sha256>`)로 가는 하드 링크다. 경로는 내보내기 폴더 안이라 데이터 정의에 문제없다.
- 허브는 `.<이름>.<난수>.part`에 모은 뒤 한 번에 이름을 바꾸므로(`hub/collect.py`), 보이는 폴더는 다 받은 것이다. 같은 이름이 있으면 `-2`, `-3`을 붙인다. 같은 촬영을 여러 번 모으면 자료가 같아 합치기가 한 번만 세고 가장 나중 라벨을 쓴다.
- 새로 필요한 것은 폴더 고르기뿐이다. 사용자가 수집 폴더 하나가 아니라 작업자 폴더나 `exports` 전체를 고를 수 있으므로 `exportFoldersIn`이 두 단계 아래까지 내보내기를 찾는다(`.`으로 시작하는 폴더, `files`, `jobs` 제외). Task 2.

## 결정

1. **공용 화면 라이브러리 `app_ui`를 만든다.** `src/native_labeler_theme.cpp`를 옮기지 않고 CMake에서 라이브러리로 묶고(`add_library(app_ui STATIC src/native_labeler_theme.cpp src/app_shell.cpp)`), 라벨러 시작 화면·프로젝트 버튼·파일 고르기 조각을 `src/app_shell.hpp/.cpp`(namespace `boccia::ui`)로 꺼내 라벨러도 그것을 부른다. 비용: 라벨러 파일 셋(`native_labeler_projects.cpp`, `native_labeler_app.cpp`, `CMakeLists.txt`) 수정. 확인: 라벨러 숨긴 창 캡처가 옮기기 전과 픽셀까지 같다. 테마 헤더가 `MemberState` 때문에 `native_labeler_view.hpp`(OpenCV)를 끌어오므로 `app_ui`는 `native_labeler_model`을 PUBLIC 링크한다. 트레이너도 캡처 PNG를 OpenCV로 쓰므로 추가 부담이 없다. 테마 파일 내용은 바꾸지 않는다(다른 사람의 커밋 안 된 변경이 있음).
2. **분할 색은 시안을 따른다**: 학습 `theme::train`(#5b9dff), 검증 `theme::hold`(#f5b544), 평가 #c084fc. 라벨러 테마의 `val`(#b48cff)·`test`(#ff7eb6)와 다르다. 트레이너 안의 상수(`trainer_app.cpp`의 `splitColors`)로 두고 테마는 바꾸지 않는다.
3. **자료 행의 썸네일은 이 단계에서 색 사각형(44×28)**: 촬영은 회색, 일반 이미지는 녹색 기울기(시안과 같음). 실제 이미지 썸네일은 PNG 디코딩과 텍스처 관리가 필요해 넣지 않는다.
4. **자료가 어느 내보내기 묶음에 보이는지**: 그 자료가 든 내보내기 중 `created_at`이 가장 나중인 것(라벨을 주는 내보내기). 별칭으로 합친 자료도 대표 자료의 묶음에 한 번만 보인다. 묶음 행 오른쪽은 촬영만 있으면 `촬영 N개 · M장`, 일반 이미지만 있으면 `폴더 N개 · M장`, 섞이면 `촬영 N개 · 폴더 K개 · M장`. 행이 하나도 남지 않은 내보내기(모든 자료가 더 나중 내보내기에 있음)도 묶음 행은 보이고 `0장`.
5. **배정 규칙**: 배정이 하나도 없는 상태에서 내보내기를 더해 이미지가 있는 자료가 셋 이상이 되면 자동 배분안을 바로 채운다(셋보다 적으면 `proposeSplit`이 거절하므로 배정 없이 두고 자동 배분 버튼도 꺼진다). 배정이 있는 상태에서 새 자료가 들어오면 배정하지 않은 채 두고(세그먼트 셋 다 꺼짐) 학습을 막는다. "자동 배분"은 언제나 전체를 다시 제안한다. 바꾼 배정은 그때마다 `boccia-training.json`에 저장한다.
6. **내보내기 빼기**: 시안에 없지만, 옮겨지거나 지워진 내보내기를 고칠 방법이 필요하므로 묶음 행에 마우스를 올리면 오른쪽에 "빼기"가 보인다(라벨러 분할 표의 "풀기"와 같은 모양). 확인 대화상자 없이 빼고, 배정은 그 내보내기에만 있던 자료의 것만 지운다.
7. **없는 내보내기**: 묶음 행에 폴더 이름과 경고색 `없음`, 그 아래 행은 없다. 학습 시작 버튼이 꺼진다. 프로젝트는 열린다.
8. **모델 설정은 프로젝트 파일에 저장한다**: `TrainingProject`에 `Json settings`(파일 키 `settings`)를 더한다. 형식 이름은 `boccia-training-1` 그대로(키 추가만, 옛 파일은 빈 객체로 읽음).
9. **배치 기본값**: DESIGN의 "16 GB에 4, 작으면 비율대로". `max(1, floor(4 × 메모리 GB / 16))`, 16 GB 이상은 4. 메모리 GB는 상단 막대에 보이는 반올림한 값(RTX 5060 Ti의 15.9 GiB → 16)이다. YOLO26은 배치 자동(-1, 화면에는 배치 칸 없음).
10. **GPU 표시**: 상단 막대 오른쪽 `● <이름> · <N> GB`. DXGI로 첫 NVIDIA 어댑터의 이름과 `DedicatedVideoMemory`(GiB 반올림)를 읽는다. `hub_client`의 `gpuName()` 옆에 `gpu()`를 더해 둘이 같은 코드를 쓴다. NVIDIA가 없으면 경고색 점과 `NVIDIA GPU 없음`, 학습 시작 버튼이 꺼진다. 정확한 CUDA 점검은 6단계(torch)에서 한다.
11. **가짜 작업은 실행 옵션 `--fake-jobs running|result`로만 켠다.** 옵션이 없으면 작업 원천이 없고 학습 시작 버튼은 툴팁 없이 꺼져 있다(3단계가 실제 작업을 끼우면 켜진다). 가짜 작업은 메모리에만 있고 프로젝트 파일의 `runs`에 쓰지 않는다.
12. **중단한 대기열**: 중단하면 학습 중이던 것은 `중단 · N/M`으로 남고, 아직 시작하지 않은 대기 항목은 목록에서 빠진다(시작하지 않은 학습은 기록이 없다).
13. **카메라 표의 경고색**: 놓침 비율(놓침/공)이 가장 높고 1%를 넘는 카메라 한 줄의 놓침 숫자만 `theme::warn`. 시안의 camera-2(14/679 = 2.1%)가 그렇다.
14. **검증 곡선**: x축은 0~총 에폭, y축은 `min(0.6, floor(최솟값×10)/10)`~1.0, 가로선은 1.0과 그 가운데(0.6이면 0.8) 둘에 숫자를 단다. 마지막 점에 반지름 3.5 원.
15. **진행 숫자의 뜻**: "검증 mAP50-95"는 지금까지의 최고값, "최고 에폭"은 그 에폭, "지난 시간"은 에폭 시간의 합, "남은 시간"은 `약 ` + 에폭 평균 × 남은 에폭. 시안(17/40, 18분, 약 24분)이 이 규칙과 맞는다.
16. **시안 숫자의 어긋남**: 시안의 공 합계 `10,089개`는 행 합(10,189)과 다르다. 캡처는 계산값 `10,189개`를 보인다.

## Global Constraints

- **UI 문구**: 라벨·숫자·버튼만 둔다. 설명 문장, 안내 상자, 기록 문장을 넣지 않는다. 화면 글자는 한국어(모델 이름·형식 이름·카메라 ID 같은 고유 이름은 그대로). 내부 처리 이름이 아니라 사용자가 하는 일로 적는다.
- **입력**: 보이는 창에 합성 입력(SendInput, PostMessage, 자동 클릭·키, computer-use 도구)을 절대 보내지 않는다. 숨긴 창 점검은 `GLFW_VISIBLE=false` 창에서 ImGui 자체 입력 큐(`io.AddMousePosEvent`, `io.AddMouseButtonEvent`, `io.AddKeyEvent`)로만 누른다. 파일 고르기 대화상자는 숨긴 점검에서 열지 않고, 같은 경로를 `--add-export`(끌어 놓기와 같은 함수)로 넣는다.
- **빌드**: `build-labeler`에서만, `cmake --build build-labeler --config Release --target <대상>`으로 지정한 대상만 빌드한다. `--clean-first`, Rebuild, `build/` 사용 금지. 파일을 더한 Task에서만 `cmake -S . -B build-labeler`를 먼저 한 번 돈다.
- **사용자 설정과 프로젝트**: 테스트와 숨긴 점검은 실제 `%LOCALAPPDATA%\Boccia\`(라벨러 `labeler-projects.json`, 트레이너 `trainer-projects.json`)를 읽지도 쓰지도 않는다. 숨긴 창은 최근 목록을 `--recent <파일>`에서 읽기만 하고 아무 데도 쓰지 않는다. 사용자의 학습·라벨 프로젝트(`문서\Boccia Training`, `문서\Boccia Projects`, `C:\Boccia Projects`, `bin/release/labeler/data`)는 열지 않는다. 모든 점검 프로젝트는 `<scratch>` 아래에 만든다. `D:\Boccia Hub\exports`는 읽기만 한다(Task 7에서 `manifest.json`을 읽는 것뿐, 데이터 정의를 쓰지 않음).
- **커밋**: Task마다 커밋하고 푸시하지 않는다. 작업 트리에 다른 사람(Codex)의 커밋 안 된 변경이 많다(`git status`의 ` M`·`??`). `git add -A`, `git add .`, `git commit -a`를 쓰지 않고, 그 Task가 만든 파일만 경로로 더한다. 다른 사람의 변경이 있는 파일(`CMakeLists.txt` 등)은 그 Task의 변경만 인덱스에 올린다:
  ```bash
  mkdir -p <scratch>/index && git show HEAD:CMakeLists.txt > <scratch>/index/CMakeLists.txt   # Bash: PowerShell 파이프는 인코딩을 바꾼다
  # <scratch>/index/CMakeLists.txt에 이 Task의 변경만 Edit 도구로 똑같이 적용한 뒤:
  blob=$(git hash-object -w --path=CMakeLists.txt <scratch>/index/CMakeLists.txt)
  git update-index --cacheinfo "100644,$blob,CMakeLists.txt"
  git diff --cached --stat && git diff --cached CMakeLists.txt   # 이 Task의 파일과 줄만 보여야 한다
  ```
  커밋 메시지는 영어 한 줄 제목 + 본문, 끝에 `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. 라벨러 파일을 고치는 Task 1은 시작 전에 `git status --short src/native_labeler_projects.cpp src/native_labeler_app.cpp src/native_labeler_app.hpp src/native_labeler_main.cpp`가 비어 있는지 보고, 누가 고치고 있으면 멈추고 사용자에게 묻는다.
- **인코딩·줄 끝**: 파일의 인코딩과 줄 끝을 그대로 둔다. `native_labeler_projects.cpp`는 CRLF, `trainer_*`·`CMakeLists.txt`는 LF, 모두 BOM 없는 UTF-8. 새 파일은 LF·BOM 없음. 소스는 Write/Edit 도구로 쓴다(Bash heredoc은 `\\`를 바꿈).
- **캡처를 보여 드리기**: 이 단계가 끝나면(Task 7) 캡처를 링크가 아니라 이미지로 대화에 직접 보여 드리고, 사용자가 본 뒤에 3단계로 간다. Task 4~6에서도 그 Task의 1440×850 캡처를 보여 드린다.
- 사용자에게 보이는 오류 문장은 한국어, 코드 주석은 영어(저장소 관례). 경로는 UTF-8(`generic_u8string`)로 다루고 한글·빈칸·`@`가 든 폴더(`김주년@Joonyeon`)를 그대로 받는다.
- `<scratch>`는 `C:/Users/PC/AppData/Local/Temp/claude/D--works-bochia/b2570059-eac3-42ee-af79-ab6aeafe57c5/scratchpad`, 이 단계의 결과는 `<scratch>/trainer-2/`에 둔다.

## Review Focus

1. **라벨러 회귀**: 시작 화면·프로젝트 버튼·파일 고르기를 `app_ui`로 옮긴 뒤 라벨러가 같은 화면을 그리는가. 기대: 시작 화면, 새 프로젝트 대화상자, 프로젝트를 연 자료 탭 캡처가 옮기기 전과 픽셀이 같다. → Task 1 Step 1·5.
2. **허브 수집 폴더**: 작업자 폴더나 `exports` 전체를 골라도 다 받은 수집 폴더만 들어가고 `.part`·`files`·`jobs`는 빠지는가. 같은 촬영의 두 수집은 한 자료로 보이는가. → Task 2 Step 1(`hub layout`), Task 7 Step 3(실제 폴더).
3. **배정 누설**: 저장된 배정이 별칭 ID로 되어 있거나 대표와 별칭이 다를 때, 아무거나 골라 학습·평가에 같은 이미지가 갈라지지 않는가. 기대: 다르면 배정하지 않음 + 학습 막힘. → Task 2 Step 1(`alias assignment`).
4. **설정 격리**: 숨긴 점검이 실제 최근 목록을 읽거나 쓰지 않는가. → Task 4 Step 4(최근 파일의 수정 시각 전후 비교), Task 7 Step 4.
5. **가짜 작업이 실제 사용에 섞이지 않는가**: `--fake-jobs` 없이 켠 앱에는 학습을 시작할 길이 없고, 가짜 기록이 프로젝트 파일에 남지 않는다. → Task 3 Step 1, Task 6 Step 4.
6. **좁은 창**: 1280×720에서 자료 표와 학습 탭 왼쪽 패널이 잘리지 않고 스크롤되며, 글자가 겹치지 않는다. → Task 7 Step 2.
7. **학습 중 창 닫기**: 가짜 학습이 도는 동안 닫으면 "중단하고 종료"를 묻는다. → Task 6 Step 4(`--self-test close`).

---

### Task 1: 공용 화면 라이브러리 `app_ui`

**Files:**
- Create: `src/app_shell.hpp`, `src/app_shell.cpp`
- Modify: `src/native_labeler_projects.cpp`(옮긴 함수 지우고 `ui::` 호출), `src/native_labeler_app.cpp`(`topBar`의 표시 부분), `CMakeLists.txt`(`app_ui` 대상, `boccia_labeler`의 `native_labeler_theme.cpp` 대신 `app_ui` 링크)

**Interfaces:**
- Produces (`src/app_shell.hpp`, namespace `boccia::ui`):

```cpp
#pragma once
// Pieces of the start screen and top bar that the Labeler and the Trainer share (design/labeler-v3 welcome.png,
// design/trainer). Everything is drawn with the labeler theme.
#include "native_labeler_theme.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace boccia::ui {
// The shell's file dialog. folders picks folders; a filter applies to files only (name, pattern like L"*.onnx").
std::vector<std::filesystem::path> pick(const wchar_t* title, bool folders, bool multiple = false,
                                        const wchar_t* filterName = nullptr, const wchar_t* filterPattern = nullptr);
// A path or name that keeps its end when it does not fit: "…" + the longest tail that fits.
std::string tailFit(const std::string& value, float width, float size, ImFont* font);
std::string whenOpened(int64_t seconds);                         // "오늘 21:16", else "10-14"; "" for 0
// Documents\<name>, or C:\<name> when Documents is kept by OneDrive (2026-10-19). Throws in Korean when Documents is unknown.
std::filesystem::path documentsFolder(const std::wstring& name);
// The ring mark and the app name at the left of the top bar; returns the x after the name.
float brand(ImDrawList* draw, ImVec2 origin, const char* app, ImU32 mark);
// The project button of the top bar (folder chip, bold name, chevron). Returns its width; *clicked on a press.
float projectButton(const std::string& name, const std::string& tooltip, bool enabled, bool* clicked);
struct RecentRow {
    std::string name, path, pill;   // pill "" for none
    ImU32 pillInk = 0, pillFill = 0; // fill 0 draws an outlined pill
    int64_t opened = 0;
};
struct WelcomeSpec {
    const char* app;                 // "Boccia Labeler"
    const char* create;              // "새 프로젝트"
    const char* dropHint;            // "프로젝트 폴더를 끌어 놓아 열기"
    ImU32 mark, markInner;           // the mark's tile and inner ring: accent/0x1b64da (labeler), ok/okFill (trainer)
    bool busy = false; std::string busyLabel;
};
enum class WelcomeAction { None, Create, Open, Recent };
// Draws the whole start page into the current child; on Recent, *recent is the row index.
WelcomeAction welcome(const WelcomeSpec& spec, const std::vector<RecentRow>& rows, int* recent);
// The "만들 폴더" box of a new-project dialog: folder icon, caption, the destination in mono, "—" when empty.
void destinationBox(float width, const std::string& destination);
}
```

- [ ] **Step 1: 옮기기 전 라벨러 캡처(기준).** 라벨러 실행 파일이 최신인지 먼저 빌드한다: `cmake --build build-labeler --config Release --target boccia_labeler`. 그다음 세 장을 찍는다. 최근 목록은 스크래치 파일(`<scratch>/trainer-2/labeler-recent.json`, 이름·경로·`opened`·`targets`·`reviewed`·`legacy`가 다른 세 줄 — 시안 `welcome.png`의 세 줄과 같은 값)을 쓴다. 프로젝트 화면은 라벨러 검증 관례대로 스크래치 사본 프로젝트(`--create-project <scratch>/trainer-2/labeler-copy --project-name "점검"`으로 만든 빈 프로젝트)를 쓴다.

```powershell
$exe = "D:/works/bochia/build-labeler/Release/boccia_labeler.exe"; $out = "<scratch>/trainer-2/labeler-before"
& $exe --smoke-hidden --view welcome --recent <scratch>/trainer-2/labeler-recent.json --capture "$out/welcome.png" | Out-Host
& $exe --smoke-hidden --view new-project --recent <scratch>/trainer-2/labeler-recent.json --capture "$out/new-project.png" | Out-Host
& $exe --smoke-hidden --workspace <scratch>/trainer-2/labeler-copy --view data --capture "$out/data.png" | Out-Host
```
Expected: 세 줄 모두 `PASS: native UI loaded real scene; view rendered without GL errors`, PNG 세 장. 비교 도구 `<scratch>/trainer-2/same-pixels.ps1 <a.png> <b.png>`(System.Drawing으로 크기와 모든 픽셀 비교, 다르면 다른 픽셀 수와 첫 좌표를 찍고 1로 끝남)를 Write 도구로 쓴다.

- [ ] **Step 2: `app_shell` 쓰기.** `native_labeler_projects.cpp`의 익명 namespace에서 `pick`, `tailFit`, `whenOpened`, `defaultProjectLocation`의 몸통을 옮긴다(`defaultProjectLocation()`은 `ui::documentsFolder(L"Boccia Projects")`가 된다. 이미지 필터 기본값 `{L"이미지", L"*.jpg;*.jpeg;*.png;*.bmp;*.tif;*.tiff"}`는 `pick`의 기본 동작으로 그대로 둔다). `welcomePage()`의 그리기(마크·제목·두 버튼·최근 목록·끌어 놓기 줄·바쁨 표시)는 `ui::welcome`으로, `projectControls()`의 버튼 그리기(팝업 내용 제외)는 `ui::projectButton`으로, `topBar()`의 링 마크와 이름은 `ui::brand`로, 새 프로젝트 대화상자의 "만들 폴더" 상자는 `ui::destinationBox`로 옮긴다. 숫자(크기, 간격, 색, 글꼴 크기)는 한 글자도 바꾸지 않는다. 라벨러의 `welcomePage`는 `recentProjects_`를 `RecentRow`로 바꿔(검수 알약 규칙 그대로) `ui::welcome`을 부르고 결과에 따라 `later_`를 둔다. 라벨러 시작 화면의 마크는 `theme::accent` 타일과 `rgb(0x1b64da)` 안쪽 원(지금 값), 상단 막대 링 마크도 `theme::accent`. `pick`은 ImGui 창 안에서만 부른다(소유 창 핸들을 `ImGui::GetWindowViewport()`에서 얻음)는 주석을 헤더에 둔다.

- [ ] **Step 3: CMake.** `boccia_labeler` 소스 목록에서 `src/native_labeler_theme.cpp`를 빼고, 그 앞(줄 190 근처, `native_labeler_model` 다음)에 더한다:

```cmake
# The theme and start-screen pieces the Labeler and the Trainer share (design/trainer/PLAN-2.md decision 1).
add_library(app_ui STATIC src/native_labeler_theme.cpp src/app_shell.cpp)
target_link_libraries(app_ui PUBLIC native_labeler_model imgui ole32 shell32)
target_compile_definitions(app_ui PRIVATE GLFW_INCLUDE_NONE NOMINMAX)
if(MSVC)
  target_compile_options(app_ui PRIVATE /utf-8 /W4)
endif()
```
`boccia_labeler`의 `target_link_libraries`에 `app_ui`를 더한다. `cmake -S . -B build-labeler` 후 `cmake --build build-labeler --config Release --target boccia_labeler native_labeler_tests`.
Expected: 경고 없이 빌드(라벨러는 /W4).

- [ ] **Step 4: 옮김 확인.** 라벨러에 남은 `pick(`·`tailFit(`·`whenOpened(` 호출이 모두 `ui::`로 바뀌었는지 Grep으로 확인한다(`native_labeler_projects.cpp`에서 `^\s*(std::vector<fs::path> pick|std::string tailFit|std::string whenOpened)` 정의 0개).

- [ ] **Step 5: 옮긴 뒤 캡처가 같은지.** Step 1의 세 명령을 `$out = "<scratch>/trainer-2/labeler-after"`로 다시 돌리고 `same-pixels.ps1`로 세 쌍을 비교한다. `ctest --test-dir build-labeler -C Release -R "native_labeler|labeler_engine" --output-on-failure`.
Expected: 세 쌍 모두 `same`, ctest `100% tests passed`. 다르면 다른 픽셀의 좌표로 원인을 찾아 고친다(숫자를 바꾼 곳이 있다는 뜻).

- [ ] **Step 6: 커밋.** `git add src/app_shell.hpp src/app_shell.cpp src/native_labeler_projects.cpp src/native_labeler_app.cpp`(시작 전 깨끗했던 경우), `CMakeLists.txt`는 Global Constraints의 방법으로 이 Task의 줄만. 메시지: `Shared app_ui library: the labeler theme and start-screen pieces both apps use`.

---

### Task 2: 자료 탭이 쓰는 계산 (`trainer_core`)

**Files:**
- Modify: `src/trainer_project.hpp`, `src/trainer_project.cpp`, `tests/trainer_tests.cpp`

**Interfaces:**
- Consumes: 1단계의 `readExport`, `merge`, `proposeSplit`, `splitImages`, `checkAssignment`, `TrainingProject`.
- Produces (헤더 끝, `saveProject` 앞뒤):

```cpp
// The export folders a chosen folder holds: the folder itself when it has manifest.json, else its children that have one,
// else their children (a hub's exports\<worker>\<collect>). Folders starting with "." (a hub collect still arriving),
// "files", "jobs" and folders with INCOMPLETE.txt are skipped. Sorted by path. Throws in Korean naming the folder when
// none is found, or when the chosen folder itself has INCOMPLETE.txt.
std::vector<std::filesystem::path> exportFoldersIn(const std::filesystem::path& chosen);

struct ExportRead {
    std::filesystem::path folder;
    bool ok = false;
    ExportInfo info;              // when ok
    std::string error;            // Korean, names the folder, when not ok
    bool missing = false;         // the folder or its manifest is gone (not a damaged manifest)
};
std::vector<ExportRead> readExports(const std::vector<std::filesystem::path>& folders);   // never throws

struct Resolved {
    Assignment assignment;                  // by the merged units' ids
    std::vector<std::string> conflicts;     // unit ids left unassigned because the unit and its aliases disagreed
};
// A saved assignment on today's units: an alias's split moves to its unit; disagreeing splits leave the unit unassigned.
Resolved resolveAssignment(const Merged& merged, const Assignment& saved);

struct DataRow { std::string unit, title, kind; int cameras = 0, images = 0, balls = 0; std::string split; };   // split "" when unassigned
struct DataGroup {
    std::filesystem::path folder; std::string name, projectName;   // name: the folder's own name
    bool missing = false; std::string error;
    int captures = 0, folders = 0, images = 0;                      // of its rows: kind "capture" and the others
    std::vector<DataRow> rows;
};
struct DataView {
    std::vector<DataGroup> groups;          // in the project's export order
    int exports = 0, images = 0, balls = 0, unassigned = 0, missing = 0;
    std::array<int, 3> split{};             // train, val, test images
    int differentImages = 0, joined = 0;    // counts of the merge warnings by kind
    std::vector<std::string> warnings, conflicts;
    bool yolo = false, coco = false;        // every readable export has the format
    bool ready = false;                     // no missing export, no conflict, checkAssignment passes
};
DataView buildDataView(const std::vector<ExportRead>& reads, const Merged& merged, const Resolved& resolved);
std::array<int, 3> splitPercents(const std::array<int, 3>& images);   // whole percents of the sum; {0,0,0} when empty
```
- `TrainingProject`에 `Json settings = Json::object();`를 더하고 `loadProject`(`value("settings", object)`)와 `saveProject`(키 `settings`, `runs` 앞)에 넣는다.

- [ ] **Step 1: 실패하는 테스트.** `projectTests` 뒤에 `dataViewTests(root)`를 더하고 `main`에서 부른다. 출력 줄은 `PASS: export manifests, merge, split, dataset, project file, data view`. `fakeExport`에 기본값 있는 인수 둘(`const std::string& projectName = ""`(비면 지금처럼 `"프로젝트 " + project`), `const std::vector<int>& balls = {}`(자료별 공 수, 비면 장당 1개 — 장마다 `balls/images`와 나머지를 앞 프레임부터 하나씩))과 자료의 `kind`를 정하는 규칙(`recording`이 `photos`로 시작하면 `"images"`)을 더한다. 테스트(이름은 `check`의 메시지로 구분한다):

```cpp
void dataViewTests(const fs::path& root) {
    // hub layout: exports\<worker>\<collect>, a collect still arriving and the hub's own folders.
    const auto hub = root / "hub" / "exports";
    fakeExport(hub / u8"김주년@Joonyeon", "2026-10-26-2111-af77368a", "2026-10-26T12:28:40.221465+00:00", "p1", {{"r1", 3}});
    fakeExport(hub / u8"김주년@Joonyeon", "2026-10-27-1008-af77368a", "2026-10-27T01:08:32.000000+00:00", "p1", {{"r1", 4}});
    fakeExport(hub / u8"김주년@Joonyeon", ".2026-10-27-1100-af77368a.1a2b3c4d.part", "2026-10-27T02:00:00Z", "p1", {{"r1", 5}});
    fs::create_directories(hub / "files"); fs::create_directories(hub / "jobs");
    const auto unfinished = fakeExport(hub / "other", "2026-10-27-0900-00000000", "2026-10-27T00:00:00Z", "p2", {{"r9", 1}});
    std::ofstream(unfinished / "INCOMPLETE.txt") << "x";
    const auto found = exportFoldersIn(hub);
    check(found.size() == 2 && found[0].filename() == "2026-10-26-2111-af77368a" && found[1].filename() == "2026-10-27-1008-af77368a",
          "hub layout: the finished collects under every worker, without .part, files, jobs or INCOMPLETE");
    check(exportFoldersIn(hub / u8"김주년@Joonyeon").size() == 2 && exportFoldersIn(found[0]) == std::vector<fs::path>{found[0]},
          "a worker folder or one collect must give its collects");
    fails([&] { exportFoldersIn(unfinished); }, "a chosen folder with INCOMPLETE.txt must be refused");
    fails([&] { exportFoldersIn(root / "hub"); }, "a folder with exports three levels down must be refused");   // exports is the child here, collects are grandchildren
    // The same recording collected twice is one unit with the later labels.
    const auto twice = readExports(found);
    const auto twiceMerged = merge({twice[0].info, twice[1].info});
    check(twiceMerged.units.size() == 1 && twiceMerged.frames.size() == 4, "two collects of one recording must be one unit");

    // missing and damaged exports
    const auto damaged = root / "damaged"; fs::create_directories(damaged);
    std::ofstream(damaged / "manifest.json", std::ios::binary) << "{\"format\": ";
    const auto reads = readExports({found[1], root / "gone", damaged});
    check(reads[0].ok && !reads[1].ok && reads[1].missing && !reads[2].ok && !reads[2].missing, "reads must tell a gone export from a damaged one");
    check(reads[2].error.find("manifest.json") != std::string::npos && reads[2].error.find("damaged") != std::string::npos &&
          reads[2].error.find("parse") == std::string::npos, "a damaged manifest must give a Korean error with the folder");

    // alias assignment: a recording exported under two project ids is one unit named by the first seen
    const auto a = readExport(fakeExport(root, "alias-a", "2026-10-14T01:00:00Z", "pa", {{"r1", 2}, {"r2", 2}, {"r3", 2}}));
    const auto b = readExport(fakeExport(root, "alias-b", "2026-10-14T02:00:00Z", "pb", {{"r1", 2}}));   // same hashes as pa/r1
    const auto merged = merge({a, b});
    const auto moved = resolveAssignment(merged, {{"pb/r1", "test"}, {"pa/r2", "val"}, {"pa/r3", "train"}});
    check(moved.assignment.at("pa/r1") == "test" && moved.conflicts.empty(), "an alias's split must move to its unit");
    const auto split = resolveAssignment(merged, {{"pa/r1", "train"}, {"pb/r1", "test"}, {"pa/r2", "val"}, {"pa/r3", "train"}});
    check(!split.assignment.contains("pa/r1") && split.conflicts == std::vector<std::string>{"pa/r1"},
          "alias assignment: disagreeing splits must leave the unit unassigned");

    // the view of the shot (data.png): two exports, nine captures and one photo folder
    const auto stadium = readExport(fakeExport(root, "2026-10-14-0930-1b11865a", "2026-10-14T00:30:00Z", "ps",
        {{"c01", 612}, {"c02", 598}, {"c03", 604}, {"c04", 588}, {"c05", 611}, {"c06", 608}, {"c07", 498}, {"c08", 528}, {"c09", 522}},
        true, true, "", .5, "경기장 테스트", {1180, 1094, 1122, 1086, 1129, 1116, 1252, 1040, 1022}));
    const auto practice = readExport(fakeExport(root, "2026-10-14-1012-7c40e2d1", "2026-10-14T01:12:00Z", "pp", {{"photos", 48}},
        true, true, "", .5, "연습장 사진", {148}));
    const auto shotMerged = merge({stadium, practice});
    Assignment shot; for (const auto& unit : shotMerged.units) shot[unit.id] = "train";
    shot["ps/c07"] = "val"; shot["ps/c08"] = "test"; shot["ps/c09"] = "test";
    std::vector<ExportRead> shotReads{{stadium.folder, true, stadium}, {practice.folder, true, practice}, {root / "gone", false, {}, "없음", true}};
    const auto view = buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, shot));
    check(view.exports == 3 && view.images == 5217 && view.balls == 10189 && view.split == std::array<int, 3>{3669, 498, 1050},
          "the view must count images, balls and splits once");
    check(splitPercents(view.split) == std::array<int, 3>{70, 10, 20}, "the split must show whole percents");
    check(view.groups.size() == 3 && view.groups[0].name == "2026-10-14-0930-1b11865a" && view.groups[0].projectName == "경기장 테스트" &&
          view.groups[0].captures == 9 && view.groups[0].images == 5169 && view.groups[1].folders == 1 && view.groups[1].images == 48,
          "the groups must follow the exports with their counts");
    check(view.groups[0].rows[6].title == "촬영 c07" && view.groups[0].rows[6].split == "val" && view.groups[0].rows[0].images == 612 &&
          view.groups[0].rows[0].balls == 1180 && view.groups[1].rows[0].kind == "images", "the rows must carry title, counts, kind and split");
    check(view.groups[2].missing && view.groups[2].rows.empty() && view.missing == 1 && !view.ready, "a missing export must block training");
    shotReads.pop_back();
    check(buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, shot)).ready, "a full assignment over readable exports is ready");
    Assignment partial = shot; partial.erase("ps/c01");
    const auto open = buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, partial));
    check(open.unassigned == 1 && !open.ready && open.groups[0].rows[0].split.empty(), "an unassigned unit must block training");
    // A unit shown under the newest export that has it.
    const auto later = readExport(fakeExport(root, "later", "2026-10-15T00:00:00Z", "ps", {{"c01", 612}}, true, true, "", .5, "경기장 테스트", {1180}));
    const auto moved2 = merge({stadium, later});
    const auto both = buildDataView({{stadium.folder, true, stadium}, {later.folder, true, later}}, moved2, resolveAssignment(moved2, shot));
    check(both.groups[0].rows.size() == 8 && both.groups[1].rows.size() == 1 && both.groups[1].rows[0].unit == "ps/c01",
          "a unit must be listed under the newest export that has it");

    // settings round trip
    auto project = createProject(root / "settings-project", "설정");
    project.settings = {{"models", {{"yolo26", {{"on", true}, {"epochs", 3}}}}}};
    saveProject(project);
    check(loadProject(project.folder).settings == project.settings, "the model settings must be saved with the project");
}
```

문자열 리터럴은 `/utf-8`이라 그냥 쓴 것이 UTF-8 `std::string`이다. `u8"…"`는 `fs::path`에만 쓴다(C++20에서 `u8` 리터럴은 `std::string`이 되지 않는다). `fakeExport`의 `cameras`: 자료마다 `camera-0`만 쓰는 지금 동작을 두되, 시안 행의 `카메라 3대`를 위해 `recording`이 `c`로 시작하면 프레임을 `camera-0/1/2`에 번갈아 둔다(테스트 `rows[0].cameras == 3`도 더한다).

- [ ] **Step 2: 실패 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests`
Expected: `exportFoldersIn`, `readExports`, `resolveAssignment`, `buildDataView`, `splitPercents` 컴파일 또는 링크 오류.

- [ ] **Step 3: 구현.** 규칙만 적는다(몸통은 1단계 코드 모양을 따른다):
  - `exportFoldersIn`: 고른 폴더에 `manifest.json`이 있으면 그것 하나(INCOMPLETE면 `"내보내기가 끝나지 않은 폴더입니다: <폴더>"`). 없으면 자식 중 `manifest.json`이 있는 폴더, 하나도 없으면 손자. 이름이 `.`로 시작하거나 `files`·`jobs`이면 그 아래로 내려가지 않는다. INCOMPLETE 폴더는 조용히 뺀다. 결과가 비면 `"이 폴더에서 라벨러 내보내기를 찾지 못했습니다: <폴더>"`. 정렬은 `generic_u8string` 순서.
  - `readExports`: 폴더마다 `readExport`를 부르고, `!fs::is_regular_file(manifest)`이면 `missing = true`와 1단계 문구, nlohmann 예외(`Json::exception`)면 `"manifest.json을 읽지 못했습니다: <폴더>"`, 그 밖의 예외는 `what()`.
  - `resolveAssignment`: 대표 ID와 `aliases`의 저장된 배정을 모은다. 값이 하나뿐이면 그 값, 둘 이상이면 배정하지 않고 `conflicts`에 대표 ID(`merged.units` 순서). 저장값이 `train`·`val`·`test`가 아니면 버린다.
  - `buildDataView`: 묶음은 `reads` 순서. 행은 결정 4의 규칙(자료를 가진 내보내기 중 `createdAt`이 가장 나중, 같으면 뒤에 온 것). 행의 `cameras`는 그 자료 프레임의 서로 다른 카메라 수, `images`·`balls`는 `Unit`의 값. `split`은 `resolved.assignment`. `warnings`는 `merged.warnings`를 그대로 두고 `differentImages`(접두 `같은 프레임의 이미지가`)와 `joined`(합친 자료 경고)를 센다. `yolo`/`coco`는 읽힌 내보내기 모두가 그 형식일 때. `ready`는 `missing == 0 && conflicts.empty()`이고 `checkAssignment`가 던지지 않을 때.
  - `splitPercents`: 각 값 × 100 / 합을 반올림.
- [ ] **Step 4: 통과 확인.**
Run: `cmake --build build-labeler --config Release --target trainer_tests` 후 `build-labeler/Release/trainer_tests.exe`
Expected: 경고 없이 빌드, `PASS: export manifests, merge, split, dataset, project file, data view`
- [ ] **Step 5: 커밋.** `git add src/trainer_project.hpp src/trainer_project.cpp tests/trainer_tests.cpp`. 메시지: `Trainer data view: export folders in a hub collect tree, alias-safe assignment, grouped rows and counts`.

---

### Task 3: 작업 인터페이스와 가짜 작업 (`trainer_core`)

**Files:**
- Create: `src/trainer_jobs.hpp`, `src/trainer_jobs.cpp`
- Modify: `tests/trainer_tests.cpp`, `CMakeLists.txt`(`trainer_core`에 `src/trainer_jobs.cpp`)

**Interfaces:**
- Produces (`src/trainer_jobs.hpp`, namespace `boccia::trainer`). 3단계의 실제 작업 프로세스가 같은 `Jobs`를 구현한다:

```cpp
#pragma once
// What the training tab shows and asks (design/trainer/DESIGN.md 학습): the models, a queue of runs, their progress and
// their evaluation. Stage 2 fills it from FakeJobs; stage 3 runs the worker processes behind the same interface.
#include "trainer_project.hpp"
#include <functional>
#include <optional>

namespace boccia::trainer {
struct ModelSpec { const char* id; const char* name; const char* source; bool yolo; int epochs, batch, input; };
// The order of the 새 학습 panel. batch -1: automatic (Ultralytics).
inline constexpr std::array<ModelSpec, 4> modelSpecs{{
    {"yolo26", "YOLO26", "Ultralytics", true, 40, -1, 1280}, {"dfine-s", "D-FINE-S", "D-FINE", false, 24, 4, 1280},
    {"rtdetrv2-s", "RT-DETRv2-S", "RT-DETR", false, 24, 4, 1280}, {"frcnn", "Faster R-CNN", "torchvision", false, 12, 4, 1280}}};
struct ModelChoice { std::string model, size = "n"; bool on = false; int epochs = 0, batch = 0, input = 1280; };
int defaultBatch(int specBatch, double memoryGb);                    // 4 at 16 GB and above, max(1, floor(4*gb/16)) below; -1 stays
std::vector<ModelChoice> defaultChoices(double memoryGb);           // YOLO26 n on, the others off
std::vector<ModelChoice> choicesFrom(const Json& settings, double memoryGb);   // settings["models"][id] over the defaults
Json choicesJson(const std::vector<ModelChoice>& choices);          // {"models": {id: {on, size, epochs, batch, input}}}
std::string runTitle(const ModelChoice& choice);                    // "YOLO26 n · 40 에폭", "D-FINE-S · 24 에폭"

enum class RunState { Waiting, Running, Done, Stopped, Failed };
struct RunSummary { std::string id, started, folder; ModelChoice choice; RunState state = RunState::Waiting; int epoch = 0; std::string reason; };
struct EpochPoint { int epoch = 0; double map5095 = 0, seconds = 0; };
struct CameraEval { std::string camera, kind; int images = 0, balls = 0, missed = 0, falsePositives = 0; double centreMedian = 0; };
struct Evaluation {
    std::string scope; int images = 0, balls = 0;                    // scope "촬영 08·09"
    double map50 = 0, map5095 = 0, precision = 0, recall = 0, msPerImage = 0, centreMedian = 0, centreP95 = 0;
    int missed = 0, falsePositives = 0; std::vector<CameraEval> cameras;
};
struct RunDetail { std::vector<EpochPoint> epochs; std::optional<Evaluation> evaluation; };
std::string startedLabel(const std::string& iso);                   // "2026-10-14T14:02:00" -> "10-14 14:02"
std::string stateLabel(const RunSummary& run);                      // 학습 중 17/40 | 대기 | 완료 | 중단 · 22/40 | 실패
std::string durationLabel(double seconds, bool approximate);        // 18분, 약 24분, 1시간 5분, 1분 미만
struct Progress { int bestEpoch = 0; double bestMap = 0, elapsed = 0, remaining = 0; };
Progress progressOf(const RunSummary& run, const RunDetail& detail); // decision 15
int warnCamera(const Evaluation& evaluation);                       // decision 13, -1 for none

class Jobs {
public:
    virtual ~Jobs() = default;
    virtual std::vector<RunSummary> runs() const = 0;               // newest first
    virtual RunDetail detail(const std::string& id) const = 0;
    virtual bool running() const = 0;
    // Queues the chosen models one after another on the dataset written for this start.
    virtual void start(const std::vector<ModelChoice>& choices, const Dataset& dataset) = 0;
    virtual void stop() = 0;                                         // decision 12
    virtual void tick() = 0;                                         // called once per frame
};
// The sample runs of run.png ("running") and result.png ("result"); start adds runs that advance one epoch every
// epochSeconds of the given clock. Nothing is written anywhere.
class FakeJobs final : public Jobs {
public:
    using Clock = std::function<double()>;                          // seconds
    FakeJobs(const std::string& scenario, Clock clock, double epochSeconds = .05);
    // Jobs overrides …
};
}
```

가짜 자료(Task 6의 캡처가 이 값을 그린다):
- `running`: 기록 넷(새것부터) — `2026-10-14T14:02:00` YOLO26 n 40 에폭 학습 중 17, 같은 시각 D-FINE-S 24 에폭 대기, `2026-10-13T22:40:00` Faster R-CNN 12 에폭 완료, `2026-10-13T21:15:00` YOLO26 s 40 에폭 중단 22. 첫 기록의 `folder`는 `runs/2026-10-14-1402-yolo26n`, 에폭 1~17의 검증 mAP50-95 `.62 .80 .86 .89 .91 .925 .935 .94 .945 .95 .952 .955 .957 .958 .96 .962 .961`, 에폭마다 `1080/17`초.
- `result`: 같은 넷에서 첫째·둘째·셋째가 완료, 넷째는 중단 22. 첫째의 평가: 범위 `촬영 08·09`, 1,050장, 공 2,062개, mAP50 .994, mAP50-95 .920, 정밀도 .998, 재현율 .983, 10.0 ms/장, 중심 오차 .30/.91 px, 놓친 공 28, 오검출 15, 카메라 `camera-0`(컬러) 350/702/6/4/.31, `camera-1`(모노) 350/681/8/5/.29, `camera-2`(모노) 350/679/14/6/.30. 에폭 1~40, 최고 37.

- [ ] **Step 1: 실패하는 테스트.** `jobsTests()`를 더하고 출력 줄 끝에 `, jobs`를 붙인다.

```cpp
void jobsTests() {
    check(defaultBatch(4, 16) == 4 && defaultBatch(4, 15.6) == 3 && defaultBatch(4, 8) == 2 && defaultBatch(4, 2) == 1 && defaultBatch(-1, 8) == -1,
          "the batch must shrink with the GPU memory below 16 GB");
    const auto choices = defaultChoices(16);
    check(choices.size() == 4 && choices[0].on && !choices[1].on && choices[0].epochs == 40 && choices[0].input == 1280 && choices[3].epochs == 12,
          "the defaults must follow DESIGN.md");
    check(runTitle(choices[0]) == "YOLO26 n · 40 에폭" && runTitle(choices[1]) == "D-FINE-S · 24 에폭", "run titles");
    auto edited = choices; edited[1].on = true; edited[1].epochs = 30;
    check(choicesFrom(choicesJson(edited), 16)[1].epochs == 30 && choicesFrom(Json::object(), 8)[1].batch == 2, "choices must round-trip");
    check(startedLabel("2026-10-14T14:02:00") == "10-14 14:02", "started label");
    check(durationLabel(1080, false) == "18분" && durationLabel(1461, true) == "약 24분" && durationLabel(3900, false) == "1시간 5분" &&
          durationLabel(20, false) == "1분 미만", "durations");
    double now = 0; FakeJobs running("running", [&] { return now; });
    const auto runs = running.runs();
    check(runs.size() == 4 && stateLabel(runs[0]) == "학습 중 17/40" && stateLabel(runs[1]) == "대기" && stateLabel(runs[2]) == "완료" &&
          stateLabel(runs[3]) == "중단 · 22/40" && running.running(), "the running sample");
    const auto progress = progressOf(runs[0], running.detail(runs[0].id));
    check(progress.bestEpoch == 16 && progress.bestMap == .962 && durationLabel(progress.elapsed, false) == "18분" &&
          durationLabel(progress.remaining, true) == "약 24분", "progress must follow decision 15");
    FakeJobs result("result", [&] { return now; });
    const auto evaluation = result.detail(result.runs()[0].id).evaluation;
    check(evaluation && evaluation->balls == 2062 && evaluation->cameras.size() == 3 && warnCamera(*evaluation) == 2, "the result sample");
    // start, advance, stop
    FakeJobs fresh("empty", [&] { return now; });
    check(fresh.runs().empty() && !fresh.running(), "an empty scenario has no runs");
    auto two = defaultChoices(16); two[0].epochs = 3; two[1].on = true; two[1].epochs = 2;
    fresh.start({two[0], two[1]}, Dataset{});
    now = .12; fresh.tick();
    check(fresh.runs()[0].choice.model == "yolo26" && fresh.runs()[0].state == RunState::Running && fresh.runs()[0].epoch == 2 &&
          fresh.runs()[1].state == RunState::Waiting, "a started queue must run the first and wait the second");
    fresh.stop();
    check(fresh.runs().size() == 1 && stateLabel(fresh.runs()[0]) == "중단 · 2/3" && !fresh.running(), "stop must keep the run and drop the waiting one");
}
```
(`runs()`는 새것부터라 같은 시각에 시작한 대기열에서는 큐 순서를 지킨다: 먼저 학습할 것이 위.)

- [ ] **Step 2: 실패 확인.** `cmake -S . -B build-labeler` 후 `cmake --build build-labeler --config Release --target trainer_tests`. Expected: `trainer_jobs.hpp`를 찾지 못하는 컴파일 오류.
- [ ] **Step 3: 구현.** CMake: `add_library(trainer_core STATIC src/trainer_project.cpp src/trainer_jobs.cpp)`. `FakeJobs::start`는 시각을 `clock()`으로 잡고 `started`를 지금 지역 시각 ISO로, `id`를 `fake-<n>`으로 둔다. `tick`은 `(clock() - 시작) / epochSeconds`로 에폭을 정하고, 다 돌면 완료로 바꾸고 다음을 시작한다. 가짜 곡선은 `0.6 + 0.36 × (1 - exp(-epoch/3))`.
- [ ] **Step 4: 통과 확인.** `build-labeler/Release/trainer_tests.exe` → `PASS: export manifests, merge, split, dataset, project file, data view, jobs`
- [ ] **Step 5: 커밋.** `git add src/trainer_jobs.hpp src/trainer_jobs.cpp tests/trainer_tests.cpp` + `CMakeLists.txt`의 이 줄만. 메시지: `Trainer jobs interface with the fake runs stage 2 draws`.

---

### Task 4: 앱 틀 — 창, 상단·상태 막대, 시작 화면, 새 학습 프로젝트

**Files:**
- Create: `src/trainer_main.cpp`, `src/trainer_app.hpp`, `src/trainer_app.cpp`
- Modify: `src/hub_client.hpp`, `src/hub_client.cpp`(`gpu()`), `CMakeLists.txt`

**Interfaces:**
- `hub_client.hpp`: `struct Gpu { std::string name; uint64_t memory = 0; bool nvidia = false; }; Gpu gpu();` — `gpuName()`은 `gpu().name`을 돌려준다(동작 같음).
- `src/trainer_app.hpp`:

```cpp
namespace boccia::trainer {
struct Config {
    std::filesystem::path open;          // --project: open at start
    std::filesystem::path recent;        // the recent list; empty: none
    bool rememberRecent = true;          // false in hidden checks: the list is read, never written
    std::string fakeJobs;                // "", "running", "result", "empty"
    hub::Gpu gpu;
};
enum class Tab { Data, Train };
class App {
public:
    explicit App(Config config);
    void tick();
    void draw();                                                    // the whole window, every frame
    void dropped(std::vector<std::filesystem::path> paths);         // GLFW drop: a project on the start screen, exports on 자료
    bool canClose() const;                                          // false while a job runs
    bool idle() const;                                              // no popup is being opened, nothing queued
    const std::string& error() const;
    // hidden checks
    void showForCapture(const std::string& view);                   // welcome | new-project | data | run | result
    bool selfCheckStep(const std::string& which, int step);         // false when done; throws on a failed check
    ImVec2 itemCenter(const std::string& label) const;              // centre of a button drawn last frame, for the input queue
};
}
```

- [ ] **Step 1: 실패하는 점검.** `CMakeLists.txt` 끝(트레이너 줄 뒤)에 대상을 먼저 적고 빌드해 실패를 본다:

```cmake
# The Boccia Trainer app (design/trainer/PLAN-2.md).
add_executable(boccia_trainer WIN32 src/trainer_main.cpp src/trainer_app.cpp assets/icons/training_icon.rc)
target_include_directories(boccia_trainer PRIVATE assets/icons "${CMAKE_BINARY_DIR}")
add_dependencies(boccia_trainer build_info)
target_link_libraries(boccia_trainer PRIVATE trainer_core app_ui hub_client imgui opengl32 shell32 ole32 uuid)
target_compile_definitions(boccia_trainer PRIVATE GLFW_INCLUDE_NONE NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
  target_compile_options(boccia_trainer PRIVATE /utf-8 /W4)
  target_link_options(boccia_trainer PRIVATE /ENTRY:mainCRTStartup)
endif()
add_custom_command(TARGET boccia_trainer POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:opencv_world>" "$<TARGET_FILE_DIR:boccia_trainer>")
add_test(NAME trainer_ui COMMAND boccia_trainer --smoke-hidden --self-test start)
```
Run: `cmake -S . -B build-labeler` 후 `cmake --build build-labeler --config Release --target boccia_trainer`. Expected: 소스 파일 없음 오류. (`assets/icons/training_icon.rc`·`boccia-training.ico`는 이미 작업 트리에 있지만 추적되지 않는 파일이다. 대상이 그 둘에 기대므로 Step 6 커밋에 함께 넣는다. 같은 폴더의 다른 아이콘 파일은 넣지 않는다.)

- [ ] **Step 2: `trainer_main.cpp`.** 라벨러 `native_labeler_main.cpp`의 틀(인수는 `CommandLineToArgvW`, GLFW 3.3 core, `glfwSetWindowSizeLimits(1280, 720)`, 기본 1440×850, `io.IniFilename = nullptr`, `theme::loadFonts(); theme::apply();`, 끌어 놓기 콜백, 캡처는 `glReadPixels` → `cv::flip` → `cv::imwrite`)를 따른다. 옵션:

| 옵션 | 뜻 |
| --- | --- |
| `--version` | 빌드 시각·해시(`build_info.hpp`) |
| `--project <폴더>` | 그 학습 프로젝트를 열고 시작 |
| `--smoke-hidden` | 숨긴 창. 최근 목록을 쓰지 않음(`rememberRecent = false`), `%LOCALAPPDATA%`를 보지 않음 |
| `--recent <파일>` | 최근 목록 파일(숨긴 창에서는 읽기만) |
| `--view welcome\|new-project\|data\|run\|result` | 캡처할 화면. `run`·`result`는 학습 탭을 열고 `--fake-jobs`가 없으면 같은 이름의 가짜 작업을 쓴다 |
| `--fake-jobs running\|result\|empty` | 가짜 작업 |
| `--add-export <폴더>` | 끌어 놓기와 같은 경로로 내보내기 추가(여러 번) |
| `--select-run <번호>` | 학습 기록에서 고른 줄(0부터) |
| `--self-test start\|data\|train\|close` | ImGui 입력 큐로 누르는 점검(Task 4~6) |
| `--fixture <폴더>` | `data`·`train`·`close` 점검의 픽스처(Task 5), 그 안의 프로젝트를 임시 폴더로 복사해 연다 |
| `--capture <png>`, `--width`, `--height`, `--timeout <초>`(기본 30) | 라벨러와 같음 |

숨긴 창이 아닐 때만 `Config::recent = %LOCALAPPDATA%\Boccia\trainer-projects.json`. 숨긴 창은 화면이 자리 잡은 뒤 6프레임 기다려 찍고 `PASS: trainer <view> rendered without GL errors`를 찍는다. 오류·시간 초과는 4로 끝난다.

- [ ] **Step 3: `trainer_app.cpp` — 틀.** 그리기 순서는 라벨러 `Application::draw`와 같다(전체 창, `ItemSpacing 0`, 상단 막대 48, 본문, 상태 막대 28).
  - 상단 막대: `ui::brand(draw, origin, "Boccia Trainer", theme::ok)`(시안의 녹색 링), 프로젝트가 열려 있으면 세로 선 + `ui::projectButton`(메뉴: `새 학습 프로젝트`, `프로젝트 열기`, `최근 프로젝트 ▸`, 구분선, `프로젝트 닫기`) + 탭 `자료`·`학습`(라벨러 탭과 같은 모양: 글자 13.5, 고른 탭은 굵게 + 아래 2 px `accent`). 오른쪽 끝에 GPU: 점(반지름 3.5, NVIDIA면 `ok` 아니면 `warn`) + `NVIDIA GeForce RTX 5060 Ti · 16 GB`(caption, `text2`).
  - 상태 막대: 위 선, 왼쪽 글자(탭마다 Task 5·6이 정함, 시작 화면에서는 빈칸), 오른쪽 폴더 아이콘 + 프로젝트 경로(`ui::tailFit`, 폭의 45%).
  - 시작 화면: `ui::welcome({"Boccia Trainer", "새 학습 프로젝트", "학습 프로젝트 폴더를 끌어 놓아 열기", theme::ok, theme::okFill})`. 최근 줄의 알약은 `내보내기 N개 · 학습 M개`(외곽선). 최근 목록 파일 형식: `[{"path", "name", "opened"(초), "exports", "runs"}]`, 최대 12개, 연 프로젝트가 맨 앞.
  - 새 학습 프로젝트 대화상자(라벨러 `newproject.png`와 같은 모양, 폭 600): `프로젝트 이름`, `저장 위치` + `찾아보기`, `ui::destinationBox`, 오류 줄(경고 아이콘 + 글자), 꼬리 `프로젝트 만들기`(Enter) / `취소`(Esc). 저장 위치 기본값은 `ui::documentsFolder(L"Boccia Training")`. 만들 폴더가 이미 있으면 `"이미 있는 폴더입니다: <경로>"`.
  - 열기: `ui::pick(L"학습 프로젝트 폴더 열기", true)`. `loadProject` 예외는 그대로(1단계 한국어), nlohmann 예외는 `"boccia-training.json을 읽지 못했습니다: <폴더>"`. 오류는 라벨러 `errorOverlay`와 같은 모양으로 상단 막대 아래에 띄운다.
  - 시작 화면에서 끌어 놓은 폴더에 `boccia-training.json`이 있으면 연다. 아니면 오류 `"학습 프로젝트 폴더가 아닙니다: <폴더>"`.
- [ ] **Step 4: 시작 화면 점검.** `--self-test start`: (1) 시작 화면의 `새 학습 프로젝트`를 입력 큐로 눌러 대화상자가 열리는지, (2) 이름 칸에 `io.AddInputCharactersUTF8("점검 프로젝트")`, `Enter` 키 이벤트(숨긴 창의 저장 위치 기본값은 `문서`가 아니라 `<임시 폴더>` — `documentsFolder`를 부르지 않는다), (3) 프로젝트가 열려 상단 막대에 탭 둘이 보이는지(`itemCenter("자료")`가 0이 아님), (4) 프로젝트 폴더에 `boccia-training.json`이 생겼는지. 임시 폴더는 `fs::temp_directory_path()/boccia-trainer-ui-<시각>`이고 끝에 지운다. 출력 `PASS: new training project made and opened from the start screen`.
Run (빌드 후):
```powershell
$t = "D:/works/bochia/build-labeler/Release/boccia_trainer.exe"; $o = "<scratch>/trainer-2/shots"
$recent = "$env:LOCALAPPDATA/Boccia/trainer-projects.json"; $before = if (Test-Path $recent) { (Get-Item $recent).LastWriteTimeUtc } else { "none" }
& $t --smoke-hidden --self-test start | Out-Host
& $t --smoke-hidden --view welcome --recent <scratch>/trainer-2/trainer-recent.json --capture "$o/welcome-1440x850.png" | Out-Host
& $t --smoke-hidden --view new-project --recent <scratch>/trainer-2/trainer-recent.json --capture "$o/new-project-1440x850.png" | Out-Host
$after = if (Test-Path $recent) { (Get-Item $recent).LastWriteTimeUtc } else { "none" }; "recent unchanged: $($before -eq $after)"
```
`trainer-recent.json`은 스크래치에 두 줄(`<scratch>/trainer-2/projects/공 검출 2026-10`, 내보내기 2·학습 4, 오늘; `<scratch>/trainer-2/projects/연습 10-09`, 내보내기 1·학습 0, `10-09`)로 Write 도구로 만든다.
Expected: `PASS: new training project made and opened from the start screen`, `PASS: trainer welcome rendered without GL errors`, `PASS: trainer new-project rendered without GL errors`, `recent unchanged: True`. 두 캡처를 라벨러 `welcome.png`·`newproject.png`와 나란히 보아 모양(마크 위치, 버튼 크기, 목록 줄 높이 62)이 같고 글자만 다른지 확인하고, 1440×850 캡처를 사용자에게 이미지로 보여 드린다.
- [ ] **Step 5: 회귀.** `ctest --test-dir build-labeler -C Release -R "trainer|hub_client|native_labeler" --output-on-failure` → `100% tests passed`.
- [ ] **Step 6: 커밋.** `git add src/trainer_main.cpp src/trainer_app.hpp src/trainer_app.cpp src/hub_client.hpp src/hub_client.cpp assets/icons/training_icon.rc assets/icons/boccia-training.ico` + `CMakeLists.txt`의 이 Task 줄만(`hub_client.*`에 다른 사람의 변경이 있으면 그 파일도 같은 방법). 메시지: `Boccia Trainer window: top and status bars, start screen and new training project`.

---

### Task 5: 자료 탭

**Files:**
- Modify: `src/trainer_app.hpp`, `src/trainer_app.cpp`, `tests/trainer_tests.cpp`(`--write-fixture`)

**Interfaces:**
- Consumes: Task 2의 `exportFoldersIn`, `readExports`, `merge`, `resolveAssignment`, `buildDataView`, `splitPercents`, `proposeSplit`, `saveProject`.
- Produces: `App`의 자료 탭(`dataPage()`), `addExports(std::vector<fs::path>)`, `removeExport(size_t)`, `assign(unit, split)`, `proposeAll()`. 내보내기를 더하거나 빼면 `reload()`가 `readExports` → `merge` → `resolveAssignment` → `buildDataView`를 다시 한다(동기, Task 7에서 시간을 잰다).
- `trainer_tests.exe --write-fixture <폴더>`: 시안 `data.png`와 같은 학습 프로젝트를 만든다 — `<폴더>/exports/2026-10-14-0930-1b11865a`(경기장 테스트, 촬영 01~09, 시안의 장수·공 수, 카메라 셋), `<폴더>/exports/2026-10-14-1012-7c40e2d1`(연습장 사진, 일반 이미지 48장·공 148개), `<폴더>/공 검출 2026-10/boccia-training.json`(두 내보내기, 배정 학습 01~06·사진, 검증 07, 평가 08·09, `settings`는 YOLO26 n과 D-FINE-S를 켠 `choicesJson`), 그리고 내보내기 없는 `<폴더>/빈 프로젝트/`. 이미지는 몇 바이트짜리 가짜다(앱은 이미지를 열지 않는다). 자료 제목은 `촬영 01`~`촬영 09`, `연습장 사진`. 이미 있으면 지우고 다시 쓴다.
- `--fixture <폴더>`(앱 옵션): `--self-test data|train|close`가 쓰는 픽스처. 점검은 그 안의 `공 검출 2026-10`을 임시 폴더로 복사해 연다(내보내기는 절대 경로로 가리키므로 프로젝트 폴더만 복사). 원본 픽스처는 캡처용으로 그대로 남는다. 인수가 ASCII라 ctest에 그대로 쓴다.

화면(시안 `data.png`, CSS 값 그대로):
- 본문 여백 22/28. 머리: `자료`(20, 굵게), 오른쪽에 `내보내기 2개 · 이미지 5,217장 · 공 10,189개`(caption, `text3`), 버튼 둘(높이 28, `theme::button`): `자동 배분`(Icon::Refresh), `내보내기 추가`(Icon::Plus). 자료가 셋보다 적으면 자동 배분이 꺼진다.
- 분할 카드(높이 46, 여백 12/16, 둥글기 10): 학습·검증·평가마다 색 칸 10, 이름(caption `text2`), 장수(15 굵게 mono), 비율 `70%`(caption `text3`), 오른쪽 나머지 폭에 8 px 쌓은 막대(분할 색, 빈 곳 `bg4`).
- 표: 머리 32(`자료`, `이미지`, `공`, `배정`), 열은 `이름(나머지) · 110 · 110 · 230`, 숫자는 오른쪽 맞춤 mono, 배정 열은 28 들여씀. 묶음 행 36(`bg2`): 폴더 아이콘, 폴더 이름(굵게), 프로젝트 이름(`text2`), 오른쪽 `촬영 9개 · 5,169장`. 없는 내보내기는 이름 뒤에 `없음`(`warn`). 마우스를 올리면 오른쪽 끝에 `빼기`(결정 6). 자료 행 44: 썸네일 44×28(결정 3), 제목(굵게) + `카메라 3대` 또는 `일반 이미지`(caption `text3`), 이미지, 공, `theme::segmented("##assign", {"학습","검증","평가"}, 3, &value, splitColors, 24, 230-28)` — 배정이 없으면 `value = -1`.
- 페이지가 창보다 길면 본문 자식 창이 세로로 스크롤된다(1280×720).
- 상태 막대 왼쪽: `이미지 5,217장 · 같은 이미지는 한 번만 셈`, 뒤에 있을 때만 `· 배정 안 됨 N`, `· 배정 엇갈림 N`, `· 없는 내보내기 N`, `· 다른 이미지 N`, `· 합친 자료 N`(`hold`). 마지막 넷에 마우스를 올리면 해당 경고·자료 목록(최대 20줄) 툴팁.
- 끌어 놓기: 프로젝트가 열려 있으면 폴더마다 `exportFoldersIn`, 파일이면 무시. 이미 목록에 있는 폴더(정규화한 절대 경로 비교)는 건너뛴다. `내보내기 추가`는 `ui::pick(L"라벨러 내보내기 폴더 추가", true, true)` 결과에 같은 처리. 오류는 오류 막대.

- [ ] **Step 1: 픽스처와 ctest 줄.** `trainer_tests.cpp`에 `--write-fixture` 모드를 더한다(`--write`와 같은 자리, Task 2의 `fakeExport` 인수 사용). `CMakeLists.txt` 트레이너 줄 끝에:

```cmake
add_test(NAME trainer_fixture COMMAND trainer_tests --write-fixture "${CMAKE_BINARY_DIR}/trainer-fixture")
set_tests_properties(trainer_fixture PROPERTIES FIXTURES_SETUP trainer_fixture)
foreach(check data train close)
  add_test(NAME trainer_ui_${check} COMMAND boccia_trainer --smoke-hidden --self-test ${check} --fixture "${CMAKE_BINARY_DIR}/trainer-fixture")
  set_tests_properties(trainer_ui_${check} PROPERTIES FIXTURES_REQUIRED trainer_fixture)
endforeach()
```
Run: `cmake -S . -B build-labeler`, `cmake --build build-labeler --config Release --target trainer_tests`, `build-labeler/Release/trainer_tests.exe --write-fixture <scratch>/trainer-2/fixture`
Expected: `{"project": ".../공 검출 2026-10", "images": 5217}` 한 줄.
- [ ] **Step 2: 실패하는 점검.** `--self-test data` 단계(구현 전 실행하면 `알 수 없는 점검: data`로 4):
  1. 픽스처 사본을 열고 자료 탭에서 `view.split == {3669, 498, 1050}`, 묶음 둘, 행 열.
  2. `촬영 01` 행의 `평가` 세그먼트 가운데를 입력 큐로 누른다 → 다시 읽은 `boccia-training.json`의 그 자료 배정이 `test`.
  3. `자동 배분`을 누른다 → 저장된 배정이 `proposeSplit(merged.units)`와 같다.
  4. `dropped({<임시>/hub/exports})`(Task 2 테스트와 같은 허브 모양을 임시로 만든다) → 내보내기 4개(픽스처 2 + 수집 2), 같은 것을 다시 떨어뜨려도 4개.
  5. 수집 폴더 하나의 이름을 바꾸고 `reload()` → 그 묶음 행 `missing`, `ready == false`, 학습 시작 불가. 그 묶음 행의 `빼기`를 누른다 → 내보내기 3개, `ready == true`.
  출력 `PASS: data tab assigns, proposes, adds hub collects once and drops a missing export`.
Run: `& $t --smoke-hidden --self-test data --fixture <scratch>/trainer-2/fixture`
- [ ] **Step 3: 구현.** 위 화면 규칙대로 `dataPage()`와 동작을 쓴다. 저장은 `saveProject`(한 번에 바꿈), 실패하면 오류 막대. 결정 5의 첫 배분. 숨긴 창에서는 `reload()`마다 표준 출력에 `reload <ms> ms · exports <n> · images <n>`을 찍는다(Task 7에서 실제 허브 폴더를 읽는 시간을 잰다).
- [ ] **Step 4: 통과 확인과 캡처.**
```powershell
& $t --smoke-hidden --self-test data --fixture <scratch>/trainer-2/fixture | Out-Host
& $t --smoke-hidden --project "<scratch>/trainer-2/fixture/공 검출 2026-10" --view data --capture "$o/data-1440x850.png" | Out-Host
```
Expected: `PASS: data tab assigns, proposes, adds hub collects once and drops a missing export`, `PASS: trainer data rendered without GL errors`. 캡처 뒤 픽스처의 `boccia-training.json`이 바뀌지 않았다(캡처는 배정을 건드리지 않는다). 캡처를 `shots/data.png`와 나란히 보아(Task 7의 나란히 그림 도구를 이 Task에서 먼저 써도 된다) 위치·크기·색·글자가 같고 공 합계만 `10,189개`인지 확인하고 사용자에게 이미지로 보여 드린다.
- [ ] **Step 5: 커밋.** `git add src/trainer_app.hpp src/trainer_app.cpp tests/trainer_tests.cpp` + `CMakeLists.txt`의 이 Task 줄만. 메시지: `Trainer data tab: exports grouped by folder, split per capture, auto split and adding exports`.

---

### Task 6: 학습 탭 틀

**Files:**
- Modify: `src/trainer_app.hpp`, `src/trainer_app.cpp`, `src/trainer_main.cpp`(닫기 대화상자)

**Interfaces:**
- Consumes: Task 3의 `Jobs`, `FakeJobs`, `modelSpecs`, `choicesFrom`, `choicesJson`, `runTitle`, `startedLabel`, `stateLabel`, `durationLabel`, `progressOf`, `warnCamera`; Task 2의 `DataView`; 1단계의 `writeDataset`.
- Produces: `App`의 학습 탭(`trainPage()`), `std::unique_ptr<Jobs> jobs_`(가짜 작업이 없으면 null), `startTraining()`(`checkAssignment` 통과 → `writeDataset` → `jobs_->start(켜진 선택, dataset)`), `stopTraining()`.

화면(시안 `run.png`·`result.png`, CSS 값 그대로):
- 두 열: 왼쪽 패널 폭 372, 사이 22, 오른쪽 나머지. 본문 여백 22/28.
- 왼쪽 "새 학습" 패널(둥글기 10, 여백 14/16, 창 높이까지 늘림, 넘치면 스크롤): 머리 `새 학습`(caption 굵게 `text2`) + 오른쪽 `차례로 학습`(caption `text3`). 모델 넷(`modelSpecs` 순서), 줄마다 `theme::checkbox`(16), 이름(굵게) + 출처(caption `text3`), 오른쪽 알약 `YOLO` 또는 `COCO 검출`. 아래 줄: YOLO26은 `theme::segmented` n·s(색 없음) + `에폭`[40] + `입력`[1280], 나머지는 `에폭`[24] + `배치`[4]. 숫자 칸 58×26, `bg0`, mono 오른쪽 맞춤(트레이너 안의 `numberField`, `ImGui::InputScalar` 위에 그림). 꺼진 모델은 줄 전체 45% 불투명. 그 형식이 없는 내보내기가 있으면 체크 상자가 잠긴다(`checkbox(..., locked=true)`). 바꾼 값은 `settings`에 바로 저장. 범위: 에폭 1~1000, 배치 1~64, 입력 320~2560(32의 배수로 맞춤).
- 그 아래 `학습 3,669장`, `검증 498장`, `평가 1,050장`(오른쪽 맞춤 mono).
- 맨 아래 버튼(높이 40, 폭 가득): 학습 중이 아니면 `학습 시작 · N개`(primary, Icon 재생 모양 — 테마에 없으면 `Icon::Right`), 학습 중이면 `중단`(보통 버튼, 네모 아이콘은 `Icon::None` + 글자). 꺼지는 조건: `jobs_` 없음, 켠 모델 0, `!view.ready`, GPU가 NVIDIA가 아님. 꺼진 이유는 툴팁에 짧은 라벨로(`배정 안 됨 2`, `없는 내보내기 1`, `NVIDIA GPU 없음`) — 문장 없음.
- 오른쪽 위 학습 기록 패널(여백 0): 줄 40, 열 `150 · 나머지 · 150`, 시작 시각(mono caption `text3`), 제목, 오른쪽 알약(학습 중 `accentSoft/accent`, 대기 외곽선, 완료 `okSoft/ok`, 중단 `holdSoft/hold`, 실패 `warn` 외곽선). 고른 줄은 `bg2` + 왼쪽 3 px `accent`. 기록이 없으면 이 패널과 아래 패널 대신 빈 자리(글자 없음).
- 그 아래(14 띄움) 고른 학습 패널:
  - 학습 중·중단: 머리 `YOLO26 n · 40 에폭` + 오른쪽 `runs/2026-10-14-1402-yolo26n`(caption `text3`). 큰 숫자 `17 / 40`(26 굵게 mono) + `에폭`. 6 px 막대(`accent`, 중단이면 `hold`). 사실 넷(간격 28): `검증 mAP50-95` 0.962, `최고 에폭` 16, `지난 시간` 18분, `남은 시간` 약 24분(중단이면 `—`). 위 선 + 높이 120의 곡선(결정 14).
  - 대기: 머리와 `대기` 알약만.
  - 완료: 머리 `YOLO26 n · 40 에폭 · 평가` + 오른쪽 `촬영 08·09 · 1,050장 · 공 2,062개`. 4열 타일 둘째 줄까지(간격 12, 타일 `bg2`, 여백 10/12, 값 20 굵게 mono + 단위 caption): `mAP50` 0.994, `mAP50-95` 0.920, `정밀도 · 재현율` 0.998 `· 0.983`, `추론` 10.0 `ms/장`, `중심 오차 중앙값` 0.30 `px`, `중심 오차 p95` 0.91 `px`, `놓친 공` 28 `개`, `오검출` 15 `개`. 그 아래 카메라 표(줄 34, 열 `나머지 · 90 · 90 · 90 · 90 · 120`, 머리 `카메라 · 이미지 · 공 · 놓침 · 오검출 · 중심 오차 px`, 이름 `camera-0 · 컬러`), 결정 13의 경고색. 평가가 아직 없으면(3단계 이후 실제 학습) 이 자리에 학습 중 패널의 마지막 모습을 둔다.
- 상태 막대 왼쪽: 학습 중이면 `YOLO26 n 학습 중 · 다음 D-FINE-S`(다음이 없으면 앞부분만), 아니고 고른 학습이 완료면 `YOLO26 n 완료 · 최고 에폭 37`, 그 밖에는 빈칸.
- 창 닫기: `canClose()`가 false면 라벨러와 같은 대화상자(`theme::beginDialog`, 폭 480) 제목 `학습 중`, 몸통 `YOLO26 n · 17/40`, 꼬리 `중단하고 종료`(primary) / `계속`(Esc).

- [ ] **Step 1: 실패하는 점검.** `--self-test train`과 `--self-test close`를 정의하기 전에 실행해 실패를 본다. 단계:
  - `train`(픽스처 사본): (0) 가짜 작업 없이 연 앱에서 학습 탭으로 가 `학습 시작 · 1개`가 꺼져 있는지(누르면 아무 일 없음, `runs()` 없음) 확인한 뒤, 같은 점검 안에서 `FakeJobs("empty")`를 끼운다(점검 훅 `useFakeJobsForTest`). (1) 학습 탭으로 간다(`itemCenter("학습")` 클릭). (2) `D-FINE-S` 체크 상자를 눌러 켠다 → 버튼 글자 `학습 시작 · 2개`, 다시 읽은 프로젝트 `settings.models["dfine-s"].on == true`. (3) 버튼을 누른다 → 기록 둘, 첫째 학습 중, 프로젝트 폴더에 `data/<지문>/dataset.json`이 생김, 프로젝트 파일의 `runs`는 여전히 빈 배열. (4) `중단`을 누른다 → 기록 하나, `중단 · N/40`. 출력 `PASS: train tab saves choices, starts a fake queue and stops it`.
  - `close`(`--fake-jobs running`): 창 닫기 요청(`glfwSetWindowShouldClose`) → 대화상자 `학습 중`이 열림 → `계속` → 창이 열려 있음 → 다시 닫기 → `중단하고 종료` → 창이 닫히고 마지막 기록 상태가 `중단 · 17/40`. 출력 `PASS: closing during a run asks, keeps working or stops and closes`.
- [ ] **Step 2: 구현.** 위 화면 규칙대로. `FakeJobs`의 시계는 `glfwGetTime`. `--select-run`은 처음 고른 줄.
- [ ] **Step 3: 통과 확인과 캡처.**
```powershell
& $t --smoke-hidden --self-test train --fixture <scratch>/trainer-2/fixture | Out-Host
& $t --smoke-hidden --self-test close --fixture <scratch>/trainer-2/fixture | Out-Host
$p = "<scratch>/trainer-2/fixture/공 검출 2026-10"
& $t --smoke-hidden --project $p --view run --capture "$o/run-1440x850.png" | Out-Host
& $t --smoke-hidden --project $p --view result --capture "$o/result-1440x850.png" | Out-Host
```
`run` 캡처는 YOLO26과 D-FINE-S가 켜진 설정으로 찍는다(픽스처의 `settings`에 넣어 둠 — Task 5 Step 2의 `--write-fixture`가 `choicesJson`으로 씀).
Expected: 네 줄의 PASS. 두 캡처를 `run.png`·`result.png`와 나란히 보아 같은지 확인하고 사용자에게 이미지로 보여 드린다.
- [ ] **Step 4: 가짜 작업 격리 확인.** `train` 점검의 (0)단계가 가짜 작업 없는 앱의 버튼을 단언한다. 여기서는 Step 3의 캡처 두 번(`--view run`·`result`는 가짜 작업을 씀) 뒤 원본 픽스처의 `boccia-training.json`에서 `runs`가 `[]`이고 `data/` 폴더가 생기지 않았는지 본다.
Run: `Get-Content "<scratch>/trainer-2/fixture/공 검출 2026-10/boccia-training.json" -Encoding utf8 | Select-String '"runs"'`, `Test-Path "<scratch>/trainer-2/fixture/공 검출 2026-10/data"`
Expected: `"runs": []`, `False`.
- [ ] **Step 5: 커밋.** `git add src/trainer_app.hpp src/trainer_app.cpp src/trainer_main.cpp`. 메시지: `Trainer train tab: model choices, run history, progress and result panels over the jobs interface`.

---

### Task 7: 세 크기 캡처, 실제 허브 폴더, 마무리

**Files:**
- Create(스크래치만): `<scratch>/trainer-2/capture-all.ps1`, `<scratch>/trainer-2/side-by-side.ps1`
- Modify: `design/trainer/PLAN-2.md`(끝에 실행 기록)

- [ ] **Step 1: 캡처 스크립트.** `capture-all.ps1`은 화면 다섯(`welcome`, `new-project`, `data`, `run`, `result`) × 크기 셋(`1280 720`, `1440 850`, `1920 1080`)을 `--smoke-hidden --width --height --capture <scratch>/trainer-2/shots/<화면>-<w>x<h>.png`로 찍는다(시작 화면 둘은 `--recent <scratch>/trainer-2/trainer-recent.json`, 나머지는 픽스처 프로젝트). `side-by-side.ps1 <캡처> <시안> <출력>`은 System.Drawing으로 두 그림을 가로로 붙이고 위에 파일 이름을 적는다(시안이 없는 시작 화면은 라벨러 `design/labeler-v3/shots/welcome.png`·`newproject.png`와 붙인다).
Run: `pwsh -File <scratch>/trainer-2/capture-all.ps1` (5.1이면 `powershell -File`)
Expected: PNG 15장, 줄마다 PASS.
- [ ] **Step 2: 크기별 확인.** 1440×850 다섯 장은 시안과 나란히 그림을 만들어 본다(같은 위치·크기·색·글자, 다른 것은 결정 16의 공 합계와 시작 화면 문구뿐). 1280×720·1920×1080은 각각 확인한다: 자료 표·왼쪽 패널이 잘리지 않고 스크롤되는지, 글자가 겹치지 않는지, 표 열이 오른쪽 끝을 넘지 않는지, 1920에서 표가 늘어나도 숫자 열은 오른쪽에 붙는지. 고칠 것이 있으면 고치고 다시 찍는다.
- [ ] **Step 3: 실제 허브 수집 폴더(읽기만).** 픽스처의 `빈 프로젝트`를 `<scratch>/trainer-2/hub-check`로 복사하고, 작업자 폴더를 끌어 놓기와 같은 경로로 더해 연다.
Run: `& $t --smoke-hidden --project "<scratch>/trainer-2/hub-check" --add-export "D:\Boccia Hub\exports\김주년@Joonyeon" --view data --capture "$o/hub-1440x850.png" | Out-Host`
Expected: `reload … ms · exports <수집 폴더 수> · images 2568`(같은 촬영을 여러 번 모았어도 한 번), PASS, 캡처에 묶음 행 `2026-10-26-2111-af77368a`, 프로젝트 이름 `261015 촬영(주년라벨링)`, `촬영 01` 행 2,568장, 자료가 하나라 배정 없음(결정 5)과 상태 막대 `배정 안 됨 1`. `reload` 시간이 1초를 넘으면 실행 기록에 남기고 3단계 전에 백그라운드 읽기를 검토한다. `D:\Boccia Hub\exports` 아래에 새 파일이 생기지 않았는지 `Get-ChildItem -Recurse -File | Where-Object LastWriteTime -gt <시작 시각>`로 확인한다(0개).
- [ ] **Step 4: 마무리 점검.**
Run: `ctest --test-dir build-labeler -C Release -R "trainer|hub_client|native_labeler|labeler_engine" --output-on-failure`, 그리고 Task 4 Step 4의 최근 목록 수정 시각 비교를 다시.
Expected: `100% tests passed`, `recent unchanged: True`. `git status --short`에서 이 단계가 만든 파일이 모두 커밋되어 있고, 다른 사람의 변경은 그대로다.
- [ ] **Step 5: 사용자에게 보여 드리기.** 1440×850 나란히 그림 다섯 장과 1280×720·1920×1080 중 확인이 필요한 장면(자료·결과)을 이미지로 대화에 보여 드리고, 결정 1~16 중 화면에 드러나는 것(분할 색, 빼기, 썸네일, 공 합계)을 한 줄씩 짚는다. 사용자가 본 뒤에 3단계로 간다.
- [ ] **Step 6: 실행 기록과 커밋.** 이 문서 끝에 `## 실행 기록 (날짜)`를 PLAN-1처럼 더한다(달라진 결정, 확인한 것, 3단계로 넘긴 것). `git add design/trainer/PLAN-2.md`. 메시지: `Trainer stage 2: execution notes`.

## 실행 기록 (2026-10-27)

커밋: d26dfa9(Task 1), ff43121(2), f37f055(3), aa17714(4), b0467ef(5), e511e75(6), 이 기록(7). 사용자 확인(2026-10-27): 빼기 넣음, 분할 색은 시안, 공 합계 10,189, 트레이너 아이콘(`training_icon.rc`, `boccia-training.ico`) 커밋, 경고색은 놓침 비율 1% 넘는 가장 나쁜 카메라 하나.

달라진 것
- Task 1: 라벨러 시작 화면·자료 탭 캡처는 옮기기 전과 픽셀이 같다. 새 프로젝트 대화상자 캡처는 1,225픽셀이 모두 1단계씩 다른데, 모달 뒤 어두워진 화면에서만이고 대화상자 자체는 같다(어둡게 하는 페이드의 시간 차이). `ui::welcome`에 숨긴 점검용 단추 중심 출력(`buttons`)을 더했다.
- Task 4: `Config`에 `location`(새 프로젝트 기본 위치, 숨긴 점검은 임시 폴더)과 `hidden`을 더했다. 새 프로젝트 캡처는 실제 기본값(`문서\Boccia Training`) 경로를 보인다(경로만 계산, 아무것도 만들지 않음).
- Task 5: 배정 세그먼트는 `theme::segmented` 대신 시안 `.seg` CSS대로 그리는 트레이너 안의 컨트롤(글자에 맞춘 폭, 고르면 옅은 색 + 색 글자). 테마는 바꾸지 않았다. 자료 점검은 새 허브 자료를 `assign`으로 배정한 뒤 없음·빼기를 본다(결정 5로 새 자료는 배정 없이 들어오므로). 읽지 못한 내보내기도 `없음`으로 세고 학습을 막는다(오류는 툴팁).
- Task 6: 픽스처가 YOLO26 n·D-FINE-S를 켜 두므로 학습 점검은 `학습 시작 · 2개`(꺼짐)에서 시작해 D-FINE-S를 껐다(1개, 저장) 켠다(2개, 저장). 닫기 대화상자는 `App` 안에 두고 `main`은 묻기만 한다. 체크 상자·알약은 시안 크기(16 px)로 트레이너 안에서 그린다. 가짜 결과의 최고 에폭이 반올림 동점으로 20이 되던 것을 37로 고쳤다(테스트 먼저).
- 숫자 굵은 고정폭 글꼴이 테마에 없어 분할 카드·큰 숫자는 보통 굵기 mono로 그린다. 중단 단추의 네모 아이콘은 없다.

확인한 것
- `ctest -R "trainer|hub_client|native_labeler|labeler_engine"` 9/9 통과. 숨긴 점검 start·data·train·close 모두 PASS, 캡처 15장(세 크기 × 다섯 화면) PASS.
- 1280×720: 자료 표는 세로로 스크롤, 학습 탭 왼쪽 패널은 들어감. 1920×1080: 숫자 열이 오른쪽에 붙고 곡선은 시안처럼 폭 760.
- 실제 허브(`D:\Boccia Hub\exports\김주년@Joonyeon`, 읽기만): 오늘 13:17에 수집이 하나 더 생겨 수집 2개(`2026-10-26-2111-af77368a` 촬영 01 2,568장, `2026-10-27-1317-8c0ae086` 촬영 08 156장), 이미지 2,724장, 공 18,384개, 배정 안 됨 2. `reload` 28 ms. 내보내기 폴더에 새 파일 0개.
- 실제 최근 목록(`%LOCALAPPDATA%\Boccia\trainer-projects.json`)은 점검 전후 모두 없음. 픽스처의 `boccia-training.json`은 캡처 뒤 그대로(`runs: []`, `data/` 없음).

3단계로 넘긴 것
- `Jobs`의 실제 구현(작업 프로세스), 학습 기록을 프로젝트 `runs`에 쓰기, 평가 없는 완료 학습의 화면(지금은 진행 패널의 마지막 모습).
- 내보내기 읽기는 동기(28 ms). 수집이 많아지면 백그라운드 읽기를 검토.
