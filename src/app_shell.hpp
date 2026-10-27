#pragma once
// Pieces of the start screen and top bar that the Labeler and the Trainer share (design/labeler-v3 welcome.png,
// design/trainer). Everything is drawn with the labeler theme.
#include "native_labeler_theme.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace boccia::ui {
namespace theme = boccia::labeler::theme;
// The shell's file dialog. folders picks folders; a filter applies to files only (name, pattern like L"*.onnx"); without
// one, files are filtered to images. Call it only inside an ImGui window: the dialog's owner is that window's viewport.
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
// Draws the whole start page into the current child; on Recent, *recent is the row index. buttons, when given, gets the
// centres of the create and open buttons (two entries), for the hidden checks' input queue.
WelcomeAction welcome(const WelcomeSpec& spec, const std::vector<RecentRow>& rows, int* recent, ImVec2* buttons = nullptr);
// The "만들 폴더" box of a new-project dialog: folder icon, caption, the destination in mono, "—" when empty.
void destinationBox(float width, const std::string& destination);
}
