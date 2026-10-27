#include "trainer_app.hpp"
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
void App::dropped(std::vector<fs::path> paths) {
    if (paths.empty()) return;
    if (!project_) {
        const auto& folder = paths.front();
        if (fs::is_regular_file(folder / "boccia-training.json")) openProject(folder);
        else error_ = "학습 프로젝트 폴더가 아닙니다: " + shown(folder);
        return;
    }
    if (tab_ == Tab::Data) addExports(std::move(paths));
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
    if (tab_ == Tab::Data) dataStatus(draw, origin);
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
        if (tab_ == Tab::Data) dataPage();
        ImGui::EndChild();
        ImGui::PopStyleVar();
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
    view_ = buildDataView(reads_, merged_, resolveAssignment(merged_, project_->assignment));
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
        if (!fs::is_directory(folder)) continue;   // a file dropped on the tab is not an export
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
    throw std::runtime_error("알 수 없는 점검: " + which);
}
}
