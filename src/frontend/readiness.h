#pragma once
#include "software_db.h"
#include <string>
#include <vector>
namespace m2::frontend {
// How ready a title is to run with the files the user has provided:
// Ready (everything found), Limited (boots, but a part the software is known
// to use is missing), Missing (a part it cannot start without is missing).
// Unknown is for media not in the software database, where nothing beyond
// the boot ROM can be checked.
enum class Readiness { Ready, Limited, Missing, Unknown };
struct ReadinessReport {
    Readiness level{Readiness::Ready};
    std::vector<std::string> missing;   // What to provide, most severe first.
    std::vector<std::string> automatic; // Parts the emulator supplies itself.
};
// `resolved` is the title's launch config after ResolveMediaLaunchConfig and,
// when saves are isolated, ApplyIsolatedSavePaths (so existing saves count).
ReadinessReport AssessReadiness(const LaunchConfig& resolved, const SoftwareEntry* entry);
const char* ReadinessName(Readiness);
}
