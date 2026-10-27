#include "trainer_app.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <stdexcept>

namespace boccia::trainer {
namespace fs = std::filesystem;
namespace theme = boccia::labeler::theme;
namespace {
std::string utf8(const fs::path& path) { const auto text = path.u8string(); return {text.begin(), text.end()}; }
fs::path fromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
std::string shown(const fs::path& path) { return utf8(fs::path(path).make_preferred()); }   // as Windows writes it
void setBuffer(char* buffer, size_t capacity, const std::string& value) {
    if (value.size() >= capacity) throw std::runtime_error("경로가 너무 깁니다.");
    std::copy(value.begin(), value.end(), buffer); buffer[value.size()] = 0;
}
std::string gpuLabel(const hub::Gpu& gpu) {
    if (!gpu.nvidia) return "NVIDIA GPU 없음";
    const long gb = std::lround(double(gpu.memory) / (1024.0 * 1024 * 1024));
    return gpu.name + " · " + std::to_string(gb) + " GB";
}
}

App::App(Config config) : config_(std::move(config)) {
    if (!config_.recent.empty() && fs::is_regular_file(config_.recent)) {
        try {
            std::ifstream input(config_.recent, std::ios::binary);
            auto list = Json::parse(input);
            if (list.is_array()) recent_ = std::move(list);
        } catch (const std::exception&) {}   // a damaged list starts empty
    }
    if (!config_.open.empty()) openProject(config_.open);
}
const std::string& App::error() const { return error_; }
bool App::canClose() const { return true; }
bool App::idle() const { return frames_ >= 3 && !later_ && waitFrames_ == 0 && !mouseUp_ && !keyUp_; }

void App::tick() {
    auto& io = ImGui::GetIO();
    if (mouseUp_) { io.AddMouseButtonEvent(0, false); mouseUp_ = false; waitFrames_ = 4; }
    else if (keyUp_) { io.AddKeyEvent(*keyUp_, false); keyUp_.reset(); waitFrames_ = 4; }
    else if (waitFrames_ > 0) --waitFrames_;
}

// ---- project
void App::openProject(const fs::path& folder) {
    try {
        TrainingProject project;
        try { project = loadProject(folder); }
        catch (const Json::exception&) { throw std::runtime_error("boccia-training.json을 읽지 못했습니다: " + utf8(folder)); }
        project_ = std::move(project);
        tab_ = Tab::Data;
        error_.clear();
        remember();
    } catch (const std::exception& failure) { error_ = failure.what(); }
}
void App::closeProject() { remember(); project_.reset(); tab_ = Tab::Data; }
void App::chooseProject() {
    const auto paths = ui::pick(L"학습 프로젝트 폴더 열기", true);
    if (!paths.empty()) openProject(paths.front());
}
// The recent list keeps when a project was last open and how much it holds, for the start screen.
void App::remember() {
    if (!project_) return;
    const std::string path = shown(project_->folder);
    Json next = Json::array({{{"path", path}, {"name", project_->name}, {"opened", int64_t(std::time(nullptr))},
                              {"exports", project_->exports.size()}, {"runs", project_->runs.size()}}});
    for (const auto& item : recent_) if (item.value("path", "") != path && next.size() < 12) next.push_back(item);
    recent_ = std::move(next);
    if (!config_.rememberRecent || config_.recent.empty()) return;
    try {
        fs::create_directories(config_.recent.parent_path());
        const auto temporary = fs::path(config_.recent.native() + L".tmp");
        { std::ofstream output(temporary, std::ios::binary | std::ios::trunc); output << recent_.dump(2); }
        fs::rename(temporary, config_.recent);
    } catch (const std::exception&) {}   // the list is a convenience; the project itself is saved
}
void App::beginCreate() {
    name_[0] = 0; createError_.clear();
    if (!location_[0]) {
        try { setBuffer(location_, sizeof location_, shown(config_.location.empty() ? ui::documentsFolder(L"Boccia Training") : config_.location)); }
        catch (const std::exception& failure) { createError_ = failure.what(); }
    }
    createWanted_ = true;
}
void App::chooseLocation() {
    const auto paths = ui::pick(L"학습 프로젝트 저장 위치 선택", true);
    if (paths.empty()) return;
    try { setBuffer(location_, sizeof location_, shown(paths.front())); createError_.clear(); }
    catch (const std::exception& failure) { createError_ = failure.what(); }
}
void App::createProject() {
    const std::string name = name_;
    const auto component = fromUtf8(name);
    if (name.empty() || component.filename() != component || name == "." || name == ".." || name.find_first_of("<>:\"/\\|?*") != std::string::npos ||
        name.back() == '.' || name.back() == ' ') { createError_ = "프로젝트 이름을 입력하고 사용할 수 없는 문자를 확인하세요."; return; }
    const auto location = fromUtf8(location_);
    if (location.empty() || !location.is_absolute()) { createError_ = "저장 위치를 선택하거나 전체 폴더 경로를 입력하세요."; return; }
    const auto folder = location / component;
    try {
        if (fs::exists(folder)) { createError_ = "이미 있는 폴더입니다: " + shown(folder); return; }
        trainer::createProject(folder, name);
    } catch (const std::exception& failure) { createError_ = failure.what(); return; }
    createWanted_ = false;
    openProject(folder);
}
void App::dropped(std::vector<fs::path> paths) {
    if (paths.empty()) return;
    if (!project_) {
        const auto& folder = paths.front();
        if (fs::is_regular_file(folder / "boccia-training.json")) openProject(folder);
        else error_ = "학습 프로젝트 폴더가 아닙니다: " + shown(folder);
    }
}

// ---- drawing
void App::mark(const std::string& label) {
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    drawing_[label] = {(a.x + b.x) / 2, (a.y + b.y) / 2};
}
ImVec2 App::itemCenter(const std::string& label) const {
    const auto found = centers_.find(label);
    return found == centers_.end() ? ImVec2{0, 0} : found->second;
}
void App::topBar() {
    const float width = ImGui::GetContentRegionAvail().x, height = 48; const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, height}); const ImVec2 after = ImGui::GetCursorScreenPos(); auto draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, {origin.x + width, origin.y + height}, theme::bg1);
    draw->AddLine({origin.x, origin.y + height - .5f}, {origin.x + width, origin.y + height - .5f}, theme::line);
    float x = ui::brand(draw, origin, "Boccia Trainer", theme::ok);
    // The GPU at the right end: what training will run on.
    const std::string gpu = gpuLabel(config_.gpu);
    const float gpuWidth = theme::extent(gpu, theme::caption).x, gpuX = origin.x + width - 14 - gpuWidth;
    theme::write(draw, {gpuX, origin.y + 24 - theme::caption / 2}, theme::text2, gpu, theme::caption);
    draw->AddCircleFilled({gpuX - 10, origin.y + 24}, 3.5f, config_.gpu.nvidia ? theme::ok : theme::warn);
    if (!project_) { ImGui::SetCursorScreenPos(after); return; }
    draw->AddLine({x + .5f, origin.y + 13}, {x + .5f, origin.y + 35}, theme::line2); x += 14;
    ImGui::SetCursorScreenPos({x, origin.y + 9});
    bool clicked = false;
    x += ui::projectButton(project_->name, shown(project_->folder), true, &clicked) + 18;
    mark("##projectButton");
    if (clicked) ImGui::OpenPopup("##projectMenu");
    ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4});
    ImGui::SetNextWindowSizeConstraints({240, 0}, {FLT_MAX, FLT_MAX});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6, 6}); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 4}); ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::line2));
    if (ImGui::BeginPopup("##projectMenu")) {
        const std::string current = shown(project_->folder);
        if (ImGui::MenuItem("새 학습 프로젝트")) later_ = [this] { beginCreate(); };
        if (ImGui::MenuItem("프로젝트 열기")) later_ = [this] { chooseProject(); };
        const bool others = std::any_of(recent_.begin(), recent_.end(), [&](const Json& item) { return item.value("path", "") != current; });
        if (ImGui::BeginMenu("최근 프로젝트", others)) {
            for (const auto& item : recent_) {
                const auto path = item.value("path", ""), label = item.value("name", "프로젝트");
                if (path == current) continue;
                if (ImGui::MenuItem((label + "##" + path).c_str())) later_ = [this, path] { openProject(fromUtf8(path)); };
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("프로젝트 닫기")) later_ = [this] { closeProject(); };
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(); ImGui::PopStyleVar(3);
    struct TabName { Tab tab; const char* name; };
    static const TabName tabs[] = {{Tab::Data, "자료"}, {Tab::Train, "학습"}};
    for (const auto& tab : tabs) {
        const bool on = tab_ == tab.tab;
        const float w = theme::extent(tab.name, theme::base, on ? theme::bold : nullptr).x + 26;
        ImGui::SetCursorScreenPos({x, origin.y});
        if (ImGui::InvisibleButton((std::string("##tab") + tab.name).c_str(), {w, height}) && !on) tab_ = tab.tab;
        mark(tab.name);
        const bool hovered = ImGui::IsItemHovered();
        theme::write(draw, {x + 13, origin.y + 24 - theme::base / 2}, on || hovered ? theme::text : theme::text2, tab.name, theme::base, on ? theme::bold : nullptr);
        if (on) draw->AddRectFilled({x + 9, origin.y + height - 2}, {x + w - 9, origin.y + height}, theme::accent);
        x += w;
    }
    ImGui::SetCursorScreenPos(after);
}
void App::statusBar() {
    const float width = ImGui::GetContentRegionAvail().x; const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, 28}); auto draw = ImGui::GetWindowDrawList();
    draw->AddLine(origin, {origin.x + width, origin.y}, theme::line);
    if (!project_) return;
    const std::string where = ui::tailFit(shown(project_->folder), width * .45f, theme::caption, nullptr);
    const float x = origin.x + width - 14 - theme::extent(where, theme::caption).x;
    theme::write(draw, {x, origin.y + 14 - theme::caption / 2}, theme::text3, where, theme::caption);
    theme::icon(draw, theme::Icon::Folder, {x - 12, origin.y + 14}, 11, theme::text3);
}
void App::welcomePage() {
    std::vector<ui::RecentRow> rows;
    for (const auto& item : recent_)
        rows.push_back({item.value("name", "프로젝트"), item.value("path", ""),
                        "내보내기 " + std::to_string(item.value("exports", 0)) + "개 · 학습 " + std::to_string(item.value("runs", 0)) + "개",
                        theme::text2, 0, item.value("opened", int64_t(0))});
    int chosen = -1; ImVec2 buttons[2]{};
    const auto action = ui::welcome({"Boccia Trainer", "새 학습 프로젝트", "학습 프로젝트 폴더를 끌어 놓아 열기", theme::ok, theme::okFill}, rows, &chosen, buttons);
    drawing_["새 학습 프로젝트"] = buttons[0]; drawing_["폴더에서 열기"] = buttons[1];
    if (action == ui::WelcomeAction::Create) later_ = [this] { beginCreate(); };
    else if (action == ui::WelcomeAction::Open) later_ = [this] { chooseProject(); };
    else if (action == ui::WelcomeAction::Recent) later_ = [this, path = rows[chosen].path] { openProject(fromUtf8(path)); };
}
void App::projectPopups() {
    // New training project: the name, where it goes and the folder that will be made (labeler newproject.png).
    if (createWanted_ && !ImGui::IsPopupOpen("새 학습 프로젝트")) ImGui::OpenPopup("새 학습 프로젝트");
    bool close = false;
    dialogShown_ = false;
    if (theme::beginDialog("새 학습 프로젝트", "새 학습 프로젝트", 600, &close)) {
        dialogShown_ = true;
        if (!createWanted_ || close) { createWanted_ = false; ImGui::CloseCurrentPopup(); }
        const float full = ImGui::GetContentRegionAvail().x;
        theme::fieldLabel("프로젝트 이름");
        theme::textField("##projectName", name_, sizeof name_, full, ImGui::IsWindowAppearing());
        theme::fieldLabel("저장 위치");
        theme::textField("##projectLocation", location_, sizeof location_, full - 100, false, theme::mono);
        ImGui::SameLine(0, 8);
        if (theme::button("찾아보기##projectLocation", {92, 36})) later_ = [this] { chooseLocation(); };
        ImGui::Dummy({0, 2});
        ui::destinationBox(full, name_[0] ? shown(fromUtf8(location_) / fromUtf8(name_)) : std::string());
        if (!createError_.empty()) {
            const ImVec2 line = ImGui::GetCursorScreenPos();
            theme::warning(ImGui::GetWindowDrawList(), {line.x + 7, line.y + 9}, 13, theme::warn);
            ImGui::SetCursorScreenPos({line.x + 22, line.y});
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(theme::warn)); ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + full - 22);
            ImGui::TextUnformatted(createError_.c_str());
            ImGui::PopTextWrapPos(); ImGui::PopStyleColor();
        }
        theme::dialogFooter();
        const bool ready = name_[0] && location_[0];
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        if (theme::footerButton("프로젝트 만들기", "Enter", true, ready) || (ready && enter)) later_ = [this] { createProject(); };
        mark("프로젝트 만들기");
        if (theme::footerButton("취소", "Esc", false)) { createWanted_ = false; ImGui::CloseCurrentPopup(); }
        theme::endDialog();
    }
}
// The error floats below the top bar, like the labeler's, until it is closed.
void App::errorOverlay() {
    if (error_.empty()) return;
    const auto viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({viewport->WorkPos.x + viewport->WorkSize.x / 2, viewport->WorkPos.y + 48}, ImGuiCond_Always, {.5f, 0});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {viewport->WorkSize.x - 40, FLT_MAX});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(theme::rgb(0x2a1d16, 245))); ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::warn));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8); ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1); ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14, 6}); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 4});
    if (ImGui::Begin("##error", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        theme::warning(ImGui::GetWindowDrawList(), {at.x + 6, at.y + 13}, 13, theme::warn);
        ImGui::Dummy({18, 26}); ImGui::SameLine();
        ImGui::AlignTextToFramePadding(); ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::warn), "%s", error_.c_str()); ImGui::SameLine();
        if (ImGui::Button("닫기", {60, 26})) error_.clear();
    }
    ImGui::End();
    ImGui::PopStyleVar(4); ImGui::PopStyleColor(2);
}
void App::draw() {
    drawing_.clear(); ++frames_;
    const auto viewport = ImGui::GetMainViewport(); ImGui::SetNextWindowPos(viewport->WorkPos); ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("Boccia Trainer", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                                            ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    topBar();
    const float body = ImGui::GetContentRegionAvail().y - 28;
    if (!project_) {
        ImGui::BeginChild("ProjectStart", {0, body}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse); welcomePage(); ImGui::EndChild();
    } else {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::bg0);
        ImGui::BeginChild("Page", {0, body});
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    statusBar();
    errorOverlay();
    projectPopups();
    ImGui::PopStyleVar();
    ImGui::End();
    centers_ = drawing_;
    if (later_) { auto action = std::move(later_); later_ = nullptr; action(); }
}

// ---- hidden checks
void App::showForCapture(const std::string& view) {
    if (view == "new-project") beginCreate();
    else if (view == "data") tab_ = Tab::Data;
    else if (view == "run" || view == "result") tab_ = Tab::Train;
    else if (view != "welcome") throw std::runtime_error("알 수 없는 화면: " + view);
}
void App::click(const std::string& label) {
    const auto found = centers_.find(label);
    if (found == centers_.end()) throw std::runtime_error("화면에 없는 단추: " + label);
    auto& io = ImGui::GetIO();
    io.AddFocusEvent(true);
    io.AddMousePosEvent(found->second.x, found->second.y);
    io.AddMouseButtonEvent(0, true);
    mouseUp_ = true;
}
void App::press(ImGuiKey key) { ImGui::GetIO().AddKeyEvent(key, true); keyUp_ = key; }
namespace {
void expect(bool condition, const std::string& message) { if (!condition) throw std::runtime_error("점검 실패: " + message); }
}
bool App::selfCheckStep(const std::string& which, int step) {
    if (which == "start") {
        switch (step) {
        case 0:
            expect(!project_, "the start screen must come first");
            checkFolder_ = fs::temp_directory_path() / ("boccia-trainer-ui-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(checkFolder_);
            config_.location = checkFolder_;   // never Documents in a hidden check
            location_[0] = 0;
            click("새 학습 프로젝트");
            return true;
        case 1:
            expect(createWanted_ && dialogShown_, "새 학습 프로젝트 must open its dialog");
            expect(fromUtf8(location_) == checkFolder_.make_preferred(), "the hidden check's location must be the temporary folder");
            ImGui::GetIO().AddInputCharactersUTF8("점검 프로젝트");
            waitFrames_ = 4;
            return true;
        case 2:
            expect(std::string(name_) == "점검 프로젝트", "the name must be typed into the dialog");
            press(ImGuiKey_Enter);
            return true;
        case 3: {
            expect(project_.has_value() && !createWanted_, "Enter must make and open the project");
            expect(itemCenter("자료").x > 0 && itemCenter("학습").x > 0, "the top bar must show the two tabs");
            const auto file = checkFolder_ / fromUtf8("점검 프로젝트") / "boccia-training.json";
            expect(fs::is_regular_file(file), "the project file must be written");
            project_.reset();
            std::error_code ignored; fs::remove_all(checkFolder_, ignored);
            return false;
        }
        }
        return false;
    }
    throw std::runtime_error("알 수 없는 점검: " + which);
}
}
