#include "trainer_app.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iostream>
#include <set>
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
double memoryGb(const hub::Gpu& gpu);
std::string gpuLabel(const hub::Gpu& gpu) {
    if (!gpu.nvidia) return "NVIDIA GPU 없음";
    const long gb = std::lround(double(gpu.memory) / (1024.0 * 1024 * 1024));
    return gpu.name + " · " + std::to_string(gb) + " GB";
}
}

App::App(Config config) : config_(std::move(config)) {
    std::error_code unreadable;
    if (!config_.recent.empty() && fs::is_regular_file(config_.recent, unreadable)) {
        try {
            std::ifstream input(config_.recent, std::ios::binary);
            auto list = Json::parse(input);
            if (list.is_array()) recent_ = std::move(list);
        } catch (const std::exception&) {}   // a damaged list starts empty
    }
    if (!config_.fakeJobs.empty()) jobs_ = std::make_unique<FakeJobs>(config_.fakeJobs, [] { return glfwGetTime(); });
    if (!config_.open.empty()) openProject(config_.open);
}
const std::string& App::error() const { return error_; }
bool App::canClose() const { return !(jobs_ && jobs_->running()); }
bool App::idle() const { return frames_ >= 3 && !later_ && waitFrames_ == 0 && !mouseUp_ && !keyUp_; }

void App::tick() {
    auto& io = ImGui::GetIO();
    if (mouseUp_) { io.AddMouseButtonEvent(0, false); mouseUp_ = false; waitFrames_ = 4; }
    else if (keyUp_) { io.AddKeyEvent(*keyUp_, false); keyUp_.reset(); waitFrames_ = 4; }
    else if (waitFrames_ > 0) --waitFrames_;
    if (jobs_) jobs_->tick();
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
        choices_ = choicesFrom(project_->settings, memoryGb(config_.gpu));
        reload();
        remember();
    } catch (const std::exception& failure) { error_ = failure.what(); }
}
void App::closeProject() { remember(); project_.reset(); tab_ = Tab::Data; reads_.clear(); merged_ = {}; view_ = {}; }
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
// Called from GLFW's drop callback: nothing may leave it as an exception.
void App::dropped(std::vector<fs::path> paths) {
    if (paths.empty()) return;
    try {
        if (!project_) {
            const auto& folder = paths.front();
            std::error_code unreadable;
            if (fs::is_regular_file(folder / "boccia-training.json", unreadable)) openProject(folder);
            else error_ = "학습 프로젝트 폴더가 아닙니다: " + shown(folder);
            return;
        }
        if (tab_ == Tab::Data) addExports(std::move(paths));
    } catch (const std::exception& failure) { error_ = failure.what(); }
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
    x += ui::projectButton(project_->name, shown(project_->folder), canClose(), &clicked) + 18;
    mark("##projectButton");
    if (clicked) ImGui::OpenPopup("##projectMenu");
    ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4});
    ImGui::SetNextWindowSizeConstraints({240, 0}, {FLT_MAX, FLT_MAX});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6, 6}); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 4}); ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::line2));
    projectMenuShown_ = false;
    if (ImGui::BeginPopup("##projectMenu")) {
        projectMenuShown_ = true;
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
    if (tab_ == Tab::Data) dataStatus(draw, origin); else trainStatus(draw, origin);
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
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28, 22});
        ImGui::BeginChild("Page", {0, body}, ImGuiChildFlags_AlwaysUseWindowPadding);
        if (tab_ == Tab::Data) dataPage(); else trainPage();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    statusBar();
    errorOverlay();
    projectPopups();
    closeDialog();
    ImGui::PopStyleVar();
    ImGui::End();
    centers_ = drawing_;
    // An action that fails leaves its error on the screen; it never ends the frame or the window.
    if (later_) { auto action = std::move(later_); later_ = nullptr; try { action(); } catch (const std::exception& failure) { error_ = failure.what(); } }
}

// ---- the 자료 tab (design/trainer/shots/data.png)
namespace {
// The trainer's split colours follow its mockup (PLAN-2.md decision 2): train, validation, test.
constexpr ImU32 splitColors[3] = {theme::rgb(0x5b9dff), theme::rgb(0xf5b544), theme::rgb(0xc084fc)};
constexpr ImU32 splitSoft[3] = {theme::rgb(0x5b9dff, 46), theme::rgb(0xf5b544, 41), theme::rgb(0xc084fc, 41)};
constexpr const char* splitLabels[3] = {"학습", "검증", "평가"};
std::string grouped(long long value) {
    std::string digits = std::to_string(value < 0 ? -value : value), result;
    for (size_t i = 0; i < digits.size(); ++i) { if (i && (digits.size() - i) % 3 == 0) result += ','; result += digits[i]; }
    return value < 0 ? "-" + result : result;
}
int splitIndex(const std::string& split) {
    for (int i = 0; i < 3; ++i) if (split == splitNames[size_t(i)]) return i;
    return -1;
}
}
// The mockup's segmented control (.seg): a dark box, 24 px buttons with soft colour when on. colors null: a neutral on.
// Returns the index pressed, or -1. ids gets the centre of each button under "<id>/<label>".
static int segment(const std::string& id, int value, const char* const* labels, int count, const ImU32* colors, const ImU32* soft,
            std::map<std::string, ImVec2>& ids) {
    auto draw = ImGui::GetWindowDrawList(); const ImVec2 at = ImGui::GetCursorScreenPos();
    float width = 2 * 3 + float(count - 1) * 2;
    std::vector<float> widths;
    for (int i = 0; i < count; ++i) { widths.push_back(theme::extent(labels[i], theme::caption).x + 22); width += widths.back(); }
    draw->AddRectFilled(at, {at.x + width, at.y + 30}, theme::bg0, 7); draw->AddRect(at, {at.x + width, at.y + 30}, theme::line, 7);
    int pressed = -1; float x = at.x + 3;
    for (int i = 0; i < count; ++i) {
        ImGui::SetCursorScreenPos({x, at.y + 3});
        if (ImGui::InvisibleButton((id + "/" + labels[i]).c_str(), {widths[size_t(i)], 24}) && i != value) pressed = i;
        const bool hovered = ImGui::IsItemHovered();
        ids[id + "/" + labels[i]] = {x + widths[size_t(i)] / 2, at.y + 15};
        const bool on = i == value;
        if (on) draw->AddRectFilled({x, at.y + 3}, {x + widths[size_t(i)], at.y + 27}, colors ? soft[i] : theme::bg4, 5);
        const ImU32 ink = on ? (colors ? colors[i] : theme::text) : hovered ? theme::text2 : theme::text3;
        theme::write(draw, {x + 11, at.y + 15 - theme::caption / 2}, ink, labels[i], theme::caption);
        x += widths[size_t(i)] + 2;
    }
    ImGui::SetCursorScreenPos(at); ImGui::Dummy({width, 30});
    return pressed;
}
void App::save() {
    try { saveProject(*project_); } catch (const std::exception& failure) { error_ = failure.what(); }
}
void App::reload() {
    if (!project_) return;
    const auto started = std::chrono::steady_clock::now();
    reads_ = readExports(project_->exports);
    std::vector<ExportInfo> infos;
    for (const auto& read : reads_) if (read.ok) infos.push_back(read.info);
    merged_ = merge(infos);
    resolved_ = resolveAssignment(merged_, project_->assignment);
    view_ = buildDataView(reads_, merged_, resolved_);
    if (config_.hidden)
        std::cout << "reload " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() << " ms · exports "
                  << view_.exports << " · images " << view_.images << std::endl;
}
void App::addExports(std::vector<fs::path> chosen) {
    if (!project_) return;
    const auto key = [](const fs::path& folder) {
        auto text = fs::absolute(folder).lexically_normal().generic_wstring();
        std::transform(text.begin(), text.end(), text.begin(), ::towlower);
        while (!text.empty() && text.back() == L'/') text.pop_back();
        return text;
    };
    size_t added = 0;
    for (const auto& folder : chosen) {
        std::error_code unreadable;
        if (!fs::is_directory(folder, unreadable)) continue;   // a file dropped on the tab is not an export
        try {
            for (const auto& found : exportFoldersIn(folder)) {
                if (std::any_of(project_->exports.begin(), project_->exports.end(), [&](const fs::path& known) { return key(known) == key(found); })) continue;
                project_->exports.push_back(fs::absolute(found).lexically_normal());
                ++added;
            }
        } catch (const std::exception& failure) { error_ = failure.what(); }
    }
    if (!added) return;
    save();
    reload();
    // Decision 5: with nothing assigned yet, the first exports get the proposal at once.
    const auto withImages = std::count_if(merged_.units.begin(), merged_.units.end(), [](const Unit& unit) { return unit.images > 0; });
    if (project_->assignment.empty() && withImages >= 3) proposeAll();
}
void App::removeExport(size_t index) {
    if (!project_ || index >= project_->exports.size()) return;
    // The units only this export had lose their split; a unit another export still has keeps it.
    std::set<std::string> ids;
    if (index < reads_.size() && reads_[index].ok)
        for (const auto& item : reads_[index].info.items) ids.insert(reads_[index].info.projectId + "/" + item.recording);
    project_->exports.erase(project_->exports.begin() + std::ptrdiff_t(index));
    reload();
    std::set<std::string> kept;
    for (const auto& unit : merged_.units) { kept.insert(unit.id); kept.insert(unit.aliases.begin(), unit.aliases.end()); }
    for (const auto& id : ids) if (!kept.contains(id)) project_->assignment.erase(id);
    save();
    reload();
}
void App::assign(const std::string& unit, const std::string& split) {
    if (!project_) return;
    // The unit's aliases give up their own entries, so the unit and its aliases agree from now on.
    for (const auto& merged : merged_.units)
        if (merged.id == unit) for (const auto& alias : merged.aliases) project_->assignment.erase(alias);
    project_->assignment[unit] = split;
    save();
    reload();
}
void App::proposeAll() {
    if (!project_) return;
    try { project_->assignment = proposeSplit(merged_.units); } catch (const std::exception& failure) { error_ = failure.what(); return; }
    save();
    reload();
}
void App::dataPage() {
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos(); const float width = ImGui::GetContentRegionAvail().x;
    // The heading, the counts and the two buttons.
    theme::write(draw, {origin.x, origin.y + 14 - 10}, theme::text, "자료", theme::heading, theme::bold);
    float right = origin.x + width;
    const auto buttonWidth = [](const char* label) { return theme::extent(label, theme::base).x + 22 + 22; };
    const float addWidth = buttonWidth("내보내기 추가"), proposeWidth = buttonWidth("자동 배분");
    right -= addWidth;
    ImGui::SetCursorScreenPos({right, origin.y});
    if (theme::button("내보내기 추가", {addWidth, 28}, false, theme::Icon::Plus))
        later_ = [this] { addExports(ui::pick(L"라벨러 내보내기 폴더 추가", true, true)); };
    mark("내보내기 추가");
    right -= 8 + proposeWidth;
    ImGui::SetCursorScreenPos({right, origin.y});
    const auto withImages = std::count_if(merged_.units.begin(), merged_.units.end(), [](const Unit& unit) { return unit.images > 0; });
    if (theme::button("자동 배분", {proposeWidth, 28}, false, theme::Icon::Refresh, withImages >= 3)) later_ = [this] { proposeAll(); };
    mark("자동 배분");
    const std::string counts = "내보내기 " + grouped(view_.exports) + "개 · 이미지 " + grouped(view_.images) + "장 · 공 " + grouped(view_.balls) + "개";
    theme::write(draw, {right - 14 - theme::extent(counts, theme::caption).x, origin.y + 14 - theme::caption / 2}, theme::text3, counts, theme::caption);
    float y = origin.y + 28 + 16;
    // The split card: each split's colour, name, images and percent, then the stacked bar.
    {
        const ImVec2 a{origin.x, y}, b{origin.x + width, y + 46};
        draw->AddRectFilled(a, b, theme::bg1, 10); draw->AddRect(a, b, theme::line, 10);
        const auto percents = splitPercents(view_.split);
        float x = a.x + 16; const float mid = y + 23;
        for (int i = 0; i < 3; ++i) {
            draw->AddRectFilled({x, mid - 5}, {x + 10, mid + 5}, splitColors[i], 3); x += 18;
            theme::write(draw, {x, mid - theme::caption / 2}, theme::text2, splitLabels[i], theme::caption); x += theme::extent(splitLabels[i], theme::caption).x + 8;
            const std::string images = grouped(view_.split[size_t(i)]);
            theme::write(draw, {x, mid - 15.f / 2}, theme::text, images, 15, theme::mono); x += theme::extent(images, 15, theme::mono).x + 8;
            const std::string percent = std::to_string(percents[size_t(i)]) + "%";
            theme::write(draw, {x, mid - theme::caption / 2}, theme::text3, percent, theme::caption); x += theme::extent(percent, theme::caption).x + 18;
        }
        const float barEnd = b.x - 16, total = float(view_.split[0] + view_.split[1] + view_.split[2]);
        draw->AddRectFilled({x, mid - 4}, {barEnd, mid + 4}, theme::bg4, 4);
        if (total > 0) {
            float from = x;
            for (int i = 0; i < 3; ++i) {
                const float to = from + (barEnd - x) * float(view_.split[size_t(i)]) / total;
                if (to > from) draw->AddRectFilled({from, mid - 4}, {to, mid + 4}, splitColors[i], 4,
                                                   i == 0 ? ImDrawFlags_RoundCornersLeft : i == 2 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone);
                from = to;
            }
        }
        y += 46 + 14;
    }
    // The table: a heading row, then for each export its group row and its units.
    float tableHeight = 32;
    for (const auto& group : view_.groups) tableHeight += 36 + 44 * float(group.rows.size());
    const ImVec2 a{origin.x, y}, b{origin.x + width, y + tableHeight};
    draw->AddRectFilled(a, b, theme::bg1, 10);
    const float left = a.x + 16, inner = width - 32, nameEnd = left + inner - 110 - 110 - 230;
    const float imagesEnd = nameEnd + 110, ballsEnd = imagesEnd + 110, assignX = ballsEnd + 28;
    draw->AddRectFilled(a, {b.x, y + 32}, theme::bg2, 10, ImDrawFlags_RoundCornersTop);
    draw->AddLine({a.x, y + 31.5f}, {b.x, y + 31.5f}, theme::line);
    const float headMid = y + 16 - theme::caption / 2;
    theme::write(draw, {left, headMid}, theme::text3, "자료", theme::caption);
    theme::write(draw, {imagesEnd - theme::extent("이미지", theme::caption).x, headMid}, theme::text3, "이미지", theme::caption);
    theme::write(draw, {ballsEnd - theme::extent("공", theme::caption).x, headMid}, theme::text3, "공", theme::caption);
    theme::write(draw, {assignX, headMid}, theme::text3, "배정", theme::caption);
    y += 32;
    for (size_t g = 0; g < view_.groups.size(); ++g) {
        const auto& group = view_.groups[g];
        const bool last = g + 1 == view_.groups.size() && group.rows.empty();
        draw->AddRectFilled({a.x, y}, {b.x, y + 36}, theme::bg2, last ? 10.f : 0.f, last ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_None);
        if (!last) draw->AddLine({a.x, y + 35.5f}, {b.x, y + 35.5f}, theme::line);
        const float mid = y + 18;
        theme::icon(draw, theme::Icon::Folder, {left + 7, mid}, 13, theme::text3);
        float x = left + 24;
        theme::write(draw, {x, mid - theme::caption / 2}, theme::text, group.name, theme::caption, theme::bold); x += theme::extent(group.name, theme::caption, theme::bold).x + 10;
        if (group.missing) {
            theme::write(draw, {x, mid - theme::caption / 2}, theme::warn, "없음", theme::caption);
            if (!group.error.empty() && ImGui::IsMouseHoveringRect({x, y}, {x + 40, y + 36})) ImGui::SetTooltip("%s", group.error.c_str());
        } else theme::write(draw, {x, mid - theme::caption / 2}, theme::text2, group.projectName, theme::caption);
        // 빼기 at the right end while the row is under the mouse (decision 6); the count steps aside for it.
        const std::string removeLabel = "빼기";
        const float removeWidth = theme::extent(removeLabel, theme::caption).x + 20;
        ImGui::SetCursorScreenPos({b.x - 16 - removeWidth, y + 6});
        const bool removed = ImGui::InvisibleButton(("##remove" + std::to_string(g)).c_str(), {removeWidth, 24});
        drawing_["빼기:" + std::to_string(g)] = {b.x - 16 - removeWidth / 2, y + 18};
        const bool rowHovered = ImGui::IsMouseHoveringRect({a.x, y}, {b.x, y + 36}) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (removed) later_ = [this, g] { removeExport(g); };
        std::string summary;
        if (group.captures) summary = "촬영 " + grouped(group.captures) + "개";
        if (group.folders) summary += (summary.empty() ? "" : " · ") + std::string("폴더 ") + grouped(group.folders) + "개";
        if (!group.missing) summary += (summary.empty() ? "" : " · ") + grouped(group.images) + "장";
        if (rowHovered) {
            const ImVec2 r{b.x - 16 - removeWidth, y + 6};
            draw->AddRectFilled(r, {r.x + removeWidth, r.y + 24}, ImGui::IsItemHovered() ? theme::bg4 : theme::bg3, 6);
            draw->AddRect(r, {r.x + removeWidth, r.y + 24}, theme::line2, 6);
            theme::write(draw, {r.x + 10, mid - theme::caption / 2}, theme::text, removeLabel, theme::caption);
        } else if (!summary.empty())
            theme::write(draw, {b.x - 16 - theme::extent(summary, theme::caption).x, mid - theme::caption / 2}, theme::text3, summary, theme::caption);
        y += 36;
        for (size_t r = 0; r < group.rows.size(); ++r) {
            const auto& row = group.rows[r];
            const bool lastRow = g + 1 == view_.groups.size() && r + 1 == group.rows.size();
            if (!lastRow) draw->AddLine({a.x, y + 43.5f}, {b.x, y + 43.5f}, theme::line);
            const float rowMid = y + 22;
            // A grey tile for a capture, a green one for a folder of images (decision 3).
            const bool capture = row.kind == "capture";
            const ImU32 light = capture ? theme::rgb(0x3a4250) : theme::rgb(0x2c4a3a), dark = capture ? theme::rgb(0x232831) : theme::rgb(0x1f2a24);
            draw->AddRectFilledMultiColor({left, rowMid - 14}, {left + 44, rowMid + 14}, light, light, dark, light);
            float tx = left + 44 + 12;
            const std::string sub = capture ? "카메라 " + std::to_string(row.cameras) + "대" : "일반 이미지";
            const float titleRoom = nameEnd - tx - 12 - theme::extent(sub, theme::caption).x - 8;
            const std::string title = ui::tailFit(row.title, std::max(20.f, titleRoom), theme::base, theme::bold);
            theme::write(draw, {tx, rowMid - theme::base / 2}, theme::text, title, theme::base, theme::bold);
            tx += theme::extent(title, theme::base, theme::bold).x + 8;
            theme::write(draw, {tx, rowMid - theme::caption / 2 + 1}, theme::text3, sub, theme::caption);
            const std::string images = grouped(row.images), balls = grouped(row.balls);
            theme::write(draw, {imagesEnd - theme::extent(images, theme::base, theme::mono).x, rowMid - theme::base / 2}, theme::text, images, theme::base, theme::mono);
            theme::write(draw, {ballsEnd - theme::extent(balls, theme::base, theme::mono).x, rowMid - theme::base / 2}, theme::text, balls, theme::base, theme::mono);
            ImGui::SetCursorScreenPos({assignX, rowMid - 15});
            const int pressed = segment(row.unit, splitIndex(row.split), splitLabels, 3, splitColors, splitSoft, drawing_);
            if (pressed >= 0) later_ = [this, unit = row.unit, pressed] { assign(unit, splitNames[size_t(pressed)]); };
            y += 44;
        }
    }
    draw->AddRect(a, b, theme::line, 10);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy({width, y - origin.y});
}
// The status line of the 자료 tab: the images counted once, then each problem with its count; the warnings list their
// items when the mouse is over them.
void App::dataStatus(ImDrawList* draw, ImVec2 origin) {
    float x = origin.x + 14; const float mid = origin.y + 14 - theme::caption / 2;
    const auto part = [&](const std::string& text, ImU32 color, const std::vector<std::string>* tip) {
        theme::write(draw, {x, mid}, color, text, theme::caption);
        const float w = theme::extent(text, theme::caption).x;
        if (tip && !tip->empty() && ImGui::IsMouseHoveringRect({x, origin.y}, {x + w, origin.y + 28})) {
            std::string lines;
            for (size_t i = 0; i < tip->size() && i < 20; ++i) lines += (i ? "\n" : "") + (*tip)[i];
            ImGui::SetTooltip("%s", lines.c_str());
        }
        x += w;
    };
    part("이미지 " + grouped(view_.images) + "장 · 같은 이미지는 한 번만 셈", theme::text3, nullptr);
    std::vector<std::string> unassigned, missing, different, joined;
    for (const auto& group : view_.groups) {
        if (group.missing) missing.push_back(shown(group.folder));
        for (const auto& row : group.rows) if (row.split.empty() && row.images > 0) unassigned.push_back(row.title);
    }
    std::vector<std::string> conflicts;
    for (const auto& id : view_.conflicts)
        for (const auto& unit : merged_.units) if (unit.id == id) conflicts.push_back(unit.title);
    for (const auto& warning : view_.warnings) {
        if (warning.starts_with("같은 프레임의 이미지가")) different.push_back(warning);
        else if (warning.starts_with("같은 이미지가 있는 자료를")) joined.push_back(warning);
    }
    if (view_.unassigned) part(" · 배정 안 됨 " + grouped(view_.unassigned), theme::hold, &unassigned);
    if (!view_.conflicts.empty()) part(" · 배정 엇갈림 " + grouped(static_cast<long long>(view_.conflicts.size())), theme::hold, &conflicts);
    if (view_.missing) part(" · 없는 내보내기 " + grouped(view_.missing), theme::hold, &missing);
    if (view_.differentImages) part(" · 다른 이미지 " + grouped(view_.differentImages), theme::hold, &different);
    if (view_.joined) part(" · 합친 자료 " + grouped(view_.joined), theme::hold, &joined);
}

// ---- the 학습 tab (design/trainer/shots/run.png, result.png)
namespace {
double memoryGb(const hub::Gpu& gpu) {   // the rounded value the top bar shows (decision 9); 16 without a GPU to show the usual defaults
    const double gb = double(std::lround(double(gpu.memory) / (1024.0 * 1024 * 1024)));
    return gb > 0 ? gb : 16;
}
const ModelSpec* specOf(const std::string& model) {
    for (const auto& spec : modelSpecs) if (model == spec.id) return &spec;
    return nullptr;
}
std::string modelName(const ModelChoice& choice) {   // "YOLO26 n", "D-FINE-S"
    const auto* spec = specOf(choice.model);
    if (!spec) return choice.model;
    return spec->yolo ? std::string(spec->name) + " " + choice.size : std::string(spec->name);
}
ImU32 faded(ImU32 color, bool on) {   // an unchosen model is drawn at 45% (.off)
    if (on) return color;
    const ImU32 alpha = (color >> IM_COL32_A_SHIFT) & 0xFF;
    return (color & ~IM_COL32_A_MASK) | (ImU32(alpha * .45f) << IM_COL32_A_SHIFT);
}
// A pill: outlined, or filled softly with coloured text (.pill, .pill.ok/.ac/.hd). Returns its width; right-aligned at x.
float pill(ImDrawList* draw, float right, float mid, const std::string& text, ImU32 ink, ImU32 fill, ImU32 outline = theme::line2) {
    const float w = theme::extent(text, theme::caption).x + 18;
    const ImVec2 a{right - w, mid - 10}, b{right, mid + 10};
    if (fill) draw->AddRectFilled(a, b, fill, 10); else draw->AddRect(a, b, outline, 10);
    theme::write(draw, {a.x + 9, mid - theme::caption / 2}, ink, text, theme::caption);
    return w;
}
struct StateLook { ImU32 ink, fill, outline; };
StateLook lookOf(RunState state) {
    switch (state) {
    case RunState::Running: return {theme::accent, theme::accentSoft, 0};
    case RunState::Done: return {theme::ok, theme::okSoft, 0};
    case RunState::Stopped: return {theme::hold, theme::holdSoft, 0};
    case RunState::Failed: return {theme::warn, 0, theme::warn};
    case RunState::Waiting: break;
    }
    return {theme::text2, 0, theme::line2};
}
}
void App::saveChoices() {
    if (!project_) return;
    if (!project_->settings.is_object()) project_->settings = Json::object();
    project_->settings["models"] = choicesJson(choices_)["models"];
    save();
}
std::vector<std::string> App::blockers() const {
    std::vector<std::string> reasons;
    if (view_.unassigned) reasons.push_back("배정 안 됨 " + grouped(view_.unassigned));
    if (!view_.conflicts.empty()) reasons.push_back("배정 엇갈림 " + grouped(static_cast<long long>(view_.conflicts.size())));
    if (view_.missing) reasons.push_back("없는 내보내기 " + grouped(view_.missing));
    if (!view_.ready && reasons.empty()) reasons.push_back("빈 분할");
    if (!config_.gpu.nvidia) reasons.push_back("NVIDIA GPU 없음");
    return reasons;
}
void App::startTraining() {
    if (!project_ || !jobs_ || jobs_->running() || !view_.ready || !config_.gpu.nvidia) return;
    std::vector<ModelChoice> chosen;
    for (const auto& choice : choices_) {
        const auto* spec = specOf(choice.model);
        if (choice.on && spec && (spec->yolo ? view_.yolo : view_.coco)) chosen.push_back(choice);
    }
    if (chosen.empty()) return;
    try {
        checkAssignment(merged_, resolved_.assignment);
        std::vector<ExportInfo> infos;
        for (const auto& read : reads_) if (read.ok) infos.push_back(read.info);
        const auto dataset = writeDataset(project_->folder, infos, merged_, resolved_.assignment);
        jobs_->start(chosen, dataset);
        selectedRun_ = 0;
    } catch (const std::exception& failure) { error_ = failure.what(); }
}
void App::stopTraining() { if (jobs_) jobs_->stop(); }
void App::selectRunForCapture(int index) { selectedRun_ = std::max(0, index); }
void App::askClose() { closeAsked_ = true; }

// The 새 학습 panel: the four models with their settings, the split counts and the start or stop button.
void App::modelPanel(float height) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::bg1)); ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::line));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10); ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {16, 14});
    ImGui::BeginChild("NewRun", {372, height}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    auto draw = ImGui::GetWindowDrawList();
    const float width = ImGui::GetContentRegionAvail().x; ImVec2 at = ImGui::GetCursorScreenPos();
    theme::write(draw, at, theme::text2, "새 학습", theme::caption, theme::bold);
    theme::write(draw, {at.x + width - theme::extent("차례로 학습", theme::caption).x, at.y}, theme::text3, "차례로 학습", theme::caption);
    float y = at.y + 16 + 10;
    const bool locked = jobs_ && jobs_->running();
    bool changed = false;
    for (size_t m = 0; m < choices_.size(); ++m) {
        auto& choice = choices_[m];
        const auto* spec = specOf(choice.model);
        if (!spec) continue;
        const bool available = spec->yolo ? view_.yolo : view_.coco, on = choice.on;
        const float top = y + 10;
        // The box, the name with its source, the format pill.
        ImGui::SetCursorScreenPos({at.x, top + 11});
        ImGui::PushID(int(m));
        if (ImGui::InvisibleButton("##model", {16, 16}) && available && !locked) { choice.on = !choice.on; changed = true; }
        mark(std::string(spec->name) + "/선택");
        const ImVec2 box{at.x, top + 11};
        if (on) { draw->AddRectFilled(box, {box.x + 16, box.y + 16}, available ? theme::accent : theme::bg4, 4); theme::check(draw, {box.x + 8, box.y + 8}, 11, available ? theme::ink : theme::text2); }
        else draw->AddRect(box, {box.x + 16, box.y + 16}, faded(theme::line2, available), 4, 0, 1.5f);
        theme::write(draw, {at.x + 26, top + 1}, faded(theme::text, on), spec->name, 13, theme::bold);
        theme::write(draw, {at.x + 26, top + 21}, faded(theme::text3, on), spec->source, theme::caption);
        pill(draw, at.x + width, top + 19, spec->yolo ? "YOLO" : "COCO 검출", faded(theme::text2, on), 0, faded(theme::line2, on));
        // The options: size, epochs and input for YOLO26; epochs and batch for the others.
        float x = at.x + 26; const float row = top + 37.5f + 10 + 6;
        const auto label = [&](const char* text) {
            theme::write(draw, {x, row + 15 - theme::caption / 2}, faded(theme::text3, on), text, theme::caption);
            x += theme::extent(text, theme::caption).x + 8;
        };
        const auto number = [&](const char* id, int* value, int low, int high, int multiple) {
            const ImVec2 a{x, row + 2}, b{x + 58, row + 28};
            draw->AddRectFilled(a, b, faded(theme::bg0, on), 6); draw->AddRect(a, b, faded(theme::line2, on), 6);
            ImGui::SetCursorScreenPos({a.x + 1, a.y + 1});
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0)); ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7, 3});
            ImGui::PushFont(theme::mono, theme::px(theme::caption));
            ImGui::SetNextItemWidth(56);
            ImGui::BeginDisabled(locked);
            int edited = *value;
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
            ImGui::InputScalar(id, ImGuiDataType_S32, &edited, nullptr, nullptr, "%d", ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
            const bool editing = ImGui::IsItemActive();
            ImGui::PopStyleColor();
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                edited = std::clamp(edited, low, high);
                if (multiple > 1) edited = std::clamp((edited + multiple / 2) / multiple * multiple, low, high);
                if (edited != *value) { *value = edited; changed = true; }
            }
            ImGui::EndDisabled();
            ImGui::PopFont(); ImGui::PopStyleVar(); ImGui::PopStyleColor();
            if (editing) {   // ImGui's own text while typing, in the field's colours
                draw->AddRectFilled({a.x + 1, a.y + 1}, {b.x - 1, b.y - 1}, theme::bg0, 6);
                theme::write(draw, {a.x + 8, row + 15 - theme::caption / 2}, theme::text, std::to_string(edited), theme::caption, theme::mono);
            } else {
                const std::string text = std::to_string(*value);
                theme::write(draw, {b.x - 8 - theme::extent(text, theme::caption, theme::mono).x, row + 15 - theme::caption / 2}, faded(theme::text, on), text, theme::caption, theme::mono);
            }
            x += 58 + 8;
        };
        if (spec->yolo) {
            static const char* const sizes[] = {"n", "s"};
            ImGui::SetCursorScreenPos({x, row});
            if (const int pressed = segment(std::string(spec->id) + "/size", choice.size == "s" ? 1 : 0, sizes, 2, nullptr, nullptr, drawing_); pressed >= 0 && !locked) {
                choice.size = sizes[pressed]; changed = true;
            }
            x += theme::extent("n", theme::caption).x + theme::extent("s", theme::caption).x + 44 + 8 + 8 + 8;
            label("에폭"); number("##epochs", &choice.epochs, 1, 1000, 1);
            label("입력"); number("##input", &choice.input, 320, 2560, 32);
        } else {
            label("에폭"); number("##epochs", &choice.epochs, 1, 1000, 1);
            label("배치"); number("##batch", &choice.batch, 1, 64, 1);
        }
        ImGui::PopID();
        y = row + 30 + 10;
        if (m + 1 < choices_.size()) draw->AddLine({at.x, y - .5f}, {at.x + width, y - .5f}, theme::line);
    }
    if (changed) saveChoices();
    // The images of each split.
    y += 14;
    for (int i = 0; i < 3; ++i) {
        theme::write(draw, {at.x, y}, theme::text2, splitLabels[i], theme::caption);
        const std::string count = grouped(view_.split[size_t(i)]) + "장";
        theme::write(draw, {at.x + width - theme::extent(count, theme::caption, theme::mono).x, y}, theme::text, count, theme::caption, theme::mono);
        y += 23;
    }
    y += 14 - 6;
    // 학습 시작 · N개, or 중단 while a run goes.
    ImGui::SetCursorScreenPos({at.x, y});
    if (jobs_ && jobs_->running()) {
        if (theme::button("중단##stopTraining", {width, 40})) later_ = [this] { stopTraining(); };
        mark("중단");
    } else {
        const auto count = std::count_if(choices_.begin(), choices_.end(), [&](const ModelChoice& choice) {
            const auto* spec = specOf(choice.model); return choice.on && spec && (spec->yolo ? view_.yolo : view_.coco); });
        const auto reasons = blockers();
        const bool enabled = jobs_ && count > 0 && reasons.empty();
        const std::string text = "학습 시작 · " + std::to_string(count) + "개";
        if (theme::button((text + "##startTraining").c_str(), {width, 40}, true, theme::Icon::Right, enabled)) later_ = [this] { startTraining(); };
        mark("학습 시작");
        startLabel_ = text; startEnabled_ = enabled;
        if (jobs_ && !reasons.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            std::string tip;
            for (const auto& reason : reasons) tip += (tip.empty() ? "" : "\n") + reason;
            ImGui::SetTooltip("%s", tip.c_str());
        }
    }
    ImGui::SetCursorScreenPos({at.x, y + 40}); ImGui::Dummy({width, 0});
    ImGui::EndChild();
    ImGui::PopStyleVar(2); ImGui::PopStyleColor(2);
}
// The run history: started, title, state; a click chooses the run shown below.
void App::runList() {
    const auto runs = jobs_ ? jobs_->runs() : std::vector<RunSummary>{};
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos(); const float width = ImGui::GetContentRegionAvail().x, height = 40 * float(runs.size());
    draw->AddRectFilled(at, {at.x + width, at.y + height}, theme::bg1, 10);
    for (size_t i = 0; i < runs.size(); ++i) {
        const auto& run = runs[i]; const float y = at.y + 40 * float(i), mid = y + 20;
        ImGui::SetCursorScreenPos({at.x, y});
        if (ImGui::InvisibleButton(("##run" + run.id).c_str(), {width, 40})) selectedRun_ = int(i);
        if (int(i) == selectedRun_) {
            const ImDrawFlags corners = (i == 0 ? ImDrawFlags_RoundCornersTop : 0) | (i + 1 == runs.size() ? ImDrawFlags_RoundCornersBottom : 0);
            draw->AddRectFilled({at.x, y}, {at.x + width, y + 40}, theme::bg2, corners ? 10.f : 0.f, corners ? corners : ImDrawFlags_RoundCornersNone);
            draw->AddRectFilled({at.x, y + (i == 0 ? 4.f : 0.f)}, {at.x + 3, y + 40 - (i + 1 == runs.size() ? 4.f : 0.f)}, theme::accent);
        }
        if (i + 1 < runs.size()) draw->AddLine({at.x, y + 39.5f}, {at.x + width, y + 39.5f}, theme::line);
        theme::write(draw, {at.x + 14, mid - theme::caption / 2}, theme::text3, startedLabel(run.started), theme::caption, theme::mono);
        theme::write(draw, {at.x + 14 + 150, mid - 13.f / 2}, theme::text, runTitle(run.choice), 13);
        const auto look = lookOf(run.state);
        pill(draw, at.x + width - 14, mid, stateLabel(run), look.ink, look.fill, look.outline);
    }
    draw->AddRect(at, {at.x + width, at.y + height}, theme::line, 10);
    ImGui::SetCursorScreenPos(at); ImGui::Dummy({width, height});
}
void App::progressPanel(const RunSummary& run, const RunDetail& detail) {
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos(); const float width = ImGui::GetContentRegionAvail().x;
    const int total = std::max(1, run.choice.epochs), epoch = run.state == RunState::Done ? total : run.epoch;
    const std::string big = std::to_string(epoch) + " / " + std::to_string(total);
    float y = at.y + 4;
    theme::write(draw, {at.x, y}, theme::text, big, 26, theme::mono);
    theme::write(draw, {at.x + theme::extent(big, 26, theme::mono).x + 10, y + 26 * .3f}, theme::text3, "에폭", theme::base);
    y += 34 + 10;
    draw->AddRectFilled({at.x, y}, {at.x + width, y + 6}, theme::bg4, 3);
    draw->AddRectFilled({at.x, y}, {at.x + width * float(epoch) / float(total), y + 6}, run.state == RunState::Stopped ? theme::hold : theme::accent, 3);
    y += 6 + 12;
    const auto progress = progressOf(run, detail);
    char map[16]; std::snprintf(map, sizeof map, "%.3f", progress.bestMap);
    const std::string facts[4][2] = {{"검증 mAP50-95", detail.epochs.empty() ? "—" : map}, {"최고 에폭", progress.bestEpoch ? std::to_string(progress.bestEpoch) : "—"},
                                     {"지난 시간", detail.epochs.empty() ? "—" : durationLabel(progress.elapsed, false)},
                                     {"남은 시간", run.state == RunState::Running && !detail.epochs.empty() ? durationLabel(progress.remaining, true) : "—"}};
    float x = at.x;
    for (const auto& fact : facts) {
        theme::write(draw, {x, y}, theme::text3, fact[0], theme::caption);
        theme::write(draw, {x, y + 17}, theme::text, fact[1], 15, theme::mono);
        x += std::max(theme::extent(fact[0], theme::caption).x, theme::extent(fact[1], 15, theme::mono).x) + 28;
    }
    y += 17 + 20 + 14;
    // The validation curve (decision 14).
    draw->AddLine({at.x, y + .5f}, {at.x + width, y + .5f}, theme::line);
    y += 10;
    const float w = std::min(760.f, width), h = 96;
    double lowest = 1;
    for (const auto& point : detail.epochs) lowest = std::min(lowest, point.map5095);
    const double low = std::min(.6, std::floor(lowest * 10) / 10), middle = (low + 1) / 2;
    const auto xs = [&](int e) { return at.x + 8 + float(e - 1) * (w - 16) / float(std::max(1, total - 1)); };
    const auto ys = [&](double v) { return y + h - 6 - float((v - low) / (1 - low)) * (h - 14); };
    for (const double level : {1.0, middle}) draw->AddLine({at.x + 8, ys(level)}, {at.x + w - 8, ys(level)}, theme::line);
    char top[8], mid[8]; std::snprintf(top, sizeof top, "%.1f", 1.0); std::snprintf(mid, sizeof mid, "%.1f", middle);
    theme::write(draw, {at.x + w - 8 - theme::extent(top, theme::tiny).x, ys(1) + 12 - theme::tiny}, theme::text3, top, theme::tiny);
    theme::write(draw, {at.x + w - 8 - theme::extent(mid, theme::tiny).x, ys(middle) - 4 - theme::tiny}, theme::text3, mid, theme::tiny);
    if (!detail.epochs.empty()) {
        std::vector<ImVec2> points;
        for (const auto& point : detail.epochs) points.push_back({xs(point.epoch), ys(point.map5095)});
        draw->AddPolyline(points.data(), int(points.size()), theme::accent, ImDrawFlags_None, 2);
        draw->AddCircleFilled(points.back(), 3.5f, theme::accent);
    }
    ImGui::SetCursorScreenPos(at); ImGui::Dummy({width, y + h + 4 - at.y});
}
void App::resultPanel(const RunSummary& run, const Evaluation& evaluation) {
    (void)run;
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos(); const float width = ImGui::GetContentRegionAvail().x;
    const auto fixed = [](double value, int digits) { char text[32]; std::snprintf(text, sizeof text, "%.*f", digits, value); return std::string(text); };
    const std::string tiles[8][3] = {{"mAP50", fixed(evaluation.map50, 3), ""}, {"mAP50-95", fixed(evaluation.map5095, 3), ""},
                                     {"정밀도 · 재현율", fixed(evaluation.precision, 3), "· " + fixed(evaluation.recall, 3)}, {"추론", fixed(evaluation.msPerImage, 1), "ms/장"},
                                     {"중심 오차 중앙값", fixed(evaluation.centreMedian, 2), "px"}, {"중심 오차 p95", fixed(evaluation.centreP95, 2), "px"},
                                     {"놓친 공", grouped(evaluation.missed), "개"}, {"오검출", grouped(evaluation.falsePositives), "개"}};
    const float tileWidth = (width - 3 * 12) / 4, tileHeight = 68;
    for (int i = 0; i < 8; ++i) {
        const ImVec2 a{at.x + float(i % 4) * (tileWidth + 12), at.y + float(i / 4) * (tileHeight + 12)}, b{a.x + tileWidth, a.y + tileHeight};
        draw->AddRectFilled(a, b, theme::bg2, 9); draw->AddRect(a, b, theme::line, 9);
        theme::write(draw, {a.x + 12, a.y + 10}, theme::text3, tiles[i][0], theme::caption);
        theme::write(draw, {a.x + 12, a.y + 30}, theme::text, tiles[i][1], 20, theme::mono);
        if (!tiles[i][2].empty())
            theme::write(draw, {a.x + 12 + theme::extent(tiles[i][1], 20, theme::mono).x + 4, a.y + 30 + 20 * .45f}, theme::text3, tiles[i][2], theme::caption);
    }
    // Each camera: images, balls, missed, false positives, centre error; the worst miss rate above 1% is marked (decision 13).
    float y = at.y + 2 * tileHeight + 12 + 14;
    const float tableHeight = 34 * float(1 + evaluation.cameras.size());
    draw->AddRectFilled({at.x, y}, {at.x + width, y + tableHeight}, theme::bg1, 10);
    draw->AddRectFilled({at.x, y}, {at.x + width, y + 34}, theme::bg2, 10, ImDrawFlags_RoundCornersTop);
    draw->AddLine({at.x, y + 33.5f}, {at.x + width, y + 33.5f}, theme::line);
    const float columns[5] = {90, 90, 90, 90, 120};
    const float end = at.x + width - 14;
    const auto rightEdges = [&] { std::array<float, 5> edges{}; float edge = end; for (int c = 4; c >= 0; --c) { edges[size_t(c)] = edge; edge -= columns[c]; } return edges; }();
    const char* heads[6] = {"카메라", "이미지", "공", "놓침", "오검출", "중심 오차 px"};
    theme::write(draw, {at.x + 14, y + 17 - theme::caption / 2}, theme::text3, heads[0], theme::caption);
    for (int c = 0; c < 5; ++c) theme::write(draw, {rightEdges[size_t(c)] - theme::extent(heads[c + 1], theme::caption).x, y + 17 - theme::caption / 2}, theme::text3, heads[c + 1], theme::caption);
    const int warned = warnCamera(evaluation);
    for (size_t r = 0; r < evaluation.cameras.size(); ++r) {
        const auto& camera = evaluation.cameras[r]; const float top = y + 34 * float(r + 1), mid = top + 17;
        if (r + 1 < evaluation.cameras.size()) draw->AddLine({at.x, top + 33.5f}, {at.x + width, top + 33.5f}, theme::line);
        theme::write(draw, {at.x + 14, mid - 13.f / 2}, theme::text, camera.camera + (camera.kind.empty() ? "" : " · " + camera.kind), 13);
        const std::string cells[5] = {grouped(camera.images), grouped(camera.balls), grouped(camera.missed), grouped(camera.falsePositives), fixed(camera.centreMedian, 2)};
        for (int c = 0; c < 5; ++c)
            theme::write(draw, {rightEdges[size_t(c)] - theme::extent(cells[c], 13, theme::mono).x, mid - 13.f / 2}, c == 2 && int(r) == warned ? theme::warn : theme::text, cells[c], 13, theme::mono);
    }
    draw->AddRect({at.x, y}, {at.x + width, y + tableHeight}, theme::line, 10);
    ImGui::SetCursorScreenPos(at); ImGui::Dummy({width, y + tableHeight - at.y});
}
void App::runDetail(const RunSummary& run) {
    const auto detail = jobs_->detail(run.id);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::bg1)); ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::line));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10); ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {16, 14});
    ImGui::BeginChild("RunDetail", {0, 0}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY);
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 at = ImGui::GetCursorScreenPos(); const float width = ImGui::GetContentRegionAvail().x;
    const bool evaluated = run.state == RunState::Done && detail.evaluation;
    const std::string title = runTitle(run.choice) + (evaluated ? " · 평가" : "");
    std::string side = run.folder;
    if (evaluated) side = detail.evaluation->scope + " · " + grouped(detail.evaluation->images) + "장 · 공 " + grouped(detail.evaluation->balls) + "개";
    theme::write(draw, at, theme::text2, title, theme::caption, theme::bold);
    if (run.state == RunState::Waiting) {
        const auto look = lookOf(run.state);
        pill(draw, at.x + width, at.y + theme::caption / 2 + 1, stateLabel(run), look.ink, look.fill, look.outline);
    } else theme::write(draw, {at.x + width - theme::extent(side, theme::caption).x, at.y}, theme::text3, side, theme::caption);
    ImGui::Dummy({width, 16 + 10});
    if (evaluated) resultPanel(run, *detail.evaluation);
    else if (run.state != RunState::Waiting) progressPanel(run, detail);
    ImGui::EndChild();
    ImGui::PopStyleVar(2); ImGui::PopStyleColor(2);
}
void App::trainPage() {
    const ImVec2 origin = ImGui::GetCursorScreenPos(); const ImVec2 available = ImGui::GetContentRegionAvail();
    modelPanel(available.y);
    ImGui::SetCursorScreenPos({origin.x + 372 + 22, origin.y});
    ImGui::BeginChild("Runs", {available.x - 372 - 22, available.y});
    const auto runs = jobs_ ? jobs_->runs() : std::vector<RunSummary>{};
    if (!runs.empty()) {
        selectedRun_ = std::clamp(selectedRun_, 0, int(runs.size()) - 1);
        runList();
        ImGui::Dummy({0, 14});
        runDetail(runs[size_t(selectedRun_)]);
    }
    ImGui::EndChild();
}
void App::trainStatus(ImDrawList* draw, ImVec2 origin) {
    if (!jobs_) return;
    const auto runs = jobs_->runs();
    std::string text;
    for (size_t i = 0; i < runs.size(); ++i) {
        if (runs[i].state != RunState::Running) continue;
        text = modelName(runs[i].choice) + " 학습 중";
        if (i + 1 < runs.size() && runs[i + 1].state == RunState::Waiting) text += " · 다음 " + modelName(runs[i + 1].choice);
        break;
    }
    if (text.empty() && selectedRun_ < int(runs.size()) && runs[size_t(selectedRun_)].state == RunState::Done) {
        const auto& run = runs[size_t(selectedRun_)];
        text = modelName(run.choice) + " 완료";
        if (const auto best = progressOf(run, jobs_->detail(run.id)).bestEpoch) text += " · 최고 에폭 " + std::to_string(best);
    }
    theme::write(draw, {origin.x + 14, origin.y + 14 - theme::caption / 2}, theme::text3, text, theme::caption);
}
// Closing while a run goes: stop it and close, or keep working (DESIGN.md 학습).
void App::closeDialog() {
    if (closeAsked_ && !ImGui::IsPopupOpen("학습 중")) ImGui::OpenPopup("학습 중");
    bool dismiss = false;
    closeShown_ = false;
    if (theme::beginDialog("학습 중", "학습 중", 480, &dismiss)) {
        closeShown_ = true;
        std::string body;
        if (jobs_) for (const auto& run : jobs_->runs())
            if (run.state == RunState::Running) { body = modelName(run.choice) + " · " + std::to_string(run.epoch) + "/" + std::to_string(run.choice.epochs); break; }
        ImGui::TextUnformatted(body.c_str());
        theme::dialogFooter();
        if (theme::footerButton("중단하고 종료", nullptr, true)) { stopTraining(); closeApproved_ = true; closeAsked_ = false; ImGui::CloseCurrentPopup(); }
        mark("중단하고 종료");
        if (theme::footerButton("계속", "Esc", false) || dismiss) { closeAsked_ = false; ImGui::CloseCurrentPopup(); }
        mark("계속");
        theme::endDialog();
    }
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
    // An error on the screen fails a check, except where the check makes one on purpose.
    if (!error_.empty() && !(which == "start" && step == 1)) throw std::runtime_error(error_);
    if (which == "start") {
        switch (step) {
        case 0:
            expect(!project_, "the start screen must come first");
            // A folder the app may not look into is no project: an error to read, not a crash (final review).
            dropped({fs::path(L"C:/System Volume Information/boccia")});
            expect(error_.find("학습 프로젝트 폴더가 아닙니다") != std::string::npos, "a dropped folder that cannot be read must give an error");
            error_.clear();
            later_ = [] { throw std::runtime_error("점검 오류"); };   // an action that fails must leave an error, not close the window
            waitFrames_ = 2;
            return true;
        case 1:
            expect(error_ == "점검 오류", "a failing action must show its error");
            error_.clear();
            checkFolder_ = fs::temp_directory_path() / ("boccia-trainer-ui-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(checkFolder_);
            config_.location = checkFolder_;   // never Documents in a hidden check
            location_[0] = 0;
            click("새 학습 프로젝트");
            return true;
        case 2:
            expect(createWanted_ && dialogShown_, "새 학습 프로젝트 must open its dialog");
            expect(fromUtf8(location_) == checkFolder_.make_preferred(), "the hidden check's location must be the temporary folder");
            ImGui::GetIO().AddInputCharactersUTF8("점검 프로젝트");
            waitFrames_ = 4;
            return true;
        case 3:
            expect(std::string(name_) == "점검 프로젝트", "the name must be typed into the dialog");
            press(ImGuiKey_Enter);
            return true;
        case 4: {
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
    if (which == "data") {
        const auto saved = [this] { return loadProject(project_->folder).assignment; };
        switch (step) {
        case 0:
            expect(project_.has_value() && tab_ == Tab::Data, "the fixture project must open on 자료");
            expect(view_.split == std::array<int, 3>{3669, 498, 1050} && view_.groups.size() == 2 && view_.groups[0].rows.size() == 9 &&
                   view_.groups[1].rows.size() == 1 && view_.ready, "the fixture must show the shot's split, groups and rows");
            click("ps/c01/평가");
            return true;
        case 1:
            expect(saved().at("ps/c01") == "test", "평가 on 촬영 01 must be saved");
            click("자동 배분");
            return true;
        case 2: {
            expect(saved() == proposeSplit(merged_.units), "자동 배분 must save the proposal");
            // A hub's exports folder: one worker, two collects of one recording, a collect still arriving and the hub's stores.
            checkFolder_ = fs::temp_directory_path() / ("boccia-trainer-hub-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            const auto worker = checkFolder_ / "hub" / "exports" / fromUtf8("김주년@Joonyeon");
            const auto collect = [&](const std::string& name, const std::string& created, int frames) {
                Json list = Json::array();
                for (int i = 0; i < frames; ++i)
                    list.push_back({{"key", "r1/camera-0/" + std::to_string(i)}, {"recording", "r1"}, {"camera", "camera-0"}, {"frame", i},
                                    {"file_name", "images/r1_" + std::to_string(i) + ".png"}, {"sha256", "hub-r1-" + std::to_string(i)}, {"boxes", 2}});
                fs::create_directories(worker / name);
                std::ofstream(worker / name / "manifest.json", std::ios::binary)
                    << Json({{"format", "boccia-labeler-export-1"}, {"created_at", created}, {"fingerprint", name},
                             {"project", {{"id", "hp"}, {"name", "허브 촬영"}}}, {"items", Json::array({{{"recording", "r1"}, {"title", "촬영 01"}, {"kind", "capture"}}})},
                             {"formats", {{"yolo", true}, {"coco_detection", true}}}, {"frames", list}}).dump();
            };
            collect("2026-10-26-2111-af77368a", "2026-10-26T12:28:40Z", 3);
            collect("2026-10-27-1008-af77368a", "2026-10-27T01:08:32Z", 4);
            collect(".2026-10-27-1100-af77368a.1a2b3c4d.part", "2026-10-27T02:00:00Z", 5);
            fs::create_directories(checkFolder_ / "hub" / "exports" / "files"); fs::create_directories(checkFolder_ / "hub" / "exports" / "jobs");
            dropped({checkFolder_ / "hub" / "exports"});
            expect(project_->exports.size() == 4 && view_.images == 5217 + 4, "the hub's two finished collects must be added, their recording once");
            dropped({checkFolder_ / "hub" / "exports"});
            expect(project_->exports.size() == 4, "the same collects dropped again must not be added twice");
            expect(view_.unassigned == 1 && !view_.ready, "a new unit after a split must wait unassigned");
            assign("hp/r1", "train");
            expect(view_.ready, "assigning the new unit must make the data ready");
            // One collect moved away: its group shows 없음 and training is blocked until it is taken out.
            fs::rename(worker / "2026-10-26-2111-af77368a", worker / "moved-away");
            reload();
            expect(view_.groups[2].missing && view_.groups[2].rows.empty() && !view_.ready, "a moved export must show 없음 and block training");
            waitFrames_ = 2;
            return true;
        }
        case 3:
            click("빼기:2");
            return true;
        case 4:
            expect(project_->exports.size() == 3 && view_.ready && saved().at("hp/r1") == "train", "빼기 must take the missing export out and keep the other's split");
            { std::error_code ignored; fs::remove_all(checkFolder_, ignored); }
            return false;
        }
        return false;
    }
    if (which == "train") {
        const auto saved = [this] { return loadProject(project_->folder); };
        switch (step) {
        case 0:
            expect(project_.has_value() && !jobs_, "the train check starts without jobs");
            click("학습");
            return true;
        case 1:
            // Without a job source the button is off and a press does nothing (decision 11).
            expect(tab_ == Tab::Train && startLabel_ == "학습 시작 · 2개" && !startEnabled_, "without jobs 학습 시작 must be off");
            click("학습 시작");
            return true;
        case 2:
            expect(!jobs_ && !fs::exists(project_->folder / "data"), "a press on the off button must do nothing");
            jobs_ = std::make_unique<FakeJobs>("empty", [] { return glfwGetTime(); });   // the hook: a fake job source from here on
            click("D-FINE-S/선택");
            return true;
        case 3:
            expect(startLabel_ == "학습 시작 · 1개" && !saved().settings["models"]["dfine-s"].value("on", true), "D-FINE-S off must be saved");
            click("D-FINE-S/선택");
            return true;
        case 4:
            expect(startLabel_ == "학습 시작 · 2개" && startEnabled_ && saved().settings["models"]["dfine-s"].value("on", false), "D-FINE-S on must be saved");
            click("학습 시작");
            return true;
        case 5: {
            const auto runs = jobs_->runs();
            expect(runs.size() == 2 && runs[0].state == RunState::Running && runs[0].choice.model == "yolo26" && runs[1].state == RunState::Waiting,
                   "학습 시작 must queue two runs, the first running");
            bool written = false;
            for (const auto& entry : fs::directory_iterator(project_->folder / "data")) written = written || fs::is_regular_file(entry.path() / "dataset.json");
            expect(written && saved().runs.empty(), "the dataset must be written and no run recorded in the project file");
            click("중단");
            return true;
        }
        case 6: {
            const auto runs = jobs_->runs();
            expect(runs.size() == 1 && runs[0].state == RunState::Stopped && stateLabel(runs[0]).starts_with("중단 · ") && stateLabel(runs[0]).ends_with("/40") &&
                   !jobs_->running(), "중단 must keep the run and drop the waiting one");
            return false;
        }
        }
        return false;
    }
    if (which == "close") {
        switch (step) {
        case 0:
            if (!jobs_) jobs_ = std::make_unique<FakeJobs>("running", [] { return glfwGetTime(); });
            expect(jobs_->running() && !canClose(), "the close check needs a run going");
            click("##projectButton");   // switching projects during a run must not be possible (final review)
            return true;
        case 1:
            expect(!projectMenuShown_, "the project menu must stay closed while a run goes");
            glfwSetWindowShouldClose(glfwGetCurrentContext(), true);
            waitFrames_ = 3;
            return true;
        case 2:
            expect(closeAsked_ && closeShown_, "closing during a run must ask");
            click("계속");
            return true;
        case 3:
            expect(!closeAsked_ && !closeApproved_ && !glfwWindowShouldClose(glfwGetCurrentContext()) && jobs_->running(), "계속 must keep the window and the run");
            glfwSetWindowShouldClose(glfwGetCurrentContext(), true);
            waitFrames_ = 3;
            return true;
        case 4:
            expect(closeShown_, "closing again must ask again");
            click("중단하고 종료");
            return true;
        case 5:
            expect(closeApproved_ && !jobs_->running() && stateLabel(jobs_->runs()[0]) == "중단 · 17/40", "중단하고 종료 must stop the run and close");
            return false;
        }
        return false;
    }
    throw std::runtime_error("알 수 없는 점검: " + which);
}
}
