#pragma once
#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace hearGOD {

struct AutoEqMeasurementEntry {
    std::string brand;
    std::string model;
    std::string source;
    std::string formFactor; // e.g. "over-ear", "in-ear", "earbud"
    std::string rig;        // optional, e.g. "Bruel & Kjaer 5128"
    std::string path;

    std::string displayLabel() const;
};

struct AutoEqTargetEntry {
    std::string name;
    std::string path;
    bool isRecommended = false;
};

struct AutoEqBrandFilterResult {
    std::string brand;
    std::vector<AutoEqMeasurementEntry> models;
};

class AutoEqCatalog {
public:
    void addMeasurement(AutoEqMeasurementEntry entry);
    void addTarget(AutoEqTargetEntry entry);
    void finalize();

    size_t totalMeasurements() const noexcept { return totalMeasurements_; }
    bool empty() const noexcept { return totalMeasurements_ == 0 && targets_.empty(); }

    const std::vector<std::string>& brands() const noexcept { return brands_; }
    const std::vector<AutoEqMeasurementEntry>& entriesForBrand(std::string_view brand) const;
    const std::vector<AutoEqTargetEntry>& targets() const noexcept { return targets_; }

private:
    std::vector<std::string> brands_;
    // Keyed by lowercased brand for case-insensitive grouping; maps to index in brandBuckets_.
    std::map<std::string, size_t> brandLookup_;
    std::vector<std::vector<AutoEqMeasurementEntry>> brandBuckets_;
    std::vector<AutoEqTargetEntry> targets_;
    size_t totalMeasurements_ = 0;
};

// Extract canonical headphone brand from a measurement filename stem (e.g. "64 Audio U12t" -> "64 Audio").
std::string extractAutoEqBrand(std::string_view modelName);

// Scan an AutoEq root folder containing measurements/ and targets/ subdirectories.
AutoEqCatalog scanAutoEqDirectory(const std::filesystem::path& rootDir,
                                    const std::vector<std::filesystem::path>& extraTargetFiles = {});

// Locate an AutoEq root directory (containing measurements/) without hardcoded user paths.
std::filesystem::path findAutoEqRoot(const std::filesystem::path& executablePath,
                                     const std::filesystem::path& currentWorkingDir,
                                     const std::filesystem::path& homeDir,
                                     const std::filesystem::path& envOverride);

// Filter brands and their measurements by space-separated case-insensitive tokens
// matched against brand, model, source, formFactor, and rig.
std::vector<AutoEqBrandFilterResult> filterAutoEqCatalog(const AutoEqCatalog& catalog,
                                                         std::string_view query);

} // namespace hearGOD
