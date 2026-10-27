// Tests of the training project core (design/trainer/DESIGN.md). The exports here are small fakes: the core never
// decodes an image, so the PNG files hold a few bytes.
#include "trainer_project.hpp"
#include "trainer_jobs.hpp"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <windows.h>
#include <shellapi.h>

using namespace boccia::trainer;
namespace fs = std::filesystem;

void check(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
template <class F> void fails(F action, const char* message) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}
std::string slurp(const fs::path& file) { std::ifstream input(file, std::ios::binary); return {std::istreambuf_iterator<char>(input), {}}; }
// A labeler export with `count` frames per recording, one ball each unless `balls` gives each recording's balls (spread
// over its frames, the remainder one by one from the first). Frames are on camera-0, or on camera-0/1/2 in turn for a
// recording whose id starts with "c"; one whose id starts with "photos" is a folder of images. `salt` changes the image
// hashes; an empty projectName gives "프로젝트 <project>".
fs::path fakeExport(const fs::path& root, const std::string& name, const std::string& created, const std::string& project,
                    const std::vector<std::pair<std::string, int>>& recordings, bool yolo = true, bool coco = true,
                    const std::string& salt = "", double x = .5, const std::string& projectName = "", const std::vector<int>& balls = {}) {
    const fs::path folder = root / name;
    fs::create_directories(folder / "images"); fs::create_directories(folder / "labels"); fs::create_directories(folder / "annotations");
    Json frames = Json::array(), items = Json::array(), images = Json::array(), annotations = Json::array();
    int imageId = 0;
    for (size_t r = 0; r < recordings.size(); ++r) {
        const auto& [recording, count] = recordings[r];
        items.push_back({{"recording", recording}, {"title", "촬영 " + recording}, {"name", recording},
                         {"kind", recording.starts_with("photos") ? "images" : "capture"}});
        for (int i = 0; i < count; ++i) {
            const std::string camera = recording.starts_with("c") ? "camera-" + std::to_string(i % 3) : "camera-0";
            const int boxes = r < balls.size() ? balls[r] / count + (i < balls[r] % count ? 1 : 0) : 1;
            const std::string stem = recording + "_" + camera + "_" + std::to_string(i), file = "images/" + stem + ".png";
            std::ofstream(folder / file, std::ios::binary) << "png";
            if (yolo) std::ofstream(folder / "labels" / (stem + ".txt"), std::ios::binary) << "0 " << x << " 0.5 0.1 0.1\n";
            frames.push_back({{"key", recording + "/" + camera + "/" + std::to_string(i)}, {"recording", recording}, {"camera", camera},
                              {"frame", i}, {"file_name", file}, {"sha256", recording + std::to_string(i) + salt}, {"boxes", boxes}});
            images.push_back({{"id", ++imageId}, {"file_name", file}, {"width", 1440}, {"height", 1080}, {"camera_id", camera},
                              {"recording_id", recording}, {"frame_index", i}});
            annotations.push_back({{"id", imageId}, {"image_id", imageId}, {"category_id", 1}, {"bbox", {x * 1440, 20, 30, 30}},
                                   {"area", 900}, {"iscrowd", 0}, {"occluded", false}});
        }
    }
    if (coco) std::ofstream(folder / "annotations/instances_detection.json", std::ios::binary)
                  << Json({{"images", images}, {"annotations", annotations}, {"categories", Json::array({{{"id", 1}, {"name", "boccia_ball"}}})}}).dump();
    std::ofstream(folder / "manifest.json", std::ios::binary)
        << Json({{"format", "boccia-labeler-export-1"}, {"created_at", created}, {"fingerprint", name},
                 {"project", {{"id", project}, {"name", projectName.empty() ? "프로젝트 " + project : projectName}, {"source_signature", "signature-" + project}}},
                 {"items", items}, {"formats", {{"yolo", yolo}, {"coco_detection", coco}}}, {"frames", frames}}).dump();
    return folder;
}

void exportTests(const fs::path& root) {
    const auto folder = fakeExport(root, "2026-10-14-0930-aaaa", "2026-10-14T00:30:00Z", "p1", {{"r1", 2}}, true, false);
    const auto info = readExport(folder);
    check(info.folder == fs::absolute(folder).lexically_normal() && info.projectId == "p1" && info.projectName == "프로젝트 p1",
          "an export must give its folder and project");
    check(info.yolo && !info.cocoDetection && info.items.size() == 1 && info.items[0].title == "촬영 r1", "an export must give its formats and items");
    check(info.frames.size() == 2 && info.frames[1].key == "r1/camera-0/1" && info.frames[1].image == info.folder / "images" / "r1_camera-0_1.png",
          "an export must give every frame with the absolute image path");
    fails([&] { readExport(root / u8"없는 내보내기"); }, "a missing export folder must be refused");
    const auto other = root / "not-an-export";
    fs::create_directories(other);
    std::ofstream(other / "manifest.json", std::ios::binary) << Json({{"format", "something-else"}}).dump();
    fails([&] { readExport(other); }, "a manifest of another format must be refused");
    // The legacy label work has no project id; its source signature stands in.
    const auto legacy = fakeExport(root, "legacy", "2026-10-14T00:31:00Z", "", {{"r9", 1}});
    check(readExport(legacy).projectId == "signature-", "an export without a project id must use the source signature");
}

// An export held in memory, which merge never opens: one frame per (recording, image hash) pair.
ExportInfo memoryExport(const std::string& created, const std::string& project, const std::vector<std::pair<std::string, std::string>>& frames) {
    ExportInfo info;
    info.createdAt = created; info.projectId = project; info.projectName = "프로젝트 " + project;
    for (const auto& [recording, hash] : frames) {
        if (std::none_of(info.items.begin(), info.items.end(), [&](const ExportItem& item) { return item.recording == recording; }))
            info.items.push_back({recording, recording, "capture"});
        info.frames.push_back({recording + "/" + hash, recording, "camera-0", hash, 0, 1, {}});
    }
    return info;
}

void mergeTests(const fs::path& root) {
    // B is newer than A and has r2 again, with other image hashes and another title, kind and project name; r3 is only in B.
    const auto a = readExport(fakeExport(root, "merge-a", "2026-10-14T01:00:00Z", "p1", {{"r1", 4}, {"r2", 3}}));
    const auto folderB = fakeExport(root, "merge-b", "2026-10-14T02:00:00Z", "p1", {{"r2", 3}, {"r3", 2}}, true, true, "x");
    auto manifestB = Json::parse(slurp(folderB / "manifest.json"));
    manifestB["items"][0]["title"] = "촬영 r2 (다시)"; manifestB["items"][0]["kind"] = "images"; manifestB["project"]["name"] = "프로젝트 p1 (바뀜)";
    std::ofstream(folderB / "manifest.json", std::ios::binary) << manifestB.dump();
    const auto b = readExport(folderB);
    for (const auto& merged : {merge({a, b}), merge({b, a})}) {
        const auto named = std::find_if(merged.units.begin(), merged.units.end(), [](const Unit& unit) { return unit.id == "p1/r2"; });
        check(named != merged.units.end() && named->title == "촬영 r2 (다시)" && named->kind == "images" && named->projectName == "프로젝트 p1 (바뀜)",
              "the newest export must name a unit: its title, kind and project name");
        check(merged.frames.size() == 9, "a frame in two exports must be counted once");
        check(merged.units.size() == 3 && merged.units[0].id.starts_with("p1/r"), "units must be <project>/<recording>, once each");
        const auto newer = std::count_if(merged.frames.begin(), merged.frames.end(),
                                         [](const MergedFrame& frame) { return frame.unit == "p1/r2" && frame.sha256.ends_with("x"); });
        check(newer == 3, "the latest export must give the frames it shares with an older one");
        check(merged.warnings.size() == 3, "a frame whose image hash differs between exports must be reported");
        int images = 0, balls = 0;
        for (const auto& unit : merged.units) { images += unit.images; balls += unit.balls; }
        check(images == 9 && balls == 9, "units must count their images and balls");
        check(std::is_sorted(merged.frames.begin(), merged.frames.end(), [](const MergedFrame& x, const MergedFrame& y) { return x.identity < y.identity; }),
              "frames must be sorted by identity");
    }
    const auto merged = merge({a, b});
    check(merged.units[0].id == "p1/r1" && merged.units[0].title == "촬영 r1" && merged.units[0].projectName == "프로젝트 p1" &&
          merged.units[0].cameras == std::vector<std::string>{"camera-0"}, "a unit must carry its title, project and cameras");
    // Two projects with the same recording id are different units, as long as their images differ.
    const auto c = readExport(fakeExport(root, "merge-c", "2026-10-14T03:00:00Z", "p2", {{"r1", 1}}, true, true, "c"));
    check(merge({a, c}).units.size() == 3, "the same recording id in two projects must be two units");
    // The same recording from the legacy label work (its id is the source signature) has the same images as A, and D is
    // newer: one unit, named by the first seen, with every image counted once and D's labels used.
    const auto d = readExport(fakeExport(root, "merge-d", "2026-10-14T01:30:00Z", "", {{"r1", 4}, {"r2", 3}}));
    const auto joined = merge({a, d});
    check(joined.units.size() == 2 && joined.units[0].id == "p1/r1" && joined.units[1].id == "p1/r2", "units with the same images must be one unit, named by the first seen");
    check(joined.units[0].aliases == std::vector<std::string>{"signature-/r1"}, "a unit must list the ids of the units that joined it");
    check(joined.frames.size() == 7 && joined.units[0].images == 4 && joined.warnings.size() == 2, "an image in two units must be counted once, and the join reported");
    check(std::all_of(joined.frames.begin(), joined.frames.end(), [](const MergedFrame& frame) { return frame.source == 1 && frame.unit.starts_with("p1/"); }),
          "the joined unit must hold the frames of the newer export");
    const auto reversed = merge({d, a});
    check(reversed.units.size() == 2 && reversed.units[0].id == "signature-/r1" && reversed.units[0].aliases == std::vector<std::string>{"p1/r1"},
          "the unit that comes first in the exports given must name the joined unit");
    check(reversed.frames.size() == 7 && std::all_of(reversed.frames.begin(), reversed.frames.end(), [](const MergedFrame& frame) { return frame.source == 0; }),
          "the newer export must give the labels whichever way round the exports come");
    // E has the first two images of A's r1: A's r1 keeps its other two, and counts them with E's.
    const auto e = readExport(fakeExport(root, "merge-e", "2026-10-14T01:40:00Z", "p9", {{"r1", 2}}));
    const auto partial = merge({a, e});
    check(partial.units.size() == 2 && partial.units[0].id == "p1/r1" && partial.units[0].aliases == std::vector<std::string>{"p9/r1"} && partial.units[0].images == 4 &&
          partial.frames.size() == 7, "units that share some images must be one unit with every image once");
    check(partial.warnings == std::vector<std::string>{"같은 이미지가 있는 자료를 하나로 셉니다: 촬영 r1 ← 촬영 r1 (프로젝트 p9)"}, "a join must be reported once, naming both units");
    // Within one export the first frame by identity keeps an image that two recordings share; a frame without a hash is no image.
    const auto twice = merge({memoryExport("2026-10-14T01:00:00Z", "p", {{"rA", "h1"}, {"rB", "h1"}, {"rB", "h2"}})});
    check(twice.units.size() == 1 && twice.units[0].aliases == std::vector<std::string>{"p/rB"} && twice.frames.size() == 2 && twice.frames[0].identity == "p/rA/h1" &&
          twice.frames[1].identity == "p/rB/h2" && twice.frames[1].unit == "p/rA", "the first frame by identity must keep an image that two recordings of one export share");
    const auto blank = merge({memoryExport("2026-10-14T01:00:00Z", "p", {{"rA", ""}, {"rB", ""}})});
    check(blank.units.size() == 2 && blank.frames.size() == 2 && blank.warnings.empty(), "frames without an image hash must not be taken for the same image");
    // A chain: X's image is in Y, and Y's other image is in Z. The three units are one, named by the first seen either way.
    auto x = memoryExport("2026-10-14T01:00:00Z", "px", {{"rX", "h1"}}), y = memoryExport("2026-10-14T02:00:00Z", "py", {{"rY", "h1"}, {"rY", "h2"}}),
         z = memoryExport("2026-10-14T03:00:00Z", "pz", {{"rZ", "h2"}});
    z.projectName.clear();
    const auto chain = merge({x, y, z}), backwards = merge({z, y, x});
    check(chain.units.size() == 1 && chain.units[0].id == "px/rX" && chain.units[0].aliases == std::vector<std::string>{"py/rY", "pz/rZ"} && chain.units[0].images == 2 &&
          chain.frames.size() == 2 && chain.frames[0].unit == "px/rX" && chain.frames[1].unit == "px/rX", "units joined through a chain of shared images must be one unit");
    check(chain.warnings.size() == 2 && chain.warnings[1] == "같은 이미지가 있는 자료를 하나로 셉니다: rX ← rZ (pz/rZ)", "a unit without a project name must be named by its id in the report");
    check(backwards.units.size() == 1 && backwards.units[0].id == "pz/rZ" && backwards.units[0].aliases == std::vector<std::string>{"py/rY", "px/rX"},
          "the aliases of a joined unit must come in their former order");
    // One image in three exports (legacy work before and after a move, and a project): the first seen names the unit, the
    // newest export gives the labels.
    const auto three = merge({memoryExport("2026-10-14T02:00:00Z", "p0", {{"r1", "h"}}), memoryExport("2026-10-14T01:00:00Z", "p1", {{"r1", "h"}}),
                              memoryExport("2026-10-14T05:00:00Z", "p2", {{"r1", "h"}})});
    check(three.units.size() == 1 && three.units[0].id == "p0/r1" && three.units[0].aliases == std::vector<std::string>{"p1/r1", "p2/r1"} &&
          three.units[0].images == 1 && three.frames.size() == 1 && three.frames[0].unit == "p0/r1" && three.frames[0].source == 2,
          "one image in three exports must be one unit, named by the first seen, with the newest export's labels");
    // Joins that meet in a newer middle export: B's image is kept in C, and C's other image in A.
    const auto meet = merge({memoryExport("2026-10-14T03:00:00Z", "pA", {{"rA", "h2"}}), memoryExport("2026-10-14T01:00:00Z", "pB", {{"rB", "h1"}}),
                             memoryExport("2026-10-14T02:00:00Z", "pC", {{"rC", "h1"}, {"rC", "h2"}})});
    check(meet.units.size() == 1 && meet.units[0].id == "pA/rA" && meet.units[0].aliases == std::vector<std::string>{"pB/rB", "pC/rC"} && meet.units[0].images == 2,
          "units joined through a middle export must be one unit, named by the first seen");
}

Unit unit(const std::string& id, int images) { Unit result; result.id = id; result.title = id; result.images = images; return result; }
void splitTests(const fs::path& root) {
    // The 2026-10-09 data: recordings 01-09 and a photo folder.
    const std::vector<Unit> units{unit("p/01", 612), unit("p/02", 598), unit("p/03", 604), unit("p/04", 588), unit("p/05", 611),
                                  unit("p/06", 608), unit("p/07", 498), unit("p/08", 528), unit("p/09", 522), unit("p/photos", 48),
                                  unit("p/empty", 0)};
    const auto assignment = proposeSplit(units);
    check(assignment.at("p/09") == "test" && assignment.at("p/08") == "val", "test and val must take the units nearest 10% of the images");
    check(std::count_if(assignment.begin(), assignment.end(), [](const auto& entry) { return entry.second == "train"; }) == 8,
          "every other unit with images must be for training");
    check(!assignment.contains("p/empty"), "a unit without images must be left out");
    check(proposeSplit({units.rbegin(), units.rend()}) == assignment, "the proposal must not depend on the order of the units");
    // Small units are combined toward 10%; three large ones still give one unit to each split.
    const auto combined = proposeSplit({unit("a", 900), unit("b", 40), unit("c", 30), unit("d", 30), unit("e", 20)});
    // 10% of 1,020 is 102: the test set takes b (40), then c (70) and d (100); the validation set takes e; a trains.
    check(combined.at("a") == "train" && combined.at("b") == "test" && combined.at("c") == "test" && combined.at("d") == "test" &&
          combined.at("e") == "val", "several small units must be combined to come near 10%");
    const auto three = proposeSplit({unit("x", 100), unit("y", 100), unit("z", 100)});
    check(three.at("x") == "test" && three.at("y") == "val" && three.at("z") == "train", "three units must give one to each split");
    fails([&] { proposeSplit({unit("x", 10), unit("y", 10), unit("none", 0)}); }, "fewer than three units with images must be refused");
    // splitImages and checkAssignment on merged frames.
    const auto merged = merge({readExport(fakeExport(root, "split-a", "2026-10-14T04:00:00Z", "p1", {{"r1", 5}, {"r2", 2}, {"r3", 1}, {"r4", 0}}))});
    Assignment chosen{{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "test"}};
    check(splitImages(merged, chosen) == std::array<int, 3>{5, 2, 1}, "split counts must follow the assignment");
    checkAssignment(merged, chosen);   // r4 has no images and needs no split
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "val"}}); }, "an unassigned unit with images must be refused");
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "train"}, {"p1/r3", "test"}}); }, "an empty validation set must be refused");
    fails([&] { checkAssignment(merged, {{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "holdout"}}); }, "an unknown split must be refused");
}

std::vector<std::string> lines(const fs::path& file) {
    std::vector<std::string> result; std::ifstream input(file, std::ios::binary);
    for (std::string line; std::getline(input, line);) if (!line.empty()) result.push_back(line);
    return result;
}
fs::path fromText(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }
auto entries(const fs::path& folder) { return std::distance(fs::directory_iterator(folder), fs::directory_iterator{}); }
void datasetTests(const fs::path& root) {
    // B is newer and relabels r2: its balls sit at x = 0.25 instead of 0.5. The folder name has Korean and a space.
    const auto base = root / u8"내보내기 모음";
    const std::vector<ExportInfo> exports{readExport(fakeExport(base, "ds-a", "2026-10-14T05:00:00Z", "p1", {{"r1", 4}, {"r2", 3}})),
                                          readExport(fakeExport(base, "ds-b", "2026-10-14T06:00:00Z", "p1", {{"r2", 3}, {"r3", 2}}, true, true, "x", .25))};
    const auto merged = merge(exports);
    const Assignment assignment{{"p1/r1", "train"}, {"p1/r2", "val"}, {"p1/r3", "test"}};
    const auto project = root / u8"학습 프로젝트";
    const auto dataset = writeDataset(project, exports, merged, assignment);
    check(dataset.fingerprint.size() == 8 && dataset.folder == project / "data" / dataset.fingerprint && dataset.yolo && dataset.coco,
          "a dataset must go to data/<fingerprint> with both formats");
    // YOLO: absolute image paths in UTF-8; the labels are found beside them, so r2's come from the newer export.
    const auto val = lines(dataset.folder / "yolo" / "val.txt");
    check(lines(dataset.folder / "yolo" / "train.txt").size() == 4 && val.size() == 3 && lines(dataset.folder / "yolo" / "test.txt").size() == 2,
          "the YOLO lists must follow the split");
    for (const auto& line : val) {
        const auto image = fromText(line);
        check(image.is_absolute() && fs::exists(image) && image.parent_path().parent_path().filename() == "ds-b", "later export gives the labels (YOLO)");
    }
    // No path: line, so Ultralytics looks for the lists beside data.yaml: a project folder that is moved keeps working
    // while its exports stay where they are.
    const auto yaml = slurp(dataset.folder / "yolo" / "data.yaml");
    const auto yamlLines = lines(dataset.folder / "yolo" / "data.yaml");
    check(yaml.find("train: train.txt") != std::string::npos && yaml.find("0: boccia_ball") != std::string::npos &&
          std::none_of(yamlLines.begin(), yamlLines.end(), [](const std::string& line) { return line.starts_with("path:"); }),
          "data.yaml must name the lists and the class, and no path");
    // COCO: absolute file names; r2's annotations come from the newer export (x = 0.25 * 1440 = 360).
    const auto coco = Json::parse(slurp(dataset.folder / "coco" / "val.json"));
    check(coco["images"].size() == 3 && coco["annotations"].size() == 3 && coco["categories"][0]["name"] == "boccia_ball", "the COCO split must hold its images");
    for (const auto& image : coco["images"]) check(fromText(image["file_name"].get<std::string>()).is_absolute() && fs::exists(fromText(image["file_name"].get<std::string>())),
                                                   "a COCO image must name an existing absolute file");
    for (const auto& annotation : coco["annotations"]) check(annotation["bbox"][0].get<double>() == 360., "later export gives the labels (COCO)");
    std::set<int> ids; for (const auto& image : coco["images"]) ids.insert(image["id"].get<int>());
    for (const auto& annotation : coco["annotations"]) check(ids.contains(annotation["image_id"].get<int>()), "COCO annotations must point at the split's images");
    // The JSON that Python reads is ASCII: pycocotools opens a file with the default codec (cp949 on a Korean PC), which
    // cannot decode a Korean folder name. Parsed back, the escaped file_name still names the file.
    for (const char* name : {"coco/train.json", "coco/val.json", "coco/test.json", "dataset.json"}) {
        const auto text = slurp(dataset.folder / name);
        check(std::all_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; }), "the JSON files Python reads must be ASCII");
    }
    const auto firstImage = fromText(Json::parse(slurp(dataset.folder / "coco" / "train.json"))["images"][0]["file_name"].get<std::string>());
    check(firstImage.is_absolute() && fs::exists(firstImage), "an escaped COCO file_name must still name an existing absolute file");
    // dataset.json names its format and the full hash, of which the folder name is the start.
    const auto info = Json::parse(slurp(dataset.folder / "dataset.json"));
    const auto hash = info.value("hash", std::string());
    check(info.value("format", "") == "boccia-dataset-1" && hash.size() == 16 && hash.find_first_not_of("0123456789abcdef") == std::string::npos &&
          hash.starts_with(dataset.fingerprint), "dataset.json must name its format and the full hash");
    for (const auto& source : info.at("exports"))
        check(source.at("folder").get<std::string>().find('\\') == std::string::npos, "dataset.json must write its export folders with forward slashes");
    // The same data gives the same folder, which is reused; a folder without dataset.json is written again.
    const auto written = fs::last_write_time(dataset.folder / "dataset.json");
    check(writeDataset(project, exports, merged, assignment).fingerprint == dataset.fingerprint && fs::last_write_time(dataset.folder / "dataset.json") == written,
          "the same data must reuse its dataset folder");
    fs::remove(dataset.folder / "dataset.json"); fs::remove(dataset.folder / "yolo" / "test.txt");
    writeDataset(project, exports, merged, assignment);
    check(fs::exists(dataset.folder / "yolo" / "test.txt") && fs::exists(dataset.folder / "dataset.json"), "an unfinished dataset folder must be written again");
    // A dataset.json of another hash or format, or one that does not parse, is not a finished dataset of this data: written again.
    auto otherHash = info, otherFormat = info;
    otherHash["hash"] = "0000000000000000"; otherFormat["format"] = "boccia-dataset-0";
    for (const std::string& text : {otherHash.dump(), otherFormat.dump(), std::string("{\"format\": ")}) {
        std::ofstream(dataset.folder / "dataset.json", std::ios::binary | std::ios::trunc) << text;
        fs::remove(dataset.folder / "yolo" / "test.txt");
        writeDataset(project, exports, merged, assignment);
        check(Json::parse(slurp(dataset.folder / "dataset.json")).value("hash", "") == hash && fs::exists(dataset.folder / "yolo" / "test.txt"),
              "a dataset.json of another hash or format, or a damaged one, must be written again");
    }
    // The same frames in fewer formats are another dataset, not the same folder with files missing.
    auto withoutCoco = exports;
    for (auto& exported : withoutCoco) exported.cocoDetection = false;
    const auto fewer = writeDataset(project, withoutCoco, merged, assignment);
    check(fewer.fingerprint != dataset.fingerprint && fewer.yolo && !fewer.coco && !fs::exists(fewer.folder / "coco"),
          "the same frames in other formats must be another dataset folder");
    // Another split is another dataset.
    check(writeDataset(project, exports, merged, {{"p1/r1", "train"}, {"p1/r2", "test"}, {"p1/r3", "val"}}).fingerprint != dataset.fingerprint,
          "another split must give another fingerprint");
    // An export folder that was moved or copied is another place for the same images: the dataset must point at the copies.
    const auto moved = base / u8"옮긴 사본";
    fs::create_directories(moved);
    for (const char* name : {"ds-a", "ds-b"}) fs::copy(base / name, moved / name, fs::copy_options::recursive);
    const std::vector<ExportInfo> copies{readExport(moved / "ds-a"), readExport(moved / "ds-b")};
    const auto relocated = writeDataset(project, copies, merge(copies), assignment);
    check(relocated.fingerprint != dataset.fingerprint, "exports in another folder must give another fingerprint");
    for (const auto& line : lines(relocated.folder / "yolo" / "val.txt"))
        check(fs::exists(fromText(line)) && fromText(line).parent_path().parent_path().parent_path() == moved, "a dataset must name the images where its exports are");
    // An export without COCO detection: no coco folder.
    const std::vector<ExportInfo> yoloOnly{readExport(fakeExport(base, "ds-c", "2026-10-14T07:00:00Z", "p3", {{"r1", 2}, {"r2", 1}, {"r3", 1}}, true, false))};
    const auto partial = writeDataset(project, yoloOnly, merge(yoloOnly), {{"p3/r1", "train"}, {"p3/r2", "val"}, {"p3/r3", "test"}});
    check(partial.yolo && !partial.coco && !fs::exists(partial.folder / "coco"), "a format an export lacks must not be written");
    // Exports with neither format leave nothing to train on: refused before a dataset folder is made.
    const std::vector<ExportInfo> bare{readExport(fakeExport(base, "ds-d", "2026-10-14T08:00:00Z", "p4", {{"r1", 2}, {"r2", 1}, {"r3", 1}}, false, false))};
    const auto folders = entries(project / "data");
    fails([&] { writeDataset(project, bare, merge(bare), {{"p4/r1", "train"}, {"p4/r2", "val"}, {"p4/r3", "test"}}); }, "exports with neither YOLO nor COCO must be refused");
    check(entries(project / "data") == folders, "a refused dataset must not leave a folder");
    fails([&] { writeDataset(project, exports, merged, {{"p1/r1", "train"}}); }, "an incomplete split must be refused before writing");
}

void projectTests(const fs::path& root) {
    const auto folder = root / u8"프로젝트 파일";
    auto project = createProject(folder, "공 검출 2026-10");
    check(project.id.size() == 32 && project.name == "공 검출 2026-10" && fs::exists(folder / "boccia-training.json"), "a new project must be written at once");
    fails([&] { createProject(folder, "again"); }, "a folder that has a project must be refused");
    project.exports = {root / u8"내보내기 모음" / "ds-a", root / "gone"};   // the second folder does not exist
    project.assignment = {{"p1/r1", "train"}, {"p1/r2", "val"}};
    project.runs.push_back({{"model", "yolo26n"}});
    saveProject(project);
    check(slurp(folder / "boccia-training.json").find('\\') == std::string::npos, "a saved project must write its paths with forward slashes");
    const auto loaded = loadProject(folder);
    check(loaded.id == project.id && loaded.name == project.name && loaded.createdAt == project.createdAt, "a project must keep its identity");
    check(loaded.exports == project.exports && loaded.assignment == project.assignment && loaded.runs == project.runs,
          "a project must keep its exports, split and runs, even an export folder that is gone");
    check(!fs::exists(folder / "boccia-training.json.tmp"), "saving must not leave its temporary file");
    std::ofstream(root / "wrong.json", std::ios::binary) << "{}";
    fs::create_directories(root / "wrong"); fs::copy_file(root / "wrong.json", root / "wrong" / "boccia-training.json");
    fails([&] { loadProject(root / "wrong"); }, "a file of another format must be refused");
    fails([&] { loadProject(root / "nowhere"); }, "a folder without a project must be refused");
}

void dataViewTests(const fs::path& root) {
    // hub layout: exports\<worker>\<collect>, a collect still arriving and the hub's own folders.
    const auto hub = root / "hub" / "exports";
    fakeExport(hub / u8"김주년@Joonyeon", "2026-10-26-2111-af77368a", "2026-10-26T12:28:40.221465+00:00", "p1", {{"r1", 3}});
    fakeExport(hub / u8"김주년@Joonyeon", "2026-10-27-1008-af77368a", "2026-10-27T01:08:32.000000+00:00", "p1", {{"r1", 4}});
    fakeExport(hub / u8"김주년@Joonyeon", ".2026-10-27-1100-af77368a.1a2b3c4d.part", "2026-10-27T02:00:00Z", "p1", {{"r1", 5}});
    fs::create_directories(hub / "files"); fs::create_directories(hub / "jobs");
    const auto unfinished = fakeExport(hub / "other", "2026-10-27-0900-00000000", "2026-10-27T00:00:00Z", "p2", {{"r9", 1}});
    std::ofstream(unfinished / "INCOMPLETE.txt") << "x";
    const auto found = exportFoldersIn(hub);
    check(found.size() == 2 && found[0].filename() == "2026-10-26-2111-af77368a" && found[1].filename() == "2026-10-27-1008-af77368a",
          "hub layout: the finished collects under every worker, without .part, files, jobs or INCOMPLETE");
    check(exportFoldersIn(hub / u8"김주년@Joonyeon").size() == 2 && exportFoldersIn(found[0]) == std::vector<fs::path>{found[0]},
          "a worker folder or one collect must give its collects");
    fails([&] { exportFoldersIn(unfinished); }, "a chosen folder with INCOMPLETE.txt must be refused");
    fails([&] { exportFoldersIn(root / "hub"); }, "a folder with exports three levels down must be refused");   // exports is the child here, collects are grandchildren
    // The same recording collected twice is one unit with the later labels.
    const auto twice = readExports(found);
    const auto twiceMerged = merge({twice[0].info, twice[1].info});
    check(twiceMerged.units.size() == 1 && twiceMerged.frames.size() == 4, "two collects of one recording must be one unit");

    // missing and damaged exports
    const auto damaged = root / "damaged"; fs::create_directories(damaged);
    std::ofstream(damaged / "manifest.json", std::ios::binary) << "{\"format\": ";
    const auto reads = readExports({found[1], root / "gone", damaged});
    check(reads[0].ok && !reads[1].ok && reads[1].missing && !reads[2].ok && !reads[2].missing, "reads must tell a gone export from a damaged one");
    check(reads[2].error.find("manifest.json") != std::string::npos && reads[2].error.find("damaged") != std::string::npos &&
          reads[2].error.find("parse") == std::string::npos, "a damaged manifest must give a Korean error with the folder");

    // alias assignment: a recording exported under two project ids is one unit named by the first seen
    const auto a = readExport(fakeExport(root, "alias-a", "2026-10-14T01:00:00Z", "pa", {{"r1", 2}, {"r2", 2}, {"r3", 2}}));
    const auto b = readExport(fakeExport(root, "alias-b", "2026-10-14T02:00:00Z", "pb", {{"r1", 2}}));   // same hashes as pa/r1
    const auto merged = merge({a, b});
    const auto moved = resolveAssignment(merged, {{"pb/r1", "test"}, {"pa/r2", "val"}, {"pa/r3", "train"}});
    check(moved.assignment.at("pa/r1") == "test" && moved.conflicts.empty(), "an alias's split must move to its unit");
    const auto split = resolveAssignment(merged, {{"pa/r1", "train"}, {"pb/r1", "test"}, {"pa/r2", "val"}, {"pa/r3", "train"}});
    check(!split.assignment.contains("pa/r1") && split.conflicts == std::vector<std::string>{"pa/r1"},
          "alias assignment: disagreeing splits must leave the unit unassigned");

    // the view of the shot (data.png): two exports, nine captures and one photo folder
    const auto stadium = readExport(fakeExport(root, "2026-10-14-0930-1b11865a", "2026-10-14T00:30:00Z", "ps",
        {{"c01", 612}, {"c02", 598}, {"c03", 604}, {"c04", 588}, {"c05", 611}, {"c06", 608}, {"c07", 498}, {"c08", 528}, {"c09", 522}},
        true, true, "", .5, "경기장 테스트", {1180, 1094, 1122, 1086, 1129, 1116, 1252, 1040, 1022}));
    const auto practice = readExport(fakeExport(root, "2026-10-14-1012-7c40e2d1", "2026-10-14T01:12:00Z", "pp", {{"photos", 48}},
        true, true, "", .5, "연습장 사진", {148}));
    const auto shotMerged = merge({stadium, practice});
    Assignment shot; for (const auto& unit : shotMerged.units) shot[unit.id] = "train";
    shot["ps/c07"] = "val"; shot["ps/c08"] = "test"; shot["ps/c09"] = "test";
    std::vector<ExportRead> shotReads{{stadium.folder, true, stadium}, {practice.folder, true, practice}, {root / "gone", false, {}, "없음", true}};
    const auto view = buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, shot));
    check(view.exports == 3 && view.images == 5217 && view.balls == 10189 && view.split == std::array<int, 3>{3669, 498, 1050},
          "the view must count images, balls and splits once");
    check(splitPercents(view.split) == std::array<int, 3>{70, 10, 20}, "the split must show whole percents");
    check(view.groups.size() == 3 && view.groups[0].name == "2026-10-14-0930-1b11865a" && view.groups[0].projectName == "경기장 테스트" &&
          view.groups[0].captures == 9 && view.groups[0].images == 5169 && view.groups[1].folders == 1 && view.groups[1].images == 48,
          "the groups must follow the exports with their counts");
    check(view.groups[0].rows[6].title == "촬영 c07" && view.groups[0].rows[6].split == "val" && view.groups[0].rows[0].images == 612 &&
          view.groups[0].rows[0].balls == 1180 && view.groups[1].rows[0].kind == "images", "the rows must carry title, counts, kind and split");
    check(view.groups[0].rows[0].cameras == 3 && view.groups[1].rows[0].cameras == 1, "a row must count its cameras");
    check(view.groups[2].missing && view.groups[2].rows.empty() && view.missing == 1 && !view.ready, "a missing export must block training");
    shotReads.pop_back();
    check(buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, shot)).ready, "a full assignment over readable exports is ready");
    Assignment partial = shot; partial.erase("ps/c01");
    const auto open = buildDataView(shotReads, shotMerged, resolveAssignment(shotMerged, partial));
    check(open.unassigned == 1 && !open.ready && open.groups[0].rows[0].split.empty(), "an unassigned unit must block training");
    // A unit shown under the newest export that has it.
    const auto later = readExport(fakeExport(root, "later", "2026-10-15T00:00:00Z", "ps", {{"c01", 612}}, true, true, "", .5, "경기장 테스트", {1180}));
    const auto moved2 = merge({stadium, later});
    const auto both = buildDataView({{stadium.folder, true, stadium}, {later.folder, true, later}}, moved2, resolveAssignment(moved2, shot));
    check(both.groups[0].rows.size() == 8 && both.groups[1].rows.size() == 1 && both.groups[1].rows[0].unit == "ps/c01",
          "a unit must be listed under the newest export that has it");

    // settings round trip
    auto project = createProject(root / "settings-project", "설정");
    project.settings = {{"models", {{"yolo26", {{"on", true}, {"epochs", 3}}}}}};
    saveProject(project);
    check(loadProject(project.folder).settings == project.settings, "the model settings must be saved with the project");
}

void jobsTests() {
    check(defaultBatch(4, 16) == 4 && defaultBatch(4, 15.6) == 3 && defaultBatch(4, 8) == 2 && defaultBatch(4, 2) == 1 && defaultBatch(-1, 8) == -1,
          "the batch must shrink with the GPU memory below 16 GB");
    const auto choices = defaultChoices(16);
    check(choices.size() == 4 && choices[0].on && !choices[1].on && choices[0].epochs == 40 && choices[0].input == 1280 && choices[3].epochs == 12,
          "the defaults must follow DESIGN.md");
    check(runTitle(choices[0]) == "YOLO26 n · 40 에폭" && runTitle(choices[1]) == "D-FINE-S · 24 에폭", "run titles");
    auto edited = choices; edited[1].on = true; edited[1].epochs = 30;
    check(choicesFrom(choicesJson(edited), 16)[1].epochs == 30 && choicesFrom(Json::object(), 8)[1].batch == 2, "choices must round-trip");
    check(startedLabel("2026-10-14T14:02:00") == "10-14 14:02", "started label");
    check(durationLabel(1080, false) == "18분" && durationLabel(1461, true) == "약 24분" && durationLabel(3900, false) == "1시간 5분" &&
          durationLabel(20, false) == "1분 미만", "durations");
    double now = 0; FakeJobs running("running", [&] { return now; });
    const auto runs = running.runs();
    check(runs.size() == 4 && stateLabel(runs[0]) == "학습 중 17/40" && stateLabel(runs[1]) == "대기" && stateLabel(runs[2]) == "완료" &&
          stateLabel(runs[3]) == "중단 · 22/40" && running.running(), "the running sample");
    const auto progress = progressOf(runs[0], running.detail(runs[0].id));
    check(progress.bestEpoch == 16 && progress.bestMap == .962 && durationLabel(progress.elapsed, false) == "18분" &&
          durationLabel(progress.remaining, true) == "약 24분", "progress must follow decision 15");
    FakeJobs result("result", [&] { return now; });
    const auto evaluation = result.detail(result.runs()[0].id).evaluation;
    check(evaluation && evaluation->balls == 2062 && evaluation->cameras.size() == 3 && warnCamera(*evaluation) == 2, "the result sample");
    check(progressOf(result.runs()[0], result.detail(result.runs()[0].id)).bestEpoch == 37, "the result sample's best epoch must be 37 (result.png)");
    // start, advance, stop
    FakeJobs fresh("empty", [&] { return now; });
    check(fresh.runs().empty() && !fresh.running(), "an empty scenario has no runs");
    auto two = defaultChoices(16); two[0].epochs = 3; two[1].on = true; two[1].epochs = 2;
    fresh.start({two[0], two[1]}, Dataset{});
    now = .12; fresh.tick();
    check(fresh.runs()[0].choice.model == "yolo26" && fresh.runs()[0].state == RunState::Running && fresh.runs()[0].epoch == 2 &&
          fresh.runs()[1].state == RunState::Waiting, "a started queue must run the first and wait the second");
    fresh.stop();
    check(fresh.runs().size() == 1 && stateLabel(fresh.runs()[0]) == "중단 · 2/3" && !fresh.running(), "stop must keep the run and drop the waiting one");
}

// --write <project folder> <export folder>...: the dataset definition of real exports, for the loader check (Task 6).
int writeMode(int count, wchar_t** arguments) {
    if (count < 4) throw std::runtime_error("사용법: trainer_tests.exe --write <프로젝트 폴더> <내보내기 폴더>...");
    std::vector<ExportInfo> exports;
    for (int i = 3; i < count; ++i) exports.push_back(readExport(arguments[i]));
    const auto merged = merge(exports);
    const auto assignment = proposeSplit(merged.units);
    const auto dataset = writeDataset(arguments[2], exports, merged, assignment);
    const auto folder = dataset.folder.generic_u8string();
    const auto counts = splitImages(merged, assignment);
    std::cout << Json({{"fingerprint", dataset.fingerprint}, {"folder", std::string(folder.begin(), folder.end())}, {"yolo", dataset.yolo},
                       {"coco", dataset.coco}, {"images", {{"train", counts[0]}, {"val", counts[1]}, {"test", counts[2]}}},
                       {"warnings", merged.warnings}}).dump() << "\n";
    return 0;
}

// --write-fixture <folder>: the training project of the data.png shot for the app's hidden checks and captures
// (PLAN-2.md Task 5): two exports, the project "공 검출 2026-10" over them with the shot's split and YOLO26 n and
// D-FINE-S chosen, and "빈 프로젝트" without exports. A folder already there is written again.
int fixtureMode(int count, wchar_t** arguments) {
    if (count < 3) throw std::runtime_error("사용법: trainer_tests.exe --write-fixture <폴더>");
    const fs::path root = fs::absolute(arguments[2]).lexically_normal();
    fs::remove_all(root);
    const auto exports = root / "exports";
    // Titles as the labeler writes them: 촬영 01 for a capture, the folder's name for images.
    const auto retitle = [](const fs::path& folder, const std::map<std::string, std::string>& titles) {
        auto manifest = Json::parse(slurp(folder / "manifest.json"));
        for (auto& item : manifest["items"]) item["title"] = titles.at(item["recording"].get<std::string>());
        std::ofstream(folder / "manifest.json", std::ios::binary | std::ios::trunc) << manifest.dump();
    };
    const std::vector<std::pair<std::string, int>> captures{{"c01", 612}, {"c02", 598}, {"c03", 604}, {"c04", 588}, {"c05", 611},
                                                            {"c06", 608}, {"c07", 498}, {"c08", 528}, {"c09", 522}};
    const auto stadium = fakeExport(exports, "2026-10-14-0930-1b11865a", "2026-10-14T00:30:00Z", "ps", captures, true, true, "", .5, "경기장 테스트",
                                    {1180, 1094, 1122, 1086, 1129, 1116, 1252, 1040, 1022});
    std::map<std::string, std::string> titles;
    for (const auto& [recording, frames] : captures) titles[recording] = "촬영 " + recording.substr(1);
    retitle(stadium, titles);
    const auto practice = fakeExport(exports, "2026-10-14-1012-7c40e2d1", "2026-10-14T01:12:00Z", "pp", {{"photos", 48}}, true, true, "", .5, "연습장 사진", {148});
    retitle(practice, {{"photos", "연습장 사진"}});
    auto project = createProject(root / u8"공 검출 2026-10", "공 검출 2026-10");
    project.exports = {stadium, practice};
    for (const auto& [recording, frames] : captures) project.assignment["ps/" + recording] = "train";
    project.assignment["ps/c07"] = "val"; project.assignment["ps/c08"] = "test"; project.assignment["ps/c09"] = "test";
    project.assignment["pp/photos"] = "train";
    auto choices = defaultChoices(16);
    choices[1].on = true;
    project.settings = choicesJson(choices);
    saveProject(project);
    createProject(root / u8"빈 프로젝트", "빈 프로젝트");
    const auto merged = merge({readExport(stadium), readExport(practice)});
    const auto folder = project.folder.generic_u8string();
    std::cout << Json({{"project", std::string(folder.begin(), folder.end())}, {"images", int(merged.frames.size())}}).dump() << "\n";
    return 0;
}

// argv is ANSI even when compiled with /utf-8, so the arguments come from the wide command line.
int main() {
    try {
        int count = 0;
        const auto freeArguments = [](wchar_t** list) { LocalFree(list); };
        const std::unique_ptr<wchar_t*[], decltype(freeArguments)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), freeArguments);
        if (count >= 2 && std::wstring(arguments[1]) == L"--write") return writeMode(count, arguments.get());
        if (count >= 2 && std::wstring(arguments[1]) == L"--write-fixture") return fixtureMode(count, arguments.get());
        const auto root = fs::temp_directory_path() / ("boccia-trainer-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root);
        exportTests(root);
        mergeTests(root);
        splitTests(root);
        datasetTests(root);
        projectTests(root);
        dataViewTests(root);
        jobsTests();
        fs::remove_all(root);
        std::cout << "PASS: export manifests, merge, split, dataset, project file, data view, jobs\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
