#include "app_shell.hpp"
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <stdexcept>

namespace boccia::ui {
namespace fs = std::filesystem;

std::vector<fs::path> pick(const wchar_t* title, bool folders, bool multiple, const wchar_t* filterName, const wchar_t* filterPattern) {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dialog = nullptr; std::vector<fs::path> paths;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        DWORD options = 0; dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folders ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST) | (multiple ? FOS_ALLOWMULTISELECT : 0));
        dialog->SetTitle(title);
        const COMDLG_FILTERSPEC images[] = {{L"이미지", L"*.jpg;*.jpeg;*.png;*.bmp;*.tif;*.tiff"}};
        const COMDLG_FILTERSPEC given[] = {{filterName ? filterName : L"", filterPattern ? filterPattern : L""}};
        if (!folders) dialog->SetFileTypes(1, filterPattern ? given : images);
        if (SUCCEEDED(dialog->Show(static_cast<HWND>(ImGui::GetWindowViewport()->PlatformHandleRaw)))) {
            IShellItemArray* items = nullptr;
            if (SUCCEEDED(dialog->GetResults(&items))) {
                DWORD count = 0; items->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* item = nullptr; if (FAILED(items->GetItemAt(i, &item))) continue;
                    PWSTR path = nullptr; if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) { paths.emplace_back(path); CoTaskMemFree(path); } item->Release();
                }
                items->Release();
            }
        }
        dialog->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return paths;
}

std::string tailFit(const std::string& value, float width, float size, ImFont* font) {
    if (theme::extent(value, size, font).x <= width) return value;
    for (size_t start = 1; start < value.size(); ++start) {
        if ((value[start] & 0xC0) == 0x80) continue;   // inside a UTF-8 character
        const std::string tail = "…" + value.substr(start);
        if (theme::extent(tail, size, font).x <= width) return tail;
    }
    return "…";
}

std::string whenOpened(int64_t seconds) {
    if (seconds <= 0) return {};
    const time_t stamp = time_t(seconds), now = std::time(nullptr); tm local{}, today{}; localtime_s(&local, &stamp); localtime_s(&today, &now);
    char text[16]{};
    if (local.tm_year == today.tm_year && local.tm_yday == today.tm_yday) { std::strftime(text, sizeof text, "%H:%M", &local); return std::string("오늘 ") + text; }
    std::strftime(text, sizeof text, "%m-%d", &local); return text;
}

fs::path documentsFolder(const std::wstring& name) {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) throw std::runtime_error("기본 문서 폴더를 찾지 못했습니다. 저장 위치를 선택하세요.");
    fs::path result = fs::path(documents) / name; CoTaskMemFree(documents);
    // Documents kept by OneDrive (2026-10-19): the label file is written on every confirmation and the sync client holds
    // it each time, so the projects go on the local disk instead.
    if (result.native().find(L"OneDrive") != std::wstring::npos) result = fs::path(L"C:\\") / name;
    return result;
}

float brand(ImDrawList* draw, ImVec2 origin, const char* app, ImU32 mark) {
    const ImVec2 centre{origin.x + 21, origin.y + 24};   // a ring around a dot, as on the program icon
    draw->AddCircleFilled(centre, 7, mark); draw->AddCircle(centre, 5.1f, theme::bg1, 0, 2.2f);
    theme::write(draw, {origin.x + 35, origin.y + 24 - 7}, theme::text, app, 14, theme::bold);
    return origin.x + 35 + theme::extent(app, 14, theme::bold).x + 14;
}

float projectButton(const std::string& name, const std::string& tooltip, bool enabled, bool* clicked) {
    auto draw = ImGui::GetWindowDrawList(); const ImVec2 at = ImGui::GetCursorScreenPos();
    const float nameWidth = std::min(220.f, theme::extent(name, theme::base, theme::bold).x), width = 34 + nameWidth + 32, height = 30;
    const ImVec2 end{at.x + width, at.y + height};
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::InvisibleButton("##projectButton", {width, height}), hovered = ImGui::IsItemHovered();
    ImGui::EndDisabled();
    if (clicked) *clicked = pressed;
    if (hovered) ImGui::SetTooltip("%s", tooltip.c_str());
    draw->AddRectFilled(at, end, hovered ? theme::bg3 : theme::bg2, 7); draw->AddRect(at, end, theme::line2, 7);
    draw->AddRectFilled({at.x + 6, at.y + 5}, {at.x + 26, at.y + 25}, theme::accentSoft, 5);
    theme::icon(draw, theme::Icon::Folder, {at.x + 16, at.y + 15}, 12, theme::accent);
    theme::write(draw, {at.x + 34, at.y + 15 - theme::base / 2}, theme::text, tailFit(name, nameWidth, theme::base, theme::bold), theme::base, theme::bold);
    theme::icon(draw, theme::Icon::Down, {end.x - 16, at.y + 15}, 9, theme::text3);
    return width;
}

WelcomeAction welcome(const WelcomeSpec& spec, const std::vector<RecentRow>& rows, int* recent, ImVec2* buttons) {
    WelcomeAction action = WelcomeAction::None;
    auto draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos(), available = ImGui::GetContentRegionAvail();
    draw->AddRectFilled(origin, {origin.x + available.x, origin.y + available.y}, theme::bg0);
    const float width = std::min(620.f, available.x - 48), rowHeight = 62;
    const int count = int(rows.size()), shown = std::min(count, 6);
    const float listHeight = shown * rowHeight + 2, total = 40 + 28 + 44 + (shown ? 28 + 24 + listHeight : 0) + 40;
    const float x = origin.x + std::floor((available.x - width) / 2);
    float y = origin.y + std::max(32.f, std::floor((available.y - total) / 2));
    draw->AddRectFilled({x, y}, {x + 40, y + 40}, spec.mark, 12);   // the mark, as on the program icon
    draw->AddCircleFilled({x + 20, y + 20}, 8, spec.markInner); draw->AddCircleFilled({x + 20, y + 20}, 4, theme::rgb(0xffffff));
    theme::write(draw, {x + 54, y + 20 - 11}, theme::text, spec.app, 22, theme::bold);
    y += 40 + 28;
    const float half = std::floor((width - 10) / 2);
    ImGui::SetCursorScreenPos({x, y});
    if (theme::button(spec.create, {half, 44}, true, theme::Icon::Plus, !spec.busy)) action = WelcomeAction::Create;
    ImGui::SetCursorScreenPos({x + width - half, y});
    if (theme::button("폴더에서 열기", {half, 44}, false, theme::Icon::Folder, !spec.busy)) action = WelcomeAction::Open;
    if (buttons) { buttons[0] = {x + half / 2, y + 22}; buttons[1] = {x + width - half / 2, y + 22}; }
    y += 44;
    if (shown) {
        y += 28;
        theme::write(draw, {x, y}, theme::text2, "최근 프로젝트", theme::caption, theme::bold);
        const std::string number = std::to_string(count) + "개";
        theme::write(draw, {x + width - theme::extent(number, theme::caption).x, y}, theme::text3, number, theme::caption);
        y += 24;
        ImGui::SetCursorScreenPos({x, y});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme::bg1)); ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(theme::line));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10); ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::BeginChild("##recentProjects", {width, listHeight}, ImGuiChildFlags_Borders, count > 6 ? 0 : ImGuiWindowFlags_NoScrollbar);
        auto list = ImGui::GetWindowDrawList();
        for (int i = 0; i < count; ++i) {
            const auto& row = rows[i];
            const ImVec2 at = ImGui::GetCursorScreenPos(); const float rowWidth = ImGui::GetContentRegionAvail().x;
            ImGui::PushID(i); ImGui::BeginDisabled(spec.busy);
            if (ImGui::InvisibleButton("##recent", {rowWidth, rowHeight})) { action = WelcomeAction::Recent; if (recent) *recent = i; }
            const bool hovered = ImGui::IsItemHovered(); ImGui::EndDisabled(); ImGui::PopID();
            if (hovered) { list->AddRectFilled(at, {at.x + rowWidth, at.y + rowHeight}, theme::bg2); ImGui::SetTooltip("%s", row.path.c_str()); }
            if (i + 1 < count) list->AddLine({at.x, at.y + rowHeight - .5f}, {at.x + rowWidth, at.y + rowHeight - .5f}, theme::line);
            list->AddRectFilled({at.x + 14, at.y + 15}, {at.x + 46, at.y + 47}, theme::bg3, 8);
            theme::icon(list, theme::Icon::Folder, {at.x + 30, at.y + 31}, 15, theme::text2);
            theme::icon(list, theme::Icon::Right, {at.x + rowWidth - 20, at.y + 31}, 10, theme::text3);
            const std::string when = whenOpened(row.opened);
            const float edge = at.x + rowWidth - 38; float used = 0;
            if (!row.pill.empty()) {
                const float pw = theme::extent(row.pill, theme::caption).x + 18; used = pw;
                const ImVec2 a{edge - pw, at.y + 11}, b{edge, at.y + 31};
                if (row.pillFill) list->AddRectFilled(a, b, row.pillFill, 10); else list->AddRect(a, b, theme::line2, 10);
                theme::write(list, {a.x + 9, a.y + 10 - theme::caption / 2}, row.pillInk ? row.pillInk : theme::text2, row.pill, theme::caption);
            }
            if (!when.empty()) { const std::string text = "마지막 작업 " + when; const float tw = theme::extent(text, theme::tiny).x; used = std::max(used, tw); theme::write(list, {edge - tw, at.y + 37}, theme::text3, text, theme::tiny); }
            const float room = edge - used - 16 - (at.x + 58);
            theme::write(list, {at.x + 58, at.y + 13}, theme::text, tailFit(row.name, room, theme::base, theme::bold), theme::base, theme::bold);
            theme::write(list, {at.x + 58, at.y + 35}, theme::text3, tailFit(row.path, room, theme::caption, theme::mono), theme::caption, theme::mono);
        }
        ImGui::EndChild(); ImGui::PopStyleVar(2); ImGui::PopStyleColor(2);
        y += listHeight;
    }
    y += 18;
    if (spec.busy) { theme::spinner(draw, {x + 7, y + 8}, 6, theme::accent); theme::write(draw, {x + 22, y + 8 - theme::caption / 2}, theme::text2, spec.busyLabel, theme::caption); }
    else { theme::icon(draw, theme::Icon::Download, {x + 7, y + 8}, 13, theme::text3); theme::write(draw, {x + 22, y + 8 - theme::caption / 2}, theme::text3, spec.dropHint, theme::caption); }
    ImGui::SetCursorScreenPos(origin); ImGui::Dummy(available);
    return action;
}

void destinationBox(float width, const std::string& destination) {
    auto draw = ImGui::GetWindowDrawList(); const ImVec2 at = ImGui::GetCursorScreenPos();
    draw->AddRectFilled(at, {at.x + width, at.y + 56}, theme::bg2, 8); draw->AddRect(at, {at.x + width, at.y + 56}, theme::line, 8);
    theme::icon(draw, theme::Icon::Folder, {at.x + 22, at.y + 28}, 14, theme::text3);
    theme::write(draw, {at.x + 40, at.y + 10}, theme::text2, "만들 폴더", theme::caption);
    const bool empty = destination.empty();
    theme::write(draw, {at.x + 40, at.y + 30}, empty ? theme::text3 : theme::text, tailFit(empty ? std::string("—") : destination, width - 56, theme::caption, theme::mono), theme::caption, theme::mono);
    ImGui::Dummy({width, 56});
}
}
