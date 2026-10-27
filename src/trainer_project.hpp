#pragma once
// The training project of Boccia Trainer (design/trainer/DESIGN.md): labeler exports read from their manifests, merged
// into one set of images, split by recording, and written as dataset definitions that point at the exported images.
#include <nlohmann/json.hpp>
#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace boccia::trainer {
using Json = nlohmann::json;

struct ExportItem {
    std::string recording, title, kind;
};
struct ExportFrame {
    std::string key, recording, camera, sha256;
    int frame = 0, boxes = 0;
    std::filesystem::path image;   // absolute path of the exported PNG
};
struct ExportInfo {
    std::filesystem::path folder;  // absolute
    std::string createdAt, fingerprint, projectId, projectName;
    bool yolo = false, cocoDetection = false;
    std::vector<ExportItem> items;
    std::vector<ExportFrame> frames;
};
// Reads <folder>/manifest.json of a labeler export (format boccia-labeler-export-1). Throws with a Korean message that
// names the folder when it or its manifest is missing, or when the manifest is of another format.
ExportInfo readExport(const std::filesystem::path& folder);

// One recording or photo folder, the unit a split assigns. Its id is "<project id>/<recording id>".
struct Unit {
    std::string id, title, projectName, kind;
    int images = 0, balls = 0;
    std::vector<std::string> cameras;
    std::vector<std::string> aliases;   // ids of units with the same images (the same recording under another project id), counted here
};
struct MergedFrame {
    std::string identity;          // "<project id>/<frame key>"
    std::string unit;              // the unit it counts in: after a join the first seen unit's id, maybe of another project
    std::string camera, sha256;
    int frame = 0, boxes = 0;
    size_t source = 0;             // index, in the exports given to merge, of the export whose labels are used
    std::filesystem::path image;
};
struct Merged {
    std::vector<Unit> units;         // first seen first, in the order of the exports given
    std::vector<MergedFrame> frames; // sorted by identity
    std::vector<std::string> warnings;
};
// One image per identity and per image hash. When several exports have the same frame, the latest export (created_at) gives
// its labels and names its unit; a different image hash for the same frame is reported in warnings. Units that share an
// image become one unit, named by the first seen, and each join is reported in warnings too.
Merged merge(const std::vector<ExportInfo>& exports);

inline constexpr std::array<const char*, 3> splitNames{"train", "val", "test"};
using Assignment = std::map<std::string, std::string>;   // unit id -> "train" | "val" | "test"
// About 80/10/10 by images. The test set, then the validation set, takes the units whose sum comes nearest 10% of all
// images; the rest is for training. Units are never divided, and units without images are left out. Needs three units
// with images.
Assignment proposeSplit(const std::vector<Unit>& units);
std::array<int, 3> splitImages(const Merged& merged, const Assignment& assignment);   // train, val, test
// Throws unless every unit with images is assigned and train, val and test all have images.
void checkAssignment(const Merged& merged, const Assignment& assignment);

struct Dataset {
    std::filesystem::path folder;  // <project>/data/<fingerprint>
    std::string fingerprint;       // 8 hex characters
    bool yolo = false, coco = false;
};
// Writes yolo/{train,val,test}.txt and yolo/data.yaml when every export used has YOLO labels, coco/{train,val,test}.json
// when every export used has COCO detection, then dataset.json. The images are not copied. The JSON files are ASCII, since
// pycocotools opens them with the default codec. The same exports, split and formats give the same fingerprint; a folder whose
// dataset.json has the same format and hash is reused as it is, any other is written again.
Dataset writeDataset(const std::filesystem::path& projectFolder, const std::vector<ExportInfo>& exports, const Merged& merged,
                     const Assignment& assignment);

struct TrainingProject {
    std::filesystem::path folder;  // absolute
    std::string id, name, createdAt;
    std::vector<std::filesystem::path> exports;   // absolute export folders; an export folder never changes after it is made
    Assignment assignment;
    Json settings = Json::object();               // the model choices of the training tab (trainer_jobs.hpp)
    Json runs = Json::array();
};
TrainingProject createProject(const std::filesystem::path& folder, const std::string& name);
TrainingProject loadProject(const std::filesystem::path& folder);   // does not read the exports
void saveProject(const TrainingProject& project);                   // boccia-training.json, replaced in one step

// The export folders a chosen folder holds: the folder itself when it has manifest.json, else its children that have one,
// else their children (a hub's exports\<worker>\<collect>). Folders starting with "." (a hub collect still arriving),
// "files", "jobs" and folders with INCOMPLETE.txt are skipped. Sorted by path. Throws in Korean naming the folder when
// none is found, or when the chosen folder itself has INCOMPLETE.txt.
std::vector<std::filesystem::path> exportFoldersIn(const std::filesystem::path& chosen);

struct ExportRead {
    std::filesystem::path folder;
    bool ok = false;
    ExportInfo info;              // when ok
    std::string error;            // Korean, names the folder, when not ok
    bool missing = false;         // the folder or its manifest is gone (not a damaged manifest)
};
std::vector<ExportRead> readExports(const std::vector<std::filesystem::path>& folders);   // never throws

struct Resolved {
    Assignment assignment;                  // by the merged units' ids
    std::vector<std::string> conflicts;     // unit ids left unassigned because the unit and its aliases disagreed
};
// A saved assignment on today's units: an alias's split moves to its unit; disagreeing splits leave the unit unassigned.
Resolved resolveAssignment(const Merged& merged, const Assignment& saved);

struct DataRow { std::string unit, title, kind; int cameras = 0, images = 0, balls = 0; std::string split; };   // split "" when unassigned
struct DataGroup {
    std::filesystem::path folder; std::string name, projectName;   // name: the folder's own name
    bool missing = false; std::string error;
    int captures = 0, folders = 0, images = 0;                      // of its rows: kind "capture" and the others
    std::vector<DataRow> rows;
};
struct DataView {
    std::vector<DataGroup> groups;          // in the project's export order
    int exports = 0, images = 0, balls = 0, unassigned = 0, missing = 0;
    std::array<int, 3> split{};             // train, val, test images
    int differentImages = 0, joined = 0;    // counts of the merge warnings by kind
    std::vector<std::string> warnings, conflicts;
    bool yolo = false, coco = false;        // every readable export has the format
    bool ready = false;                     // no missing export, no conflict, checkAssignment passes
};
// A unit is listed under the newest export (created_at, then the later in the list) that has it.
DataView buildDataView(const std::vector<ExportRead>& reads, const Merged& merged, const Resolved& resolved);
std::array<int, 3> splitPercents(const std::array<int, 3>& images);   // whole percents of the sum; {0,0,0} when empty
}
