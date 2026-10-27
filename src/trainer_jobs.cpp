#include "trainer_jobs.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace boccia::trainer {
int defaultBatch(int specBatch, double memoryGb) {
    if (specBatch < 0) return specBatch;
    if (memoryGb >= 16) return 4;
    return std::max(1, int(std::floor(4 * memoryGb / 16)));
}
std::vector<ModelChoice> defaultChoices(double memoryGb) {
    std::vector<ModelChoice> choices;
    for (const auto& spec : modelSpecs)
        choices.push_back({spec.id, "n", spec.yolo, spec.epochs, defaultBatch(spec.batch, memoryGb), spec.input});
    return choices;
}
std::vector<ModelChoice> choicesFrom(const Json& settings, double memoryGb) {
    auto choices = defaultChoices(memoryGb);
    if (!settings.is_object() || !settings.contains("models") || !settings["models"].is_object()) return choices;
    const Json& models = settings["models"];
    for (auto& choice : choices) {
        if (!models.contains(choice.model) || !models[choice.model].is_object()) continue;
        const Json& saved = models[choice.model];
        try {
            choice.on = saved.value("on", choice.on);
            choice.size = saved.value("size", choice.size);
            choice.epochs = saved.value("epochs", choice.epochs);
            choice.batch = saved.value("batch", choice.batch);
            choice.input = saved.value("input", choice.input);
        } catch (const Json::exception&) {}   // a value of another type keeps the default
    }
    return choices;
}
Json choicesJson(const std::vector<ModelChoice>& choices) {
    Json models = Json::object();
    for (const auto& choice : choices)
        models[choice.model] = {{"on", choice.on}, {"size", choice.size}, {"epochs", choice.epochs}, {"batch", choice.batch}, {"input", choice.input}};
    return {{"models", models}};
}
namespace {
const ModelSpec* specOf(const std::string& model) {
    for (const auto& spec : modelSpecs) if (model == spec.id) return &spec;
    return nullptr;
}
}
std::string runTitle(const ModelChoice& choice) {
    const auto* spec = specOf(choice.model);
    const std::string name = spec ? spec->name : choice.model;
    return (spec && spec->yolo ? name + " " + choice.size : name) + " · " + std::to_string(choice.epochs) + " 에폭";
}

std::string startedLabel(const std::string& iso) {
    if (iso.size() < 16) return iso;
    return iso.substr(5, 5) + " " + iso.substr(11, 5);
}
std::string stateLabel(const RunSummary& run) {
    const std::string count = std::to_string(run.epoch) + "/" + std::to_string(run.choice.epochs);
    switch (run.state) {
    case RunState::Running: return "학습 중 " + count;
    case RunState::Waiting: return "대기";
    case RunState::Done: return "완료";
    case RunState::Stopped: return "중단 · " + count;
    case RunState::Failed: return "실패";
    }
    return {};
}
std::string durationLabel(double seconds, bool approximate) {
    if (seconds < 60) return "1분 미만";
    const long minutes = std::lround(seconds / 60);
    const std::string text = minutes >= 60 ? std::to_string(minutes / 60) + "시간" + (minutes % 60 ? " " + std::to_string(minutes % 60) + "분" : std::string())
                                           : std::to_string(minutes) + "분";
    return approximate ? "약 " + text : text;
}
Progress progressOf(const RunSummary& run, const RunDetail& detail) {
    Progress progress;
    for (const auto& point : detail.epochs) {
        if (point.map5095 > progress.bestMap) { progress.bestMap = point.map5095; progress.bestEpoch = point.epoch; }
        progress.elapsed += point.seconds;
    }
    if (run.state == RunState::Running && !detail.epochs.empty())
        progress.remaining = progress.elapsed / double(detail.epochs.size()) * std::max(0, run.choice.epochs - run.epoch);
    return progress;
}
int warnCamera(const Evaluation& evaluation) {
    int worst = -1; double rate = .01;
    for (size_t i = 0; i < evaluation.cameras.size(); ++i) {
        const auto& camera = evaluation.cameras[i];
        if (camera.balls <= 0) continue;
        if (const double missed = double(camera.missed) / camera.balls; missed > rate) { rate = missed; worst = int(i); }
    }
    return worst;
}

namespace {
double curve(int epoch) { return .6 + .36 * (1 - std::exp(-epoch / 3.0)); }
ModelChoice choice(const char* model, const char* size, int epochs) {
    const auto* spec = specOf(model);
    return {model, size, true, epochs, spec ? spec->batch : 4, 1280};
}
std::vector<EpochPoint> epochs(int count, double seconds, int best) {
    std::vector<EpochPoint> points;
    for (int epoch = 1; epoch <= count; ++epoch) {
        double value = curve(std::min(epoch, best));
        if (epoch > best) value -= .001 * (epoch - best);   // after the best epoch the validation falls back a little
        points.push_back({epoch, value, seconds});   // not rounded: the curve still rises by less than .001 near its top
    }
    return points;
}
std::string nowLocal() {
    const auto now = std::chrono::zoned_time{std::chrono::current_zone(), std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())};
    return std::format("{:%Y-%m-%dT%H:%M:%S}", now);
}
}
FakeJobs::FakeJobs(const std::string& scenario, Clock clock, double epochSeconds) : clock_(std::move(clock)), epochSeconds_(epochSeconds) {
    if (scenario != "running" && scenario != "result") return;
    const bool result = scenario == "result";
    Run first{{"fake-sample-1", "2026-10-14T14:02:00", "runs/2026-10-14-1402-yolo26n", choice("yolo26", "n", 40)}};
    if (!result) {
        static constexpr double values[] = {.62, .80, .86, .89, .91, .925, .935, .94, .945, .95, .952, .955, .957, .958, .96, .962, .961};
        for (int i = 0; i < 17; ++i) first.detail.epochs.push_back({i + 1, values[i], 1080.0 / 17});
        first.summary.state = RunState::Running; first.summary.epoch = 17;
    } else {
        first.detail.epochs = epochs(40, 1080.0 / 17, 37);
        first.summary.state = RunState::Done; first.summary.epoch = 40;
        Evaluation evaluation{"촬영 08·09", 1050, 2062, .994, .920, .998, .983, 10.0, .30, .91, 28, 15, {}};
        evaluation.cameras = {{"camera-0", "컬러", 350, 702, 6, 4, .31}, {"camera-1", "모노", 350, 681, 8, 5, .29}, {"camera-2", "모노", 350, 679, 14, 6, .30}};
        first.detail.evaluation = evaluation;
    }
    Run second{{"fake-sample-2", "2026-10-14T14:02:00", "runs/2026-10-14-1402-dfine-s", choice("dfine-s", "n", 24)}};
    if (result) { second.detail.epochs = epochs(24, 95, 22); second.summary.state = RunState::Done; second.summary.epoch = 24; }
    Run third{{"fake-sample-3", "2026-10-13T22:40:00", "runs/2026-10-13-2240-frcnn", choice("frcnn", "n", 12), RunState::Done, 12}};
    third.detail.epochs = epochs(12, 140, 11);
    Run fourth{{"fake-sample-4", "2026-10-13T21:15:00", "runs/2026-10-13-2115-yolo26s", choice("yolo26", "s", 40), RunState::Stopped, 22}};
    fourth.detail.epochs = epochs(22, 70, 22);
    runs_ = {first, second, third, fourth};
}
std::vector<RunSummary> FakeJobs::runs() const {
    std::vector<RunSummary> result;
    for (const auto& run : runs_) result.push_back(run.summary);
    return result;
}
RunDetail FakeJobs::detail(const std::string& id) const {
    for (const auto& run : runs_) if (run.summary.id == id) return run.detail;
    return {};
}
bool FakeJobs::running() const {
    return std::any_of(runs_.begin(), runs_.end(), [](const Run& run) { return run.summary.state == RunState::Running; });
}
void FakeJobs::start(const std::vector<ModelChoice>& choices, const Dataset&) {
    if (choices.empty() || running()) return;
    const std::string started = nowLocal();
    std::vector<Run> queued;
    for (const auto& chosen : choices) {
        Run run{{"fake-" + std::to_string(++made_), started, "", chosen}};
        run.summary.folder = "runs/" + started.substr(0, 10) + "-" + started.substr(11, 2) + started.substr(14, 2) + "-" + chosen.model +
                             (specOf(chosen.model) && specOf(chosen.model)->yolo ? chosen.size : "");
        queued.push_back(std::move(run));
    }
    queued.front().summary.state = RunState::Running;
    queued.front().began = clock_();
    runs_.insert(runs_.begin(), queued.begin(), queued.end());
}
void FakeJobs::stop() {
    std::vector<Run> kept;
    for (auto& run : runs_) {
        if (run.summary.state == RunState::Waiting) continue;   // a run that never started leaves no record (decision 12)
        if (run.summary.state == RunState::Running) run.summary.state = RunState::Stopped;
        kept.push_back(std::move(run));
    }
    runs_ = std::move(kept);
}
void FakeJobs::tick() {
    const double now = clock_();
    for (size_t i = 0; i < runs_.size(); ++i) {
        auto& run = runs_[i];
        if (run.summary.state != RunState::Running || run.began < 0) continue;
        const int total = run.summary.choice.epochs;
        const int epoch = std::min(total, int(std::floor((now - run.began) / epochSeconds_ + 1e-9)));
        while (run.summary.epoch < epoch) {
            ++run.summary.epoch;
            run.detail.epochs.push_back({run.summary.epoch, std::round(curve(run.summary.epoch) * 1000) / 1000, epochSeconds_});
        }
        if (run.summary.epoch >= total) {
            run.summary.state = RunState::Done;
            // The next of the queue is the one below it: a queue keeps its order, the first to train on top.
            for (size_t j = i + 1; j < runs_.size(); ++j)
                if (runs_[j].summary.state == RunState::Waiting) { runs_[j].summary.state = RunState::Running; runs_[j].began = now; break; }
        }
        return;
    }
}
}
