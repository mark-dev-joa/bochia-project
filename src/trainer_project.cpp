#include "trainer_project.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <numeric>
#include <random>
#include <set>
#include <stdexcept>
#include <system_error>

namespace boccia::trainer {
namespace fs = std::filesystem;
namespace {
std::string utf8(const fs::path& path) { const auto text = path.u8string(); return {text.begin(), text.end()}; }
fs::path fromUtf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
Json readJson(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("파일을 열 수 없습니다: " + utf8(file));
    return Json::parse(input);
}
}

ExportInfo readExport(const fs::path& folder) {
    const fs::path manifestPath = folder / "manifest.json";
    if (!fs::is_regular_file(manifestPath)) throw std::runtime_error("내보내기 폴더가 없거나 내보내기가 아닙니다: " + utf8(folder));
    const Json manifest = readJson(manifestPath);
    if (manifest.value("format", "") != "boccia-labeler-export-1") throw std::runtime_error("라벨러 내보내기 형식이 아닙니다: " + utf8(folder));
    ExportInfo info;
    info.folder = fs::absolute(folder).lexically_normal();
    info.createdAt = manifest.value("created_at", "");
    info.fingerprint = manifest.value("fingerprint", "");
    const Json project = manifest.value("project", Json::object());
    info.projectId = project.value("id", "");
    if (info.projectId.empty()) info.projectId = project.value("source_signature", "");   // the legacy label work
    info.projectName = project.value("name", "");
    const Json formats = manifest.value("formats", Json::object());
    info.yolo = formats.value("yolo", false);
    info.cocoDetection = formats.value("coco_detection", false);
    for (const auto& item : manifest.value("items", Json::array()))
        info.items.push_back({item.value("recording", ""), item.value("title", ""), item.value("kind", "")});
    for (const auto& frame : manifest.value("frames", Json::array())) {
        ExportFrame entry;
        entry.key = frame.at("key").get<std::string>();
        entry.recording = frame.at("recording").get<std::string>();
        entry.camera = frame.value("camera", "");
        entry.sha256 = frame.value("sha256", "");
        entry.frame = frame.value("frame", 0);
        entry.boxes = frame.value("boxes", 0);
        entry.image = (info.folder / fromUtf8(frame.at("file_name").get<std::string>())).lexically_normal();
        info.frames.push_back(std::move(entry));
    }
    return info;
}

Merged merge(const std::vector<ExportInfo>& exports) {
    Merged merged;
    // Oldest first, so a newer export replaces the frames it shares with an older one; age is the position in that order.
    std::vector<size_t> order(exports.size()), age(exports.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return exports[x].createdAt < exports[y].createdAt; });
    for (size_t i = 0; i < order.size(); ++i) age[order[i]] = i;
    // The units are in the order first seen in the exports given; the newest export that has the item names the unit.
    std::map<std::string, size_t> unitIndex;
    for (const auto& info : exports)
        for (const auto& item : info.items)
            if (const std::string id = info.projectId + "/" + item.recording; unitIndex.emplace(id, merged.units.size()).second) merged.units.push_back({id});
    for (const size_t source : order)
        for (const auto& item : exports[source].items) {
            Unit& unit = merged.units[unitIndex.at(exports[source].projectId + "/" + item.recording)];
            unit.title = item.title.empty() ? item.recording : item.title;
            unit.projectName = exports[source].projectName;
            unit.kind = item.kind;
        }
    // One frame per identity.
    std::map<std::string, MergedFrame> frames;
    for (const size_t source : order)
        for (const auto& frame : exports[source].frames) {
            const auto& info = exports[source];
            MergedFrame entry{info.projectId + "/" + frame.key, info.projectId + "/" + frame.recording, frame.camera, frame.sha256,
                              frame.frame, frame.boxes, source, frame.image};
            if (const auto found = frames.find(entry.identity); found != frames.end() && found->second.sha256 != entry.sha256)
                merged.warnings.push_back("같은 프레임의 이미지가 내보내기마다 다릅니다: " + entry.identity);
            frames[entry.identity] = std::move(entry);
        }
    // A frame of a recording no item names has its unit too, so that every frame can be joined to its unit below.
    for (const auto& [identity, frame] : frames)
        if (unitIndex.emplace(frame.unit, merged.units.size()).second) merged.units.push_back({frame.unit, frame.unit, exports[frame.source].projectName, ""});
    // One frame per image: of frames with the same non-empty hash the newest export's stays, and within one export the first
    // by identity (the map is in that order, and only a newer export replaces).
    std::map<std::string, const MergedFrame*> keeper;
    for (const auto& [identity, frame] : frames)
        if (!frame.sha256.empty())
            if (auto [found, added] = keeper.emplace(frame.sha256, &frame); !added && age[frame.source] > age[found->second->source]) found->second = &frame;
    const auto dropped = [&](const MergedFrame& frame) { return !frame.sha256.empty() && keeper.at(frame.sha256) != &frame; };
    // Units with an image in common become one: the first seen stays and the others join it, also through a chain of shared
    // images. parent[i] is the unit i has joined (itself while it stays).
    std::vector<size_t> parent(merged.units.size());
    std::iota(parent.begin(), parent.end(), size_t{0});
    const auto stays = [&](size_t unit) { while (parent[unit] != unit) unit = parent[unit]; return unit; };
    for (const auto& [identity, frame] : frames)
        if (dropped(frame)) {
            const size_t first = stays(unitIndex.at(keeper.at(frame.sha256)->unit)), second = stays(unitIndex.at(frame.unit));
            parent[std::max(first, second)] = std::min(first, second);
        }
    for (size_t i = 0; i < merged.units.size(); ++i)
        if (const size_t joined = stays(i); joined != i) {
            merged.warnings.push_back("같은 이미지가 있는 자료를 하나로 셉니다: " + merged.units[joined].title + " ← " + merged.units[i].title + " (" +
                                      (merged.units[i].projectName.empty() ? merged.units[i].id : merged.units[i].projectName) + ")");
            merged.units[joined].aliases.push_back(merged.units[i].id);
        }
    // Count what is left: the images, balls and cameras of the frames that stay, in the unit that stays.
    for (auto& [identity, frame] : frames) {
        if (dropped(frame)) continue;
        Unit& unit = merged.units[stays(unitIndex.at(frame.unit))];
        frame.unit = unit.id;
        ++unit.images;
        unit.balls += frame.boxes;
        if (std::find(unit.cameras.begin(), unit.cameras.end(), frame.camera) == unit.cameras.end()) unit.cameras.push_back(frame.camera);
        merged.frames.push_back(std::move(frame));
    }
    std::vector<Unit> remaining;
    for (size_t i = 0; i < merged.units.size(); ++i)
        if (stays(i) == i) remaining.push_back(std::move(merged.units[i]));
    merged.units = std::move(remaining);
    return merged;
}
Assignment proposeSplit(const std::vector<Unit>& units) {
    std::vector<const Unit*> left;   // units still for training, by id
    int total = 0;
    for (const auto& unit : units)
        if (unit.images > 0) { left.push_back(&unit); total += unit.images; }
    if (left.size() < 3) throw std::runtime_error("학습·검증·평가로 나누려면 이미지가 있는 자료가 3개 이상 필요합니다.");
    std::sort(left.begin(), left.end(), [](const Unit* x, const Unit* y) { return x->id < y->id; });
    Assignment assignment;
    for (const Unit* unit : left) assignment[unit->id] = "train";
    const double goal = total * .1;
    // The test set, then the validation set: add the unit that brings the sum nearest the goal while that gets nearer.
    // The first unit is always taken, and enough units stay behind for the sets still to fill.
    for (const auto& [split, keep] : {std::pair<const char*, size_t>{"test", 2}, std::pair<const char*, size_t>{"val", 1}}) {
        double sum = 0;
        while (left.size() > keep) {
            auto best = left.end();
            double bestGap = 0;
            for (auto it = left.begin(); it != left.end(); ++it)
                if (const double gap = std::abs(sum + (*it)->images - goal); best == left.end() || gap < bestGap) { best = it; bestGap = gap; }
            if (sum > 0 && bestGap >= std::abs(sum - goal)) break;
            assignment[(*best)->id] = split;
            sum += (*best)->images;
            left.erase(best);
        }
    }
    return assignment;
}
std::array<int, 3> splitImages(const Merged& merged, const Assignment& assignment) {
    std::array<int, 3> counts{};
    for (const auto& frame : merged.frames)
        if (const auto found = assignment.find(frame.unit); found != assignment.end())
            for (size_t i = 0; i < splitNames.size(); ++i)
                if (found->second == splitNames[i]) ++counts[i];
    return counts;
}
void checkAssignment(const Merged& merged, const Assignment& assignment) {
    for (const auto& unit : merged.units) {
        if (unit.images == 0) continue;
        const auto found = assignment.find(unit.id);
        if (found == assignment.end() || std::find_if(splitNames.begin(), splitNames.end(), [&](const char* name) { return found->second == name; }) == splitNames.end())
            throw std::runtime_error("학습·검증·평가를 고르지 않은 자료가 있습니다: " + unit.title);
    }
    const auto counts = splitImages(merged, assignment);
    if (counts[0] == 0 || counts[1] == 0 || counts[2] == 0) throw std::runtime_error("학습·검증·평가에 모두 이미지가 있어야 합니다.");
}

namespace {
std::string genericUtf8(const fs::path& path) { const auto text = path.generic_u8string(); return {text.begin(), text.end()}; }
// Writes beside the target, then replaces it in one step. The stream is closed before it is checked: a write that fails
// on its way to the disk is an error, never a short file put in place.
void writeText(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    const fs::path temporary = file.parent_path() / (file.filename().wstring() + L".tmp");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << text;
        output.close();
        if (!output) {
            std::error_code ignored;
            fs::remove(temporary, ignored);
            throw std::runtime_error("파일을 쓸 수 없습니다: " + utf8(file));
        }
    }
    fs::rename(temporary, file);
}
// FNV-1a, 64 bits: names the dataset folder (its first 8 hex) and, whole, tells whether a finished folder holds the same
// data. Nobody makes collisions on purpose here, so it need not resist them.
std::string shortHash(const std::string& text) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const unsigned char c : text) { hash ^= c; hash *= 1099511628211ull; }
    return std::format("{:016x}", hash);
}
// The format of what a dataset folder holds. Change it whenever the files written change: a folder written before is then not reused.
constexpr const char* datasetFormat = "boccia-dataset-1";
// A dataset folder is finished when its dataset.json, written last, is of this format and hash. One that does not parse is not.
bool finished(const fs::path& folder, const std::string& hash) {
    if (!fs::is_regular_file(folder / "dataset.json")) return false;
    try {
        const Json written = readJson(folder / "dataset.json");
        return written.value("format", "") == datasetFormat && written.value("hash", "") == hash;
    } catch (const std::exception&) { return false; }
}
}
Dataset writeDataset(const fs::path& projectFolder, const std::vector<ExportInfo>& exports, const Merged& merged, const Assignment& assignment) {
    checkAssignment(merged, assignment);
    std::set<size_t> used;
    for (const auto& frame : merged.frames) used.insert(frame.source);
    Dataset dataset;
    dataset.yolo = std::all_of(used.begin(), used.end(), [&](size_t source) { return exports[source].yolo; });
    dataset.coco = std::all_of(used.begin(), used.end(), [&](size_t source) { return exports[source].cocoDetection; });
    if (!dataset.yolo && !dataset.coco) throw std::runtime_error("YOLO나 COCO 검출 형식이 있는 내보내기가 필요합니다.");
    // What names the folder: the format of the files and which of them are written, then which image, in which split, with whose
    // labels, and where that export is.
    std::string canonical = std::format("{}\nyolo={} coco={}\n", datasetFormat, int(dataset.yolo), int(dataset.coco));
    for (const auto& frame : merged.frames)
        canonical += assignment.at(frame.unit) + '\t' + frame.identity + '\t' + frame.sha256 + '\t' + exports[frame.source].fingerprint + '\t' +
                     genericUtf8(exports[frame.source].folder) + '\n';
    const std::string hash = shortHash(canonical);
    dataset.fingerprint = hash.substr(0, 8);
    dataset.folder = fs::absolute(projectFolder).lexically_normal() / "data" / dataset.fingerprint;
    if (finished(dataset.folder, hash)) return dataset;   // written before, by this format, and finished
    if (dataset.yolo) {
        // Ultralytics finds each label by turning .../images/<name>.png into .../labels/<name>.txt, in the export.
        std::map<std::string, std::string> lists;
        for (const auto& frame : merged.frames) lists[assignment.at(frame.unit)] += genericUtf8(frame.image) + "\n";
        for (const char* split : splitNames) writeText(dataset.folder / "yolo" / (std::string(split) + ".txt"), lists[split]);
        // No path: line, so Ultralytics resolves the lists beside data.yaml: a project folder that is moved keeps working
        // while its exports stay where they are.
        writeText(dataset.folder / "yolo" / "data.yaml", "train: train.txt\nval: val.txt\ntest: test.txt\nnc: 1\nnames:\n  0: boccia_ball\n");
    }
    if (dataset.coco) {
        // Each export's COCO detection file, its images by file name and its annotations by image.
        std::map<size_t, Json> documents;
        std::map<size_t, std::map<std::string, const Json*>> imageByFile;
        std::map<size_t, std::map<int, std::vector<const Json*>>> annotationsByImage;
        for (const size_t source : used) documents[source] = readJson(exports[source].folder / "annotations" / "instances_detection.json");
        for (const auto& [source, document] : documents) {
            for (const auto& image : document.at("images")) imageByFile[source][image.at("file_name").get<std::string>()] = &image;
            for (const auto& annotation : document.at("annotations")) annotationsByImage[source][annotation.at("image_id").get<int>()].push_back(&annotation);
        }
        std::map<std::string, Json> outputs;
        for (const char* split : splitNames)
            outputs[split] = {{"images", Json::array()}, {"annotations", Json::array()},
                              {"categories", Json::array({{{"id", 1}, {"name", "boccia_ball"}, {"supercategory", "ball"}}})}};
        int imageId = 0, annotationId = 0;
        for (const auto& frame : merged.frames) {
            const auto relative = genericUtf8(frame.image.lexically_relative(exports[frame.source].folder));
            const auto found = imageByFile[frame.source].find(relative);
            if (found == imageByFile[frame.source].end()) throw std::runtime_error("COCO 검출 파일에 없는 이미지입니다: " + frame.identity);
            Json& output = outputs[assignment.at(frame.unit)];
            Json image = *found->second;
            image["id"] = ++imageId;
            image["file_name"] = genericUtf8(frame.image);   // absolute: the loaders join it to an image folder, which keeps it as it is
            output["images"].push_back(std::move(image));
            for (const Json* source : annotationsByImage[frame.source][found->second->at("id").get<int>()]) {
                Json annotation = *source;
                annotation["id"] = ++annotationId;
                annotation["image_id"] = imageId;
                output["annotations"].push_back(std::move(annotation));
            }
        }
        // ASCII: pycocotools opens the file with the default codec (cp949 on a Korean PC), which fails on a Korean folder name.
        for (const char* split : splitNames) writeText(dataset.folder / "coco" / (std::string(split) + ".json"), outputs[split].dump(-1, ' ', true));
    }
    // Last, so a folder without it is a write that did not finish.
    const auto counts = splitImages(merged, assignment);
    Json sources = Json::array();
    for (const size_t source : used) sources.push_back({{"folder", genericUtf8(exports[source].folder)}, {"fingerprint", exports[source].fingerprint}});
    const Json document = {{"format", datasetFormat}, {"hash", hash}, {"fingerprint", dataset.fingerprint}, {"yolo", dataset.yolo}, {"coco", dataset.coco},
                           {"images", {{"train", counts[0]}, {"val", counts[1]}, {"test", counts[2]}}}, {"exports", sources}};
    writeText(dataset.folder / "dataset.json", document.dump(2, ' ', true));   // ASCII, like the COCO files
    return dataset;
}

namespace {
std::string randomId() {
    std::random_device device;
    std::string id;
    for (int i = 0; i < 32; ++i) id += "0123456789abcdef"[device() & 15];
    return id;
}
std::string nowIso() { return std::format("{:%Y-%m-%dT%H:%M:%S}Z", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())); }
}
TrainingProject createProject(const fs::path& folder, const std::string& name) {
    if (fs::exists(folder / "boccia-training.json")) throw std::runtime_error("이미 학습 프로젝트가 있는 폴더입니다: " + utf8(folder));
    TrainingProject project;
    project.folder = fs::absolute(folder).lexically_normal();
    project.id = randomId();
    project.name = name;
    project.createdAt = nowIso();
    fs::create_directories(project.folder);
    saveProject(project);
    return project;
}
TrainingProject loadProject(const fs::path& folder) {
    if (!fs::is_regular_file(folder / "boccia-training.json")) throw std::runtime_error("학습 프로젝트 폴더가 아닙니다: " + utf8(folder));
    const Json document = readJson(folder / "boccia-training.json");
    if (document.value("format", "") != "boccia-training-1") throw std::runtime_error("학습 프로젝트 형식이 아닙니다: " + utf8(folder));
    TrainingProject project;
    project.folder = fs::absolute(folder).lexically_normal();
    project.id = document.value("id", "");
    project.name = document.value("name", "");
    project.createdAt = document.value("created_at", "");
    for (const auto& item : document.value("exports", Json::array())) project.exports.push_back(fromUtf8(item.at("folder").get<std::string>()));
    const Json assignment = document.value("assignment", Json::object());   // named: items() must not outlive a temporary
    for (const auto& [unit, split] : assignment.items()) project.assignment[unit] = split.get<std::string>();
    project.settings = document.value("settings", Json::object());
    if (!project.settings.is_object()) project.settings = Json::object();
    project.runs = document.value("runs", Json::array());
    return project;
}
void saveProject(const TrainingProject& project) {
    Json exports = Json::array();
    for (const auto& folder : project.exports) exports.push_back({{"folder", genericUtf8(folder)}});
    writeText(project.folder / "boccia-training.json", Json({{"format", "boccia-training-1"}, {"id", project.id}, {"name", project.name},
                                                             {"created_at", project.createdAt}, {"exports", exports},
                                                             {"assignment", project.assignment}, {"settings", project.settings},
                                                             {"runs", project.runs}}).dump(2));
}


std::vector<fs::path> exportFoldersIn(const fs::path& chosen) {
    const fs::path root = fs::absolute(chosen).lexically_normal();
    const auto isExport = [](const fs::path& folder) { return fs::is_regular_file(folder / "manifest.json"); };
    const auto finished = [](const fs::path& folder) { return !fs::exists(folder / "INCOMPLETE.txt"); };
    if (isExport(root)) {
        if (!finished(root)) throw std::runtime_error("내보내기가 끝나지 않은 폴더입니다: " + utf8(root));
        return {root};
    }
    // The folders below one that may hold exports: not a collect still arriving (".<name>.<random>.part"), not the hub's stores.
    const auto children = [](const fs::path& folder) {
        std::vector<fs::path> result;
        std::error_code error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            std::error_code kind;
            if (!it->is_directory(kind)) continue;
            const auto name = it->path().filename().wstring();
            if (name.starts_with(L".") || name == L"files" || name == L"jobs") continue;
            result.push_back(it->path());
        }
        return result;
    };
    std::vector<fs::path> found;
    const auto take = [&](const std::vector<fs::path>& folders) {
        for (const auto& folder : folders) if (isExport(folder) && finished(folder)) found.push_back(folder);
    };
    const auto level1 = children(root);
    take(level1);
    if (std::none_of(level1.begin(), level1.end(), isExport))
        for (const auto& child : level1) take(children(child));
    if (found.empty()) throw std::runtime_error("이 폴더에서 라벨러 내보내기를 찾지 못했습니다: " + utf8(root));
    std::sort(found.begin(), found.end(), [](const fs::path& x, const fs::path& y) { return x.generic_u8string() < y.generic_u8string(); });
    return found;
}

std::vector<ExportRead> readExports(const std::vector<fs::path>& folders) {
    std::vector<ExportRead> reads;
    for (const auto& folder : folders) {
        ExportRead read;
        read.folder = folder;
        try {
            read.missing = !fs::is_regular_file(folder / "manifest.json");
            read.info = readExport(folder);
            read.ok = true;
        } catch (const Json::exception&) {
            read.error = "manifest.json을 읽지 못했습니다: " + utf8(folder);
        } catch (const std::exception& error) {
            read.error = error.what();
        }
        reads.push_back(std::move(read));
    }
    return reads;
}

Resolved resolveAssignment(const Merged& merged, const Assignment& saved) {
    Resolved resolved;
    const auto known = [](const std::string& split) { return std::find(splitNames.begin(), splitNames.end(), split) != splitNames.end(); };
    for (const auto& unit : merged.units) {
        std::set<std::string> splits;
        std::vector<std::string> ids{unit.id};
        ids.insert(ids.end(), unit.aliases.begin(), unit.aliases.end());
        for (const auto& id : ids)
            if (const auto found = saved.find(id); found != saved.end() && known(found->second)) splits.insert(found->second);
        if (splits.size() == 1) resolved.assignment[unit.id] = *splits.begin();
        else if (splits.size() > 1) resolved.conflicts.push_back(unit.id);
    }
    return resolved;
}

DataView buildDataView(const std::vector<ExportRead>& reads, const Merged& merged, const Resolved& resolved) {
    DataView view;
    view.exports = int(reads.size());
    view.warnings = merged.warnings;
    view.conflicts = resolved.conflicts;
    for (const auto& warning : merged.warnings) {
        if (warning.starts_with("같은 프레임의 이미지가")) ++view.differentImages;
        else if (warning.starts_with("같은 이미지가 있는 자료를")) ++view.joined;
    }
    // Where each unit is listed: the newest readable export that has it or one of its aliases (decision 4).
    std::map<std::string, std::string> unitOf;   // a unit or alias id -> the unit
    for (const auto& unit : merged.units) { unitOf[unit.id] = unit.id; for (const auto& alias : unit.aliases) unitOf[alias] = unit.id; }
    std::map<std::string, size_t> owner;
    for (size_t i = 0; i < reads.size(); ++i) {
        if (!reads[i].ok) continue;
        const auto& info = reads[i].info;
        std::set<std::string> ids;
        for (const auto& item : info.items) ids.insert(info.projectId + "/" + item.recording);
        for (const auto& frame : info.frames) ids.insert(info.projectId + "/" + frame.recording);
        for (const auto& id : ids) {
            const auto unit = unitOf.find(id);
            if (unit == unitOf.end()) continue;
            if (const auto found = owner.find(unit->second); found == owner.end() || reads[found->second].info.createdAt <= info.createdAt)
                owner[unit->second] = i;
        }
    }
    bool anyRead = false;
    view.yolo = view.coco = true;
    for (const auto& read : reads) {
        DataGroup group;
        group.folder = read.folder;
        group.name = utf8(read.folder.filename());
        group.missing = !read.ok;
        group.error = read.error;
        if (!read.ok) ++view.missing;
        else {
            anyRead = true;
            group.projectName = read.info.projectName;
            view.yolo = view.yolo && read.info.yolo;
            view.coco = view.coco && read.info.cocoDetection;
        }
        view.groups.push_back(std::move(group));
    }
    if (!anyRead) view.yolo = view.coco = false;
    for (const auto& unit : merged.units) {
        view.images += unit.images;
        view.balls += unit.balls;
        DataRow row{unit.id, unit.title, unit.kind, int(unit.cameras.size()), unit.images, unit.balls, ""};
        if (const auto split = resolved.assignment.find(unit.id); split != resolved.assignment.end()) row.split = split->second;
        else if (unit.images > 0) ++view.unassigned;
        const auto found = owner.find(unit.id);
        if (found == owner.end()) continue;
        auto& group = view.groups[found->second];
        (unit.kind == "capture" ? group.captures : group.folders) += 1;
        group.images += unit.images;
        group.rows.push_back(std::move(row));
    }
    view.split = splitImages(merged, resolved.assignment);
    view.ready = view.missing == 0 && view.conflicts.empty();
    if (view.ready) {
        try { checkAssignment(merged, resolved.assignment); } catch (const std::exception&) { view.ready = false; }
    }
    return view;
}

std::array<int, 3> splitPercents(const std::array<int, 3>& images) {
    const int total = images[0] + images[1] + images[2];
    if (total <= 0) return {};
    std::array<int, 3> percents{};
    for (size_t i = 0; i < 3; ++i) percents[i] = int(std::lround(images[i] * 100.0 / total));
    return percents;
}
}
