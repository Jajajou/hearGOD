#include "hearGOD/autoeq_catalog.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <system_error>

namespace hearGOD {

namespace fs = std::filesystem;

namespace {

std::string toLowerAscii(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

int uppercaseCount(std::string_view s)
{
    int count = 0;
    for (char ch : s) {
        if (std::isupper(static_cast<unsigned char>(ch))) ++count;
    }
    return count;
}

// Prefer canonical/uppercase brand spelling when merging case variants (e.g. "HIFIMAN" over "Hifiman").
std::string pickPreferredBrandName(std::string_view existing, std::string_view candidate)
{
    const int upEx = uppercaseCount(existing);
    const int upCa = uppercaseCount(candidate);
    if (upCa > upEx) return std::string(candidate);
    return std::string(existing);
}

int sourcePriority(std::string_view source)
{
    if (iequals(source, "oratory1990")) return 0;
    if (iequals(source, "crinacle"))    return 1;
    if (iequals(source, "Rtings"))      return 2;
    return 3;
}

bool isRecommendedTargetName(std::string_view name)
{
    static constexpr std::array<std::string_view, 8> kRecommended = {
        "Harman over-ear 2018",
        "Harman in-ear 2019",
        "Diffuse field ISO 11904-1",
        "JM-1 with Harman filters",
        "JM-1 with Harman treble filter",
        "oratory1990 in-ear",
        "oratory1990 optimum hifi over-ear",
        "LMG 5128 0.6",
    };
    for (auto r : kRecommended) {
        if (iequals(name, r)) return true;
    }
    return name.find("PEQdB") != std::string_view::npos;
}

bool hasMeasurementsDir(const fs::path& candidate)
{
    if (candidate.empty()) return false;
    std::error_code ec;
    return fs::is_directory(candidate / "measurements", ec);
}

} // namespace

std::string AutoEqMeasurementEntry::displayLabel() const
{
    std::string out = model + " · " + source;
    if (!formFactor.empty() || !rig.empty()) {
        out += " (";
        if (!formFactor.empty())
            out += formFactor;
        if (!rig.empty()) {
            if (!formFactor.empty()) out += " · ";
            out += rig;
        }
        out += ")";
    }
    return out;
}

std::string extractAutoEqBrand(std::string_view modelName)
{
    while (!modelName.empty() && std::isspace(static_cast<unsigned char>(modelName.front())))
        modelName.remove_prefix(1);
    if (modelName.empty()) return {};

    static constexpr std::array<std::string_view, 26> kMultiWordBrands = {
        "64 Audio",
        "7th Acoustics",
        "Astrotec",
        "Bang & Olufsen",
        "BGVP",
        "Bowers & Wilkins",
        "Brainwavz",
        "Campfire Audio",
        "Custom Art",
        "Dan Clark Audio",
        "Empire Ears",
        "Etymotic Research",
        "Final Audio",
        "Kiwi Ears",
        "Master & Dynamic",
        "Noble Audio",
        "Periodic Audio",
        "Rose Technics",
        "Sendy Audio",
        "Simgot Audio",
        "Symphonium Audio",
        "Tin HiFi",
        "Ultimate Ears",
        "Unique Melody",
        "Vision Ears",
        "ZMF Headphones",
    };

    for (auto brand : kMultiWordBrands) {
        if (modelName.size() >= brand.size() && iequals(modelName.substr(0, brand.size()), brand)) {
            if (modelName.size() == brand.size() ||
                std::isspace(static_cast<unsigned char>(modelName[brand.size()])))
                return std::string(brand);
        }
    }

    const size_t sp = modelName.find_first_of(" \t");
    if (sp == std::string_view::npos)
        return std::string(modelName);
    return std::string(modelName.substr(0, sp));
}

void AutoEqCatalog::addMeasurement(AutoEqMeasurementEntry entry)
{
    if (entry.brand.empty())
        entry.brand = extractAutoEqBrand(entry.model);
    if (entry.brand.empty())
        return;

    const std::string key = toLowerAscii(entry.brand);
    auto it = brandLookup_.find(key);
    if (it == brandLookup_.end()) {
        const size_t idx = brandBuckets_.size();
        brandLookup_.emplace(key, idx);
        brands_.push_back(entry.brand);
        brandBuckets_.emplace_back();
        brandBuckets_.back().push_back(std::move(entry));
    } else {
        const size_t idx = it->second;
        brands_[idx] = pickPreferredBrandName(brands_[idx], entry.brand);
        brandBuckets_[idx].push_back(std::move(entry));
    }
    ++totalMeasurements_;
}

void AutoEqCatalog::addTarget(AutoEqTargetEntry entry)
{
    targets_.push_back(std::move(entry));
}

void AutoEqCatalog::finalize()
{
    std::vector<size_t> order(brands_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;

    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return toLowerAscii(brands_[a]) < toLowerAscii(brands_[b]);
    });

    std::vector<std::string> sortedBrands;
    std::vector<std::vector<AutoEqMeasurementEntry>> sortedBuckets;
    sortedBrands.reserve(brands_.size());
    sortedBuckets.reserve(brandBuckets_.size());
    brandLookup_.clear();

    for (size_t newIdx = 0; newIdx < order.size(); ++newIdx) {
        const size_t oldIdx = order[newIdx];
        std::string canonical = std::move(brands_[oldIdx]);
        auto bucket = std::move(brandBuckets_[oldIdx]);

        for (auto& item : bucket)
            item.brand = canonical;

        std::sort(bucket.begin(), bucket.end(), [](const auto& x, const auto& y) {
            const std::string mx = toLowerAscii(x.model);
            const std::string my = toLowerAscii(y.model);
            if (mx != my) return mx < my;
            const int px = sourcePriority(x.source);
            const int py = sourcePriority(y.source);
            if (px != py) return px < py;
            return toLowerAscii(x.source) < toLowerAscii(y.source);
        });

        brandLookup_.emplace(toLowerAscii(canonical), newIdx);
        sortedBrands.push_back(std::move(canonical));
        sortedBuckets.push_back(std::move(bucket));
    }

    brands_ = std::move(sortedBrands);
    brandBuckets_ = std::move(sortedBuckets);

    std::sort(targets_.begin(), targets_.end(), [](const auto& a, const auto& b) {
        return toLowerAscii(a.name) < toLowerAscii(b.name);
    });
}

const std::vector<AutoEqMeasurementEntry>& AutoEqCatalog::entriesForBrand(std::string_view brand) const
{
    static const std::vector<AutoEqMeasurementEntry> kEmpty;
    const auto it = brandLookup_.find(toLowerAscii(brand));
    if (it == brandLookup_.end()) return kEmpty;
    return brandBuckets_[it->second];
}

AutoEqCatalog scanAutoEqDirectory(const fs::path& rootDir,
                                    const std::vector<fs::path>& extraTargetFiles)
{
    AutoEqCatalog catalog;
    std::error_code ec;

    const fs::path measDir = rootDir / "measurements";
    if (fs::is_directory(measDir, ec)) {
        for (fs::recursive_directory_iterator it(measDir, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec))
        {
            if (ec) continue;
            const fs::path p = it->path();
            const std::string fname = p.filename().string();
            if (!fname.empty() && fname.front() == '.') {
                if (it->is_directory(ec)) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec)) continue;
            if (!iequals(p.extension().string(), ".csv")) continue;

            const fs::path rel = fs::relative(p, measDir, ec);
            if (ec) continue;

            std::vector<std::string> parts;
            for (const auto& part : rel)
                parts.push_back(part.string());

            // Expected: <Source>/data/<FormFactor>/[<Rig>/]<Model>.csv
            if (parts.size() < 4) continue;

            AutoEqMeasurementEntry entry;
            entry.source     = parts[0];
            entry.formFactor = parts[2];
            if (parts.size() >= 5)
                entry.rig = parts[3];
            entry.model = p.stem().string();
            entry.brand = extractAutoEqBrand(entry.model);
            entry.path  = p.string();
            catalog.addMeasurement(std::move(entry));
        }
    }

    const fs::path targetsDir = rootDir / "targets";
    if (fs::is_directory(targetsDir, ec)) {
        for (fs::directory_iterator it(targetsDir, ec), end; it != end; it.increment(ec)) {
            if (ec || !it->is_regular_file(ec)) continue;
            const fs::path p = it->path();
            const std::string fname = p.filename().string();
            if (!fname.empty() && fname.front() == '.') continue;
            if (!iequals(p.extension().string(), ".csv")) continue;

            const std::string stem = p.stem().string();
            catalog.addTarget({ stem, p.string(), isRecommendedTargetName(stem) });
        }
    }

    for (const auto& extra : extraTargetFiles) {
        if (fs::is_regular_file(extra, ec)) {
            const std::string stem = extra.stem().string();
            catalog.addTarget({ stem, extra.string(), true });
        }
    }

    catalog.finalize();
    return catalog;
}

fs::path findAutoEqRoot(const fs::path& executablePath,
                        const fs::path& currentWorkingDir,
                        const fs::path& homeDir,
                        const fs::path& envOverride)
{
    if (hasMeasurementsDir(envOverride))
        return envOverride;

    auto checkAncestors = [](fs::path base, int maxLevels) -> fs::path {
        if (base.empty()) return {};
        std::error_code ec;
        if (fs::is_regular_file(base, ec))
            base = base.parent_path();
        for (int i = 0; i <= maxLevels && !base.empty(); ++i) {
            const fs::path cand = base / "data" / "autoeq";
            if (hasMeasurementsDir(cand))
                return cand;
            const fs::path parent = base.parent_path();
            if (parent == base) break;
            base = parent;
        }
        return {};
    };

    if (auto p = checkAncestors(executablePath, 6); !p.empty())
        return p;
    if (auto p = checkAncestors(currentWorkingDir, 4); !p.empty())
        return p;

    if (!homeDir.empty()) {
        const fs::path configLink = homeDir / ".config" / "hearGOD" / "autoeq";
        if (hasMeasurementsDir(configLink))
            return configLink;
    }

    return {};
}

std::vector<AutoEqBrandFilterResult> filterAutoEqCatalog(const AutoEqCatalog& catalog,
                                                         std::string_view query)
{
    std::vector<std::string> tokens;
    size_t pos = 0;
    while (pos < query.size()) {
        while (pos < query.size() && std::isspace(static_cast<unsigned char>(query[pos])))
            ++pos;
        if (pos >= query.size()) break;
        size_t end = pos;
        while (end < query.size() && !std::isspace(static_cast<unsigned char>(query[end])))
            ++end;
        tokens.push_back(toLowerAscii(query.substr(pos, end - pos)));
        pos = end;
    }

    std::vector<AutoEqBrandFilterResult> out;
    const auto& brands = catalog.brands();
    if (tokens.empty()) {
        out.reserve(brands.size());
        for (const auto& b : brands)
            out.push_back({ b, catalog.entriesForBrand(b) });
        return out;
    }

    for (const auto& brand : brands) {
        const auto& entries = catalog.entriesForBrand(brand);
        std::vector<AutoEqMeasurementEntry> matched;
        for (const auto& e : entries) {
            const std::string haystack = toLowerAscii(
                e.brand + " " + e.model + " " + e.source + " " + e.formFactor + " " + e.rig);
            bool allOk = true;
            for (const auto& tok : tokens) {
                if (haystack.find(tok) == std::string::npos) {
                    allOk = false;
                    break;
                }
            }
            if (allOk)
                matched.push_back(e);
        }
        if (!matched.empty())
            out.push_back({ brand, std::move(matched) });
    }

    // Rank brands whose name starts with the first query token above other matches.
    const std::string& firstTok = tokens.front();
    std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
        const std::string la = toLowerAscii(a.brand);
        const std::string lb = toLowerAscii(b.brand);
        const bool aPrefix = la.rfind(firstTok, 0) == 0;
        const bool bPrefix = lb.rfind(firstTok, 0) == 0;
        if (aPrefix != bPrefix) return aPrefix;
        return false;
    });

    return out;
}

} // namespace hearGOD
