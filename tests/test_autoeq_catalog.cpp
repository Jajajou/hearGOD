#include <gtest/gtest.h>
#include "hearGOD/autoeq_catalog.h"
#include <chrono>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace hearGOD;

namespace {

struct TempDirGuard {
    fs::path root;
    explicit TempDirGuard(const std::string& tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() / ("heargod_" + tag + "_" + std::to_string(stamp));
        fs::create_directories(root);
    }
    ~TempDirGuard()
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void touchFile(const fs::path& p, const char* content = "frequency,raw\n20,0\n")
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p);
    f << content;
}

} // namespace

TEST(AutoEqCatalog, ExtractBrandHandlesSingleAndMultiWordBrands)
{
    EXPECT_EQ(extractAutoEqBrand("Sennheiser HD 600"), "Sennheiser");
    EXPECT_EQ(extractAutoEqBrand("Audio-Technica ATH-M50x"), "Audio-Technica");
    EXPECT_EQ(extractAutoEqBrand("64 Audio U12t"), "64 Audio");
    EXPECT_EQ(extractAutoEqBrand("Kiwi Ears Orchestra Lite"), "Kiwi Ears");
    EXPECT_EQ(extractAutoEqBrand("Bowers & Wilkins Px8"), "Bowers & Wilkins");
    EXPECT_EQ(extractAutoEqBrand("Bang & Olufsen Beoplay H95"), "Bang & Olufsen");
    EXPECT_EQ(extractAutoEqBrand("Tin HiFi T2"), "Tin HiFi");
    EXPECT_EQ(extractAutoEqBrand("Campfire Audio Andromeda"), "Campfire Audio");
    EXPECT_EQ(extractAutoEqBrand("UnknownModelOnly"), "UnknownModelOnly");
}

TEST(AutoEqCatalog, ScansMeasurementsTargetsAndMergesBrandCasing)
{
    TempDirGuard tmp("catalog_scan");
    const fs::path root = tmp.root / "autoeq";

    touchFile(root / "measurements/oratory1990/data/over-ear/HIFIMAN HE400se.csv");
    touchFile(root / "measurements/Filk/data/over-ear/Hifiman Sundara.csv");
    touchFile(root / "measurements/oratory1990/data/in-ear/Moondrop Chu.csv");
    touchFile(root / "measurements/Rtings/data/over-ear/Bruel & Kjaer 5128/Focal Bathys.csv");
    touchFile(root / "measurements/.DS_Store", "junk");
    touchFile(root / "measurements/oratory1990/data/in-ear/readme.txt", "ignore");

    touchFile(root / "targets/Harman over-ear 2018.csv");
    touchFile(root / "targets/Custom Flat.csv");
    touchFile(tmp.root / "PEQdB Diamond.txt", "20.0 80.0\n");

    const AutoEqCatalog cat = scanAutoEqDirectory(root, { tmp.root / "PEQdB Diamond.txt" });

    EXPECT_EQ(cat.totalMeasurements(), 4u);
    ASSERT_EQ(cat.brands().size(), 3u);
    EXPECT_EQ(cat.brands()[0], "Focal");
    EXPECT_EQ(cat.brands()[1], "HIFIMAN"); // case-insensitively merged, prefers uppercase/canonical
    EXPECT_EQ(cat.brands()[2], "Moondrop");

    const auto hifiman = cat.entriesForBrand("HIFIMAN");
    ASSERT_EQ(hifiman.size(), 2u);
    EXPECT_EQ(hifiman[0].model, "HIFIMAN HE400se");
    EXPECT_EQ(hifiman[0].source, "oratory1990");
    EXPECT_EQ(hifiman[0].formFactor, "over-ear");
    EXPECT_TRUE(hifiman[0].rig.empty());

    const auto focal = cat.entriesForBrand("Focal");
    ASSERT_EQ(focal.size(), 1u);
    EXPECT_EQ(focal[0].source, "Rtings");
    EXPECT_EQ(focal[0].formFactor, "over-ear");
    EXPECT_EQ(focal[0].rig, "Bruel & Kjaer 5128");
    EXPECT_NE(focal[0].displayLabel().find("Bruel & Kjaer 5128"), std::string::npos);

    ASSERT_EQ(cat.targets().size(), 3u);
    bool sawHarman = false;
    bool sawCustom = false;
    bool sawExtra  = false;
    for (const auto& t : cat.targets()) {
        if (t.name == "Harman over-ear 2018") {
            sawHarman = true;
            EXPECT_TRUE(t.isRecommended);
        } else if (t.name == "Custom Flat") {
            sawCustom = true;
            EXPECT_FALSE(t.isRecommended);
        } else if (t.name == "PEQdB Diamond") {
            sawExtra = true;
            EXPECT_TRUE(t.isRecommended);
        }
    }
    EXPECT_TRUE(sawHarman && sawCustom && sawExtra);
}

TEST(AutoEqCatalog, FindAutoEqRootWalksAncestorsAndRespectsEnvOverride)
{
    TempDirGuard tmp("find_root");
    const fs::path repoAutoEq = tmp.root / "repo/data/autoeq";
    const fs::path exePath    = tmp.root / "repo/build/hearGOD.app/Contents/MacOS/hearGOD";
    const fs::path envDir     = tmp.root / "override_autoeq";

    fs::create_directories(repoAutoEq / "measurements");
    fs::create_directories(repoAutoEq / "targets");
    fs::create_directories(exePath.parent_path());
    fs::create_directories(envDir / "measurements");

    EXPECT_EQ(findAutoEqRoot(exePath, tmp.root, tmp.root, {}), repoAutoEq);
    EXPECT_EQ(findAutoEqRoot(exePath, tmp.root, tmp.root, envDir), envDir);

    const fs::path emptyResult = findAutoEqRoot(tmp.root / "missing/app", tmp.root / "missing", tmp.root / "missing", {});
    EXPECT_TRUE(emptyResult.empty());
}

TEST(AutoEqCatalog, FilterCatalogMatchesBrandModelSourceAndRigTokens)
{
    AutoEqCatalog cat;
    cat.addMeasurement({ "Moondrop", "Moondrop Chu", "oratory1990", "in-ear", "", "/a.csv" });
    cat.addMeasurement({ "Moondrop", "Moondrop Aria", "crinacle", "in-ear", "", "/b.csv" });
    cat.addMeasurement({ "Focal", "Focal Bathys", "Rtings", "over-ear", "Bruel & Kjaer 5128", "/c.csv" });
    cat.addMeasurement({ "Drop", "Drop + Sennheiser HD 6XX", "oratory1990", "over-ear", "", "/d.csv" });
    cat.addMeasurement({ "Sennheiser", "Sennheiser HD 600", "oratory1990", "over-ear", "", "/e.csv" });
    cat.finalize();

    // Empty query returns all 4 brands
    const auto all = filterAutoEqCatalog(cat, "");
    ASSERT_EQ(all.size(), 4u);

    // Multi-token brand + model query filters both brand and model list
    const auto chu = filterAutoEqCatalog(cat, "moondrop chu");
    ASSERT_EQ(chu.size(), 1u);
    EXPECT_EQ(chu[0].brand, "Moondrop");
    ASSERT_EQ(chu[0].models.size(), 1u);
    EXPECT_EQ(chu[0].models[0].model, "Moondrop Chu");

    // Token matching rig
    const auto rig = filterAutoEqCatalog(cat, "5128");
    ASSERT_EQ(rig.size(), 1u);
    EXPECT_EQ(rig[0].brand, "Focal");

    // Brand prefix match ranks exact/prefix brand before brand containing token later
    const auto senn = filterAutoEqCatalog(cat, "sennheiser");
    ASSERT_EQ(senn.size(), 2u);
    EXPECT_EQ(senn[0].brand, "Sennheiser");
    EXPECT_EQ(senn[1].brand, "Drop");

    // No match returns empty
    EXPECT_TRUE(filterAutoEqCatalog(cat, "nonexistent_xyz").empty());
}
