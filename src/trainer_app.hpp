#pragma once
// The Boccia Trainer window (design/trainer/DESIGN.md, PLAN-2.md): the start screen, the 자료 tab and the 학습 tab, drawn
// with the labeler's theme and start-screen pieces (app_shell.hpp). The calculations live in trainer_core.
#include "app_shell.hpp"
#include "hub_client.hpp"
#include "trainer_jobs.hpp"
#include "trainer_project.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace boccia::trainer {
struct Config {
    std::filesystem::path open;          // --project: open at start
    std::filesystem::path recent;        // the recent list; empty: none
    bool rememberRecent = true;          // false in hidden checks: the list is read, never written
    std::string fakeJobs;                // "", "running", "result", "empty"
    hub::Gpu gpu;
    std::filesystem::path location;      // where a new project goes by default; empty: Documents\Boccia Training
    bool hidden = false;                 // a hidden check: reload prints how long it took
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
    bool projectOpen() const { return project_.has_value(); }
    // the 자료 tab
    void addExports(std::vector<std::filesystem::path> chosen);    // export folders found in each (exportFoldersIn), once each
    void removeExport(size_t index);                                // with the assignment of units only that export had
    void assign(const std::string& unit, const std::string& split);
    void proposeAll();                                              // the whole assignment proposed again
    const DataView& dataView() const { return view_; }
    // the 학습 tab
    void startTraining();                                           // checkAssignment, writeDataset, then the chosen models in turn
    void stopTraining();
    void selectRunForCapture(int index);
    // closing while a job runs (design: "중단하고 종료")
    void askClose();
    bool closeApproved() const { return closeApproved_; }
private:
    void reload();                                                  // exports read, merged, assignment resolved, view built
    void save();
    void dataPage();
    void dataStatus(ImDrawList* draw, ImVec2 origin);
    void trainPage();
    void modelPanel(float height);
    void runList();
    void runDetail(const RunSummary& run);
    void progressPanel(const RunSummary& run, const RunDetail& detail);
    void resultPanel(const RunSummary& run, const Evaluation& evaluation);
    void trainStatus(ImDrawList* draw, ImVec2 origin);
    void closeDialog();
    void saveChoices();
    std::vector<std::string> blockers() const;                      // why 학습 시작 is off, as short labels
    // project
    void openProject(const std::filesystem::path& folder);
    void closeProject();
    void chooseProject();
    void beginCreate();
    void createProject();
    void chooseLocation();
    void remember();
    // drawing
    void topBar();
    void statusBar();
    void welcomePage();
    void projectPopups();
    void errorOverlay();
    void mark(const std::string& label);                            // keeps the last item's centre for itemCenter
    // input queue of the hidden checks
    void click(const std::string& label);
    void press(ImGuiKey key);

    Config config_;
    std::optional<TrainingProject> project_;
    std::vector<ExportRead> reads_;
    Merged merged_;
    DataView view_;
    Resolved resolved_;
    std::vector<ModelChoice> choices_;
    std::unique_ptr<Jobs> jobs_;                                    // null: no way to train yet (stage 3 plugs the workers in)
    int selectedRun_ = 0;
    std::string startLabel_; bool startEnabled_ = false;   // the start button as drawn last frame, for the hidden checks
    bool closeAsked_ = false, closeApproved_ = false, closeShown_ = false;
    bool projectMenuShown_ = false;                                // the project menu was drawn last frame
    Tab tab_ = Tab::Data;
    Json recent_ = Json::array();
    std::string error_;
    std::function<void()> later_;
    // new project dialog
    bool createWanted_ = false, dialogShown_ = false;   // dialogShown_: the dialog was drawn last frame
    char name_[256]{}, location_[1024]{};
    std::string createError_;
    // hidden checks
    std::map<std::string, ImVec2> centers_, drawing_;
    int waitFrames_ = 0, frames_ = 0;          // frames_: drawn so far; nothing is idle before the first frames
    std::optional<ImGuiKey> keyUp_;
    bool mouseUp_ = false;
    std::filesystem::path checkFolder_;
};
}
