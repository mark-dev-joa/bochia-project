// The labeler's side of the hub (design/hub/DESIGN.md): the worker dialog, the client, the status it sends twice a
// second, what /register carries and the commands it answers. The events are the log lines (labeler_log.hpp).
#include "native_labeler_app.hpp"
#include "native_labeler_theme.hpp"
#include "labeler_log.hpp"
#include "labeler_sam.hpp"
#include "yolo_detector.hpp"
#include "build_info.hpp"
#include <imgui_internal.h>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace boccia::labeler {
namespace fs = std::filesystem;
namespace {
void fill(char* buffer, size_t size, const std::string& text) {
    const size_t count = std::min(size - 1, text.size());
    std::memcpy(buffer, text.data(), count);
    buffer[count] = 0;
}
const std::string& thisGpu() { static const std::string name = hub::gpuName(); return name; }   // asked once: DXGI is not free
std::string trimmed(const char* text) {
    std::string result = text;
    while (!result.empty() && (result.back() == ' ' || result.back() == '\t' || result.back() == '\r' || result.back() == '\n')) result.pop_back();
    const auto start = result.find_first_not_of(" \t");
    return start == std::string::npos ? std::string() : result.substr(start);
}
}

// --hub [--worker] --token: a hidden check joins with these instead of the PC's settings; nothing is saved. Without
// --worker the hub names it, as it names a worker who gave only the invite code.
void Application::hubForCheck(const std::string& address, const std::string& worker, const std::string& token, int waitSeconds) {
    settings_.hubAddress = address; settings_.worker = worker; settings_.token = token;
    hubWait_ = std::chrono::seconds(std::max(0, waitSeconds));
    startHub();
}

void Application::startHub() {
    if (settings_.token.empty() || settings_.hubAddress.empty()) { setLogSink(nullptr); hub_.reset(); return; }
    hub::Settings made;
    made.address = settings_.hubAddress; made.token = settings_.token; made.worker = settings_.worker;
    made.pc = hub::hostName(); made.account = hub::accountName(); made.app = "labeler"; made.version = boccia::versionString();
    hubStarted_ = std::chrono::steady_clock::now();
    // The mark the backfill reads: lines after it are this worker's, lines after another worker's mark are not (hub_client.cpp).
    // Without a name yet, the hub's comes when it registers us, and the mark with it (hubTick).
    if (!made.worker.empty()) logLine("작업자 · " + made.worker + "@" + made.pc + " · 버전 " + made.version);
    if (hub_) { hub_->setSettings(made); return; }
    wchar_t location[32768]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", location, 32768);
    // The registration and the log sink hold nothing of the app itself: the client's threads may outlive a frame of it.
    hub_ = std::make_shared<hub::Client>(made, fs::path(location) / "Boccia/hub-outbox", [] { return logFile(); },
                                         [shared = hubShared_] { std::lock_guard guard(shared->lock); return shared->registration; });
    setLogSink([weak = std::weak_ptr<hub::Client>(hub_)](const std::string& line) { if (const auto client = weak.lock()) client->event(line); });
}

// A hidden check with --hub waits for the hub's answer (or 5 s), and for --hub-wait, before it captures and ends.
bool Application::hubSettled() const {
    if (!hub_) return true;
    const auto since = std::chrono::steady_clock::now() - hubStarted_;
    return since >= hubWait_ && (hub_->state() != hub::Client::State::Offline || since > std::chrono::seconds(5));
}

// Hidden check of the worker dialog (2026-10-20 user report: after the first field, the others could not be reached; the
// name field went on 2026-10-21). Clicks go through ImGui's own input queue of this hidden window, never to the screen.
bool Application::workerDialogCheckStep(int step) {
    auto& io = ImGui::GetIO();
    const auto click = [&](int field) {
        io.AddMousePosEvent((workerFieldMin_[field].x + workerFieldMax_[field].x) / 2, (workerFieldMin_[field].y + workerFieldMax_[field].y) / 2);
        io.AddMouseButtonEvent(0, true);
    };
    switch (step) {
    case 0: openWorkerDialog(); return true;
    case 1: case 2: case 3: return true;   // the dialog appears and its first field takes the keyboard
    case 4:
        if (ImGui::GetActiveID() != workerFieldIds_[0]) throw std::runtime_error("worker dialog: 초대 코드 must have the keyboard when the dialog opens");
        click(1); return true;
    case 5: io.AddMouseButtonEvent(0, false); return true;
    case 6: case 7: return true;
    case 8:
        if (ImGui::GetActiveID() != workerFieldIds_[1]) throw std::runtime_error("worker dialog: a click on 허브 주소 must keep the keyboard there");
        workerDialog_ = false;
        return false;
    default: return false;
    }
}

void Application::openWorkerDialog() {
    fill(workerToken_, sizeof workerToken_, settings_.token);
    fill(hubAddress_, sizeof hubAddress_, settings_.hubAddress);
    workerDialog_ = true;
}

void Application::saveWorker() {
    auto settings = loadLabelerSettings();   // the file as it is now, so the 실행 장치 stays
    settings.token = trimmed(workerToken_); settings.hubAddress = trimmed(hubAddress_);
    settings.worker = settings.token == settings_.token ? settings_.worker : std::string();   // a new code: the hub names its worker
    if (settings.hubAddress.empty()) settings.hubAddress = LabelerSettings{}.hubAddress;
    try { saveLabelerSettings(settings); } catch (const std::exception& error) { error_ = error.what(); return; }
    settings_.worker = settings.worker; settings_.token = settings.token; settings_.hubAddress = settings.hubAddress;
    logLine(settings.token.empty() ? std::string("작업자 설정 · 없음") : "작업자 설정 · " + settings.hubAddress);
    startHub();
    workerDialog_ = false;
}

// The worker dialog: the invite code the hub gave, which names the worker (2026-10-21: no name field, a name typed apart
// from the invite's kept a worker out), and where the hub is. Opens by itself on a PC without a code.
void Application::workerPopup() {
    if (workerDialog_ && !ImGui::IsPopupOpen("작업자")) ImGui::OpenPopup("작업자");
    bool close = false;
    if (theme::beginDialog("작업자", "작업자", 460, &close)) {
        if (!workerDialog_ || close) { workerDialog_ = false; ImGui::CloseCurrentPopup(); }
        const float full = ImGui::GetContentRegionAvail().x;
        const auto remember = [this](int field) { workerFieldIds_[field] = ImGui::GetItemID(); workerFieldMin_[field] = ImGui::GetItemRectMin(); workerFieldMax_[field] = ImGui::GetItemRectMax(); };
        theme::fieldLabel("초대 코드");
        theme::textField("##workerToken", workerToken_, sizeof workerToken_, full, ImGui::IsWindowAppearing());   // the keyboard once, when the dialog opens
        remember(0);
        ImGui::Dummy({full, 10});
        theme::fieldLabel("허브 주소");
        theme::textField("##hubAddress", hubAddress_, sizeof hubAddress_, full);
        remember(1);
        if (hub_ && hub_->state() == hub::Client::State::Unauthorized) {
            ImGui::Dummy({full, 8});
            theme::write(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), theme::warn, "초대 코드 확인", theme::caption);
            ImGui::Dummy({full, 18});
        }
        theme::dialogFooter();
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        if (theme::footerButton("저장", "Enter", true) || enter) later_ = [this] { saveWorker(); };
        if (theme::footerButton("취소", "Esc", false)) { workerDialog_ = false; ImGui::CloseCurrentPopup(); }
        theme::endDialog();
    }
}

hub::Registration Application::currentRegistration() const {
    hub::Registration made;
    made.device = Json{{"gpu", modelsOnGpu()}, {"cuda", !yoloCudaRuntime().empty()}, {"problem", gpuProblem()}, {"name", thisGpu()}};
    Json summary = Json::object();
    if (projectOpened()) {
        summary["project"] = workspace_.empty() ? std::string("기존 라벨 작업") : workspaceName_;
        summary["path"] = utf8(workspace_.empty() ? config_.project : workspace_);
        const Json totals = catalog_.value("summary", Json::object());
        for (const char* key : {"target", "reviewed", "hold", "total", "scenes", "revision"}) if (totals.contains(key)) summary[key] = totals[key];
    }
    made.summary = summary;
    return made;
}

Json Application::hubScene() const {
    if (!ready() || !catalog_.contains("scenes") || scene_ < 0 || scene_ >= int(catalog_["scenes"].size())) return nullptr;
    const auto& scene = catalog_["scenes"][scene_];
    char recording[48];
    std::snprintf(recording, sizeof recording, "%s %02d", imageScene() ? "이미지 자료" : "촬영", scene.value("recording_number", 0));
    return Json{{"recording", recording}, {"index", scene.value("index", 0)}, {"image", imageScene()}};
}

std::string Application::hubSceneName() const {
    const Json scene = hubScene();
    if (scene.is_null()) return "장면 없음";
    char frame[16];
    std::snprintf(frame, sizeof frame, "%04d", scene.value("index", 0));
    return scene.value("recording", "") + (scene.value("image", false) ? " · 이미지 " : " · 프레임 ") + frame;
}

Json Application::hubJob() const {
    if (importing()) {
        std::lock_guard guard(importProgress_->lock);
        const uint64_t done = importProgress_->done, total = importProgress_->total;
        return Json{{"kind", "import"}, {"text", "임포트 · " + importProgress_->phase + (total ? " " + grouped(int(done)) + " / " + grouped(int(total)) : std::string())},
                    {"fraction", total ? double(done) / double(total) : -1.}};
    }
    struct Running { const Json* state; const char* kind; std::string label; };
    const Running jobs[] = {{&exportStatus_, "export", "내보내기"}, {&redraftStatus_, "redraft", "초안 " + redraftStatus_.value("stage", "")},
                            {&missingStatus_, "missing", "빠진 공 찾기"}, {&occlusionStatus_, "occlusion", "가려진 공 표시"}, {&circleStatus_, "circles", "원형 검출"},
                            {&propagationStatus_, "propagate", "전파"}, {&colorStatus_, "color", "색 채우기"}};
    for (const auto& job : jobs) {
        if (job.state->value("status", "") != "running" || (job.state == &exportStatus_ && exportDemo_)) continue;
        const int done = job.state->value("done", 0), total = job.state->value("total", 0);
        return Json{{"kind", job.kind}, {"text", job.label + (total ? " " + grouped(done) + " / " + grouped(total) : std::string())}, {"fraction", total ? double(done) / total : -1.}};
    }
    return nullptr;
}

// The hub's 가져오기 (design/hub/COLLECT.md): the recording is exported as the 내보내기 tab would (YOLO, COCO detection and
// masks, into the project's exports) without opening its dialog, and the upload takes the folder from there.
void Application::startCollect(const hub::Command& command) {
    Json request;
    try { request = Json::parse(command.value); } catch (const std::exception&) {}
    const std::string job = request.is_object() ? request.value("job", "") : "", recording = request.is_object() ? request.value("recording", "") : "";
    const auto refuse = [&](const std::string& why) { hub_->finish(command, false, why); logLine("오류 · 허브로 보내기 · " + why); };
    if (job.empty() || recording.empty()) return refuse("요청 형식이 다릅니다");
    if (!projectOpened()) return refuse("열린 프로젝트가 없습니다");
    std::string name;
    for (const auto& item : catalog_.value("recordings", Json::array()))
        if (item.value("id", "") == recording) name = item.value("title", item.value("name", recording));
    if (name.empty()) return refuse("이 프로젝트에 그 촬영이 없습니다");
    if (catalog_.value("stats", Json::object()).value(recording, Json::object()).value("export_images", 0) <= 0) return refuse("확인한 이미지가 없습니다");
    if (importing() || exportStatus_.value("status", "") == "running") return refuse("임포트나 내보내기 중입니다");
    hub::Settings made;
    made.address = settings_.hubAddress; made.token = settings_.token; made.worker = settings_.worker;
    made.pc = hub::hostName(); made.account = hub::accountName(); made.app = "labeler"; made.version = boccia::versionString();
    upload_ = std::make_unique<hub::FolderUpload>(made, job);
    collectName_ = name; collectPath_.clear(); collectExporting_ = false; collectEnded_ = false;
    logLine("허브로 보내기 · " + name);
    const Json payload = {{"recordings", Json::array({recording})}, {"folder", utf8(config_.exports)},
                          {"formats", {{"yolo", true}, {"coco_detection", true}, {"coco_mask", true}, {"crops", false}}}};
    const auto engine = engine_;
    launch("허브로 보낼 내보내기", [engine, payload] {
        try {
            // An earlier export of the same frames, labels and formats is sent as it is (2026-10-26 "내보내는중은 왜 다시하는거지").
            const std::string fingerprint = engine->nativeAction("export-plan", payload).value("fingerprint", "");
            fs::path reused;
            std::error_code ignored;
            for (const auto& entry : fs::directory_iterator(fromUtf8(payload.at("folder").get<std::string>()), ignored)) {
                const fs::path manifest = entry.path() / "manifest.json";
                if (fingerprint.empty() || !entry.is_directory(ignored) || !fs::is_regular_file(manifest, ignored) || fs::exists(entry.path() / "INCOMPLETE.txt", ignored)) continue;
                try {
                    std::ifstream input(manifest, std::ios::binary);
                    const Json written = Json::parse(input);
                    if (written.value("fingerprint", "") == fingerprint && written.value("formats", Json()) == payload.at("formats") && entry.path().filename() > reused.filename())
                        reused = entry.path();
                } catch (const std::exception&) {}
            }
            if (!reused.empty()) return JobResult{Json{{"status", "complete"}, {"path", utf8(reused)}, {"reused", true}}, {}};
            return JobResult{engine->nativeAction("export-flat", payload), {}};
        }
        catch (const std::exception& error) { return JobResult{Json{{"status", "error"}, {"error", error.what()}}, {}}; }   // told to the hub, not the screen
    }, [this](JobResult result) {
        const std::string state = result.data.value("status", "");
        if (result.data.value("reused", false)) {   // nothing to export: the folder goes now
            logLine("허브로 보내기 · " + collectName_ + " · 지난 내보내기 그대로");
            if (upload_) upload_->send(fromUtf8(result.data.value("path", "")));
            return;
        }
        exportStatus_ = result.data;
        if (state == "running" || state == "complete") { collectExporting_ = true; collectPath_ = result.data.value("path", ""); }
        else if (upload_) upload_->fail(result.data.value("error", "내보내지 못했습니다"));
    });
    hub_->finish(command, true, "내보내기 시작");
}

void Application::collectTick() {
    if (collectWanted_ && !busy()) { const hub::Command command = *collectWanted_; collectWanted_.reset(); startCollect(command); }
    if (!upload_) return;
    if (collectExporting_ && !busy() && engine_) {
        const Json status = engine_->exportStatus();
        if (status.value("path", "") == collectPath_) {   // another export's state is not ours
            const std::string state = status.value("status", "");
            if (state == "running") upload_->exporting(status.value("done", 0), status.value("total", 0));
            else if (state == "complete") { collectExporting_ = false; upload_->send(fromUtf8(collectPath_)); }
            else if (!state.empty()) {
                collectExporting_ = false;
                upload_->fail(state == "stopped" ? std::string("내보내기 중단") : status.value("error", Json("내보내지 못했습니다")).is_string() ? status["error"].get<std::string>() : "내보내지 못했습니다");
            }
        }
    }
    if (collectEnded_) return;
    const auto state = upload_->state();
    if (state.phase == hub::FolderUpload::Phase::Done) { collectEnded_ = true; logLine("허브로 보냄 · " + collectName_ + " · 새 파일 " + grouped(int(state.total)) + "개"); }
    else if (state.phase == hub::FolderUpload::Phase::Failed) { collectEnded_ = true; logLine("오류 · 허브로 보내기 · " + state.error); }
}

// At the end of every tick: the status when it changed, the registration the next knock sends, and the commands.
void Application::hubTick() {
    if (!hub_) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - hubTicked_ < std::chrono::milliseconds(500)) return;
    hubTicked_ = now;
    collectTick();
    // The invite code names the worker (2026-10-21): once the hub has registered us, its name is the one the labels carry
    // (reviewed_by), the progress counts and the backfill's mark tells.
    if (const auto named = hub_->worker(); !named.empty() && named != settings_.worker) {
        settings_.worker = named;
        logLine("작업자 · " + named + "@" + hub::hostName() + " · 버전 " + boccia::versionString());
        if (config_.rememberUi) {   // a hidden check saves nothing of this PC's
            try { auto stored = loadLabelerSettings(); if (stored.token == settings_.token) { stored.worker = named; saveLabelerSettings(stored); } }
            catch (const std::exception&) {}   // kept for this run; the next registration names it again
        }
        hubProgressRevision_ = -1;   // this worker's numbers again
    }
    const std::string page = page_ == Page::Data ? "data" : page_ == Page::Export ? "export" : "review";
    if (projectOpened() && catalog_.is_object()) {   // the progress numbers: again when the labels changed, else every 10 s (the 10-minute window moves)
        const int revision = catalog_.contains("summary") && catalog_["summary"].is_object() ? catalog_["summary"].value("revision", -1) : -1;
        if (revision != hubProgressRevision_ || now - hubProgressAt_ > std::chrono::seconds(10)) {
            hubProgress_ = hubProgress(catalog_, settings_.worker, std::time(nullptr));
            hubProgressRevision_ = revision;
            hubProgressAt_ = now;
        }
    } else { hubProgress_ = nullptr; hubProgressRevision_ = -1; }
    Json status = hubStatusJson(page, hubScene(), hubJob(), modelsOnGpu(), error_, hubProgress_);
    // The registration goes out when the labeler starts, usually before a project is open: the status carries the project.
    if (projectOpened()) status["project"] = workspace_.empty() ? std::string("기존 라벨 작업") : workspaceName_;
    hub_->setStatus(std::move(status));
    { std::lock_guard guard(hubShared_->lock); hubShared_->registration = currentRegistration(); }
    for (const auto& command : hub_->takeCommands()) {
        if (command.name == "notify") { hubNotice_ = command.value; logLine("허브 알림 · " + command.value); hub_->finish(command, true, "띄움"); }
        else if (command.name == "log") {
            const auto file = logFile();
            if (file.empty()) hub_->finish(command, false, "로그 없음");
            else { hub_->upload("log", file); hub_->finish(command, true, utf8(file.filename())); }
        }
        else if (command.name == "ping") hub_->finish(command, true, "pong");
        else if (command.name == "collect") {
            if (collectWanted_ || (upload_ && !collectEnded_)) hub_->finish(command, false, "다른 촬영을 보내는 중");
            else collectWanted_ = command;   // started by collectTick once no foreground job runs
        }
        else hub_->finish(command, false, "모르는 명령");
    }
}
}
