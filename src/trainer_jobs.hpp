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
// Decision 15: the best validation mAP50-95 so far and its epoch, the sum of the epoch times, and the mean epoch time
// times the epochs left (0 unless running).
struct Progress { int bestEpoch = 0; double bestMap = 0, elapsed = 0, remaining = 0; };
Progress progressOf(const RunSummary& run, const RunDetail& detail);
int warnCamera(const Evaluation& evaluation);                       // decision 13: the highest miss rate above 1%, -1 for none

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
    std::vector<RunSummary> runs() const override;
    RunDetail detail(const std::string& id) const override;
    bool running() const override;
    void start(const std::vector<ModelChoice>& choices, const Dataset& dataset) override;
    void stop() override;
    void tick() override;
private:
    struct Run { RunSummary summary; RunDetail detail; double began = -1; };   // began: clock() when it started, -1 for a sample
    std::vector<Run> runs_;   // newest first; a queue started together keeps its order, the first to train on top
    Clock clock_;
    double epochSeconds_;
    int made_ = 0;
};
}
