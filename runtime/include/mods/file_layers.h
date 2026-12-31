#pragma once

// The files/ layers of the user mods (docs/mod-system-phase1.md step 3, decision D6): which files of the enabled mods'
// files/ folders the DVD layer (hle/storage/dvd.cpp DVDInit) serves on top of the extracted disc, and what each one
// replaces. Pure C++ on the file system, like mods/loader.h, so runtime/tests/mod_loader_tests.cpp checks it.
//
// PlanFileLayers(sources, vanilla) walks each source's files/ folder in load order (sources[0] first; a later mod
// wins), every folder's entries sorted by name, and maps <mod>/files/<rel> to the disc path "/<rel>". Disc paths are
// compared case-folded with DvdFstContract::NormalizeLookupPath, the way the DVD lookup does. `vanilla` holds the
// lookup keys of the files the disc serves before the mods (the extracted files/ and sys/ scans). Skipped, with a report
// line each:
//   - a top-level entry named sys (any case): /sys/ holds the system files (boot.bin, bi2.bin, apploader.img, fst.bin,
//     main.dol), which a mod cannot replace or add to in phase 1 (error);
//   - a folder whose disc path is a file of the disc or of an earlier layer: an .apf folder (files/oga2.apf/) or an
//     .afs folder (files/oga_bgm.afs/) holds archive entries (phase 2 steps 1 and 2): it is not served as files but
//     listed in `archiveFolders` for the composers (mods/archive_compose.h, mods/afs_writer.h); any other file as a
//     folder is a warning. The archive itself as a plain file (files/oga2.apf) is a whole replacement like any other
//     file;
//   - a file whose disc path is a folder of the disc or of an earlier layer (warning; the FST cannot hold both);
//   - a file larger than a 32-bit DVD file length, or one whose size cannot be read (warning).
// Each file that is served gets one FileOverride: the disc's file ("vanilla"), an earlier mod's file (its id), or
// nothing (a new file). A path that two mods serve has two rows, in load order; the last one is what the game reads.
// A source without a files/ folder adds nothing.

#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

inline constexpr const char* kModFilesFolder = "files";
inline constexpr const char* kModTexturesFolder = "textures";

struct FileLayerSource {
    std::string id;                        // the mod's id
    std::filesystem::path filesDirectory;  // <mod>/files
};

struct LayerFile {
    std::string dvdPath;            // "/movie/oga2op.sfd", the case of the mod's file names
    std::filesystem::path hostPath;
    uint32_t size = 0;
    size_t layer = 0;               // index into the sources
};

// A mod's folder named like an archive file it lies over (files/oga2.apf/, files/oga_bgm.afs/): its files are archive
// entries.
struct ArchiveFolder {
    std::string dvdPath;              // the archive's disc path, "/oga2.apf" (the case of the mod's folder name)
    std::filesystem::path directory;  // <mod>/files/oga2.apf
    size_t layer = 0;                 // index into the sources
};

struct FileLayerPlan {
    std::vector<LayerFile> files;            // to register in this order (later wins)
    std::vector<ArchiveFolder> archiveFolders;  // in load order
    std::vector<FileOverride> overrides;     // one per file of `files`, sorted by disc path, then load order
    std::vector<ReportLine> report;
};

// The DVD lookup key of a disc path (DvdFstContract::NormalizeLookupPath): forward slashes, canonical, lowercase.
std::string FileLayerKey(std::string_view dvdPath);

FileLayerPlan PlanFileLayers(const std::vector<FileLayerSource>& sources, const std::set<std::string>& vanilla);

}  // namespace mods
