#include "AutoEqPicker.h"
#include <algorithm>
#include <cctype>

namespace hearGOD {

static constexpr uint32_t kPickerBg      = 0xFF13151B;
static constexpr uint32_t kPickerCard    = 0xFF1A1D26;
static constexpr uint32_t kPickerBorder  = 0xFF272B38;
static constexpr uint32_t kPickerAccent  = 0xFF6D4AFF;
static constexpr uint32_t kPickerCyan    = 0xFF22D3EE;
static constexpr uint32_t kPickerText    = 0xFFF1F5F9;
static constexpr uint32_t kPickerMuted   = 0xFF8A94A6;

namespace {

char brandBucketChar(const std::string& brand)
{
    if (brand.empty()) return '#';
    const unsigned char c = static_cast<unsigned char>(brand.front());
    if (std::isdigit(c)) return '#';
    if (std::isalpha(c)) return static_cast<char>(std::toupper(c));
    return '#';
}

juce::String utf8(const char* s)
{
    return juce::String::fromUTF8(s);
}

} // namespace

// ---- LetterBar -------------------------------------------------------------

AutoEqPicker::LetterBar::LetterBar(std::function<void(char)> onPick)
    : onPick_(std::move(onPick))
{
    enabled_.fill(true);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void AutoEqPicker::LetterBar::setEnabledMask(const std::array<bool, 27>& mask)
{
    enabled_ = mask;
    repaint();
}

int AutoEqPicker::LetterBar::indexAtX(int x) const noexcept
{
    const int w = getWidth();
    if (w <= 0 || x < 0 || x >= w) return -1;
    const int idx = (x * 27) / w;
    return std::clamp(idx, 0, 26);
}

void AutoEqPicker::LetterBar::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0) return;

    const float cellW = static_cast<float>(w) / 27.0f;
    g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.0f).withStyle("Bold")));

    for (int i = 0; i < 27; ++i) {
        const juce::Rectangle<float> cell(i * cellW, 0.0f, cellW, static_cast<float>(h));
        const bool en = enabled_[static_cast<size_t>(i)];
        if (en && i == hoverIdx_) {
            g.setColour(juce::Colour(kPickerAccent).withAlpha(0.28f));
            g.fillRoundedRectangle(cell.reduced(1.0f), 4.0f);
        }
        g.setColour(juce::Colour(en ? kPickerText : 0xFF3E4556));
        g.drawText(juce::String::charToString(kBuckets[i]),
                   cell.toNearestInt(), juce::Justification::centred, false);
    }
}

void AutoEqPicker::LetterBar::mouseMove(const juce::MouseEvent& e)
{
    const int idx = indexAtX(e.x);
    if (idx != hoverIdx_) {
        hoverIdx_ = idx;
        repaint();
    }
}

void AutoEqPicker::LetterBar::mouseExit(const juce::MouseEvent&)
{
    if (hoverIdx_ != -1) {
        hoverIdx_ = -1;
        repaint();
    }
}

void AutoEqPicker::LetterBar::mouseUp(const juce::MouseEvent& e)
{
    if (!e.mouseWasClicked()) return;
    const int idx = indexAtX(e.x);
    if (idx >= 0 && enabled_[static_cast<size_t>(idx)] && onPick_)
        onPick_(kBuckets[idx]);
}

// ---- AutoEqPicker ----------------------------------------------------------

AutoEqPicker::AutoEqPicker(const AutoEqCatalog& catalog,
                           const juce::String& initialBrand,
                           SelectCallback onSelect,
                           BrowseCallback onBrowse)
    : catalog_(catalog)
    , onSelect_(std::move(onSelect))
    , onBrowse_(std::move(onBrowse))
    , letterBar_([this](char ch) { jumpToPrefix(ch); })
    , brandModel_(*this)
    , modelModel_(*this)
{
    setSize(620, 420);

    titleLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(12.5f).withStyle("Bold")));
    titleLabel_.setColour(juce::Label::textColourId, juce::Colour(kPickerText));
    addAndMakeVisible(titleLabel_);

    browseBtn_.setButtonText("Browse File...");
    browseBtn_.setColour(juce::TextButton::buttonColourId,  juce::Colour(0xFF222633));
    browseBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(kPickerText));
    browseBtn_.onClick = [this] {
        auto cb = onBrowse_;
        dismissParentCallOut();
        if (cb) cb();
    };
    addAndMakeVisible(browseBtn_);

    searchBox_.setTextToShowWhenEmpty("Search brand or model (e.g. moondrop chu, he400se, 5128)...",
                                      juce::Colour(kPickerMuted));
    searchBox_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(kPickerCard));
    searchBox_.setColour(juce::TextEditor::textColourId,       juce::Colour(kPickerText));
    searchBox_.setColour(juce::TextEditor::outlineColourId,    juce::Colour(kPickerBorder));
    searchBox_.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colour(kPickerCyan));
    searchBox_.setFont(juce::Font(juce::FontOptions{}.withHeight(12.5f)));
    searchBox_.setJustification(juce::Justification::centredLeft);
    searchBox_.onTextChange = [this] {
        const bool hasText = searchBox_.getText().isNotEmpty();
        clearSearchBtn_.setVisible(hasText);
        resized();
        applyFilter({});
    };
    searchBox_.onReturnKey = [this] {
        if (selectedBrandIdx_ >= 0
            && selectedBrandIdx_ < static_cast<int>(filteredBrands_.size())
            && !filteredBrands_[static_cast<size_t>(selectedBrandIdx_)].models.empty())
        {
            const int modelRow = std::max(0, modelList_.getSelectedRow());
            activateModelRow(modelRow);
        }
    };
    searchBox_.onEscapeKey = [this] {
        if (searchBox_.getText().isNotEmpty()) {
            searchBox_.clear();
        } else {
            dismissParentCallOut();
        }
    };
    addAndMakeVisible(searchBox_);

    clearSearchBtn_.setButtonText("x");
    clearSearchBtn_.setTooltip("Clear search");
    clearSearchBtn_.setColour(juce::TextButton::buttonColourId,  juce::Colour(0xFF222633));
    clearSearchBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(kPickerText));
    clearSearchBtn_.onClick = [this] {
        searchBox_.clear();
        searchBox_.grabKeyboardFocus();
    };
    addChildComponent(clearSearchBtn_);

    addAndMakeVisible(letterBar_);

    brandList_.setModel(&brandModel_);
    brandList_.setRowHeight(24);
    brandList_.setColour(juce::ListBox::backgroundColourId, juce::Colour(kPickerCard));
    brandList_.setColour(juce::ListBox::outlineColourId,    juce::Colour(kPickerBorder));
    brandList_.setOutlineThickness(1);
    addAndMakeVisible(brandList_);

    modelList_.setModel(&modelModel_);
    modelList_.setRowHeight(28);
    modelList_.setColour(juce::ListBox::backgroundColourId, juce::Colour(kPickerCard));
    modelList_.setColour(juce::ListBox::outlineColourId,    juce::Colour(kPickerBorder));
    modelList_.setOutlineThickness(1);
    addAndMakeVisible(modelList_);

    applyFilter(initialBrand);

    juce::Component::SafePointer<AutoEqPicker> safeThis(this);
    juce::MessageManager::callAsync([safeThis] {
        if (safeThis && safeThis->searchBox_.isShowing())
            safeThis->searchBox_.grabKeyboardFocus();
    });
}

void AutoEqPicker::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(kPickerBg));
}

void AutoEqPicker::resized()
{
    auto area = getLocalBounds().reduced(10);

    auto header = area.removeFromTop(26);
    browseBtn_.setBounds(header.removeFromRight(98));
    header.removeFromRight(8);
    titleLabel_.setBounds(header);

    area.removeFromTop(6);
    auto searchRow = area.removeFromTop(26);
    if (clearSearchBtn_.isVisible()) {
        clearSearchBtn_.setBounds(searchRow.removeFromRight(26));
        searchRow.removeFromRight(4);
    }
    searchBox_.setBounds(searchRow);

    area.removeFromTop(5);
    letterBar_.setBounds(area.removeFromTop(20));

    area.removeFromTop(5);
    auto brandCol = area.removeFromLeft(196);
    area.removeFromLeft(8);
    brandList_.setBounds(brandCol);
    modelList_.setBounds(area);
}

void AutoEqPicker::applyFilter(const juce::String& preferredBrand)
{
    const juce::String query = searchBox_.getText().trim();
    filteredBrands_ = filterAutoEqCatalog(catalog_, query.toStdString());

    size_t totalMatchedModels = 0;
    for (const auto& b : filteredBrands_)
        totalMatchedModels += b.models.size();

    if (query.isEmpty()) {
        titleLabel_.setText(utf8("Raw FR \xC2\xB7 Brand -> Headphone (")
                            + juce::String(static_cast<int>(filteredBrands_.size()))
                            + " brands)",
                            juce::dontSendNotification);
    } else {
        titleLabel_.setText(utf8("Raw FR \xC2\xB7 ")
                            + juce::String(static_cast<int>(filteredBrands_.size())) + " brand(s), "
                            + juce::String(static_cast<int>(totalMatchedModels)) + " match(es)",
                            juce::dontSendNotification);
    }

    updateLetterButtons();
    brandList_.updateContent();

    if (filteredBrands_.empty()) {
        selectedBrandIdx_ = -1;
        modelList_.updateContent();
        brandList_.repaint();
        modelList_.repaint();
        return;
    }

    int targetRow = 0;
    if (preferredBrand.isNotEmpty()) {
        for (int i = 0; i < static_cast<int>(filteredBrands_.size()); ++i) {
            if (juce::String::fromUTF8(filteredBrands_[static_cast<size_t>(i)].brand.c_str())
                    .equalsIgnoreCase(preferredBrand)) {
                targetRow = i;
                break;
            }
        }
    }

    brandList_.selectRow(targetRow, false, true);
    brandList_.scrollToEnsureRowIsOnscreen(targetRow);
    selectBrandRow(targetRow);
}

void AutoEqPicker::updateLetterButtons()
{
    static constexpr const char kBuckets[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::array<bool, 27> mask{};
    for (int i = 0; i < 27; ++i) {
        const char ch = kBuckets[i];
        for (const auto& b : filteredBrands_) {
            if (brandBucketChar(b.brand) == ch) {
                mask[static_cast<size_t>(i)] = true;
                break;
            }
        }
    }
    letterBar_.setEnabledMask(mask);
}

void AutoEqPicker::selectBrandRow(int row)
{
    if (row < 0 || row >= static_cast<int>(filteredBrands_.size())) {
        selectedBrandIdx_ = -1;
        modelList_.updateContent();
        modelList_.repaint();
        return;
    }
    selectedBrandIdx_ = row;
    modelList_.updateContent();
    if (!filteredBrands_[static_cast<size_t>(row)].models.empty()) {
        modelList_.selectRow(0, false, true);
        modelList_.scrollToEnsureRowIsOnscreen(0);
    }
    modelList_.repaint();
}

void AutoEqPicker::jumpToPrefix(char key)
{
    for (int i = 0; i < static_cast<int>(filteredBrands_.size()); ++i) {
        if (brandBucketChar(filteredBrands_[static_cast<size_t>(i)].brand) == key) {
            brandList_.selectRow(i, false, true);
            brandList_.scrollToEnsureRowIsOnscreen(i);
            selectBrandRow(i);
            break;
        }
    }
}

void AutoEqPicker::activateModelRow(int row)
{
    if (selectedBrandIdx_ < 0 || selectedBrandIdx_ >= static_cast<int>(filteredBrands_.size()))
        return;
    const auto& models = filteredBrands_[static_cast<size_t>(selectedBrandIdx_)].models;
    if (row < 0 || row >= static_cast<int>(models.size()))
        return;
    const auto& entry = models[static_cast<size_t>(row)];
    const juce::File file(juce::String::fromUTF8(entry.path.c_str()));
    const juce::String brand = juce::String::fromUTF8(entry.brand.c_str());
    auto cb = onSelect_;
    dismissParentCallOut();
    if (cb && file.existsAsFile())
        cb(file, brand);
}

void AutoEqPicker::dismissParentCallOut()
{
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

int AutoEqPicker::BrandListModel::getNumRows()
{
    return static_cast<int>(owner_.filteredBrands_.size());
}

void AutoEqPicker::BrandListModel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= static_cast<int>(owner_.filteredBrands_.size())) return;

    if (selected) {
        g.setColour(juce::Colour(kPickerAccent).withAlpha(0.32f));
        g.fillRect(0, 0, w, h);
        g.setColour(juce::Colour(kPickerAccent));
        g.fillRect(0, 0, 3, h);
    }

    const auto& bucket = owner_.filteredBrands_[static_cast<size_t>(row)];
    const int count = static_cast<int>(bucket.models.size());

    g.setFont(juce::Font(juce::FontOptions{}.withHeight(12.5f).withStyle(selected ? "Bold" : "Regular")));
    g.setColour(juce::Colour(selected ? kPickerText : 0xFFD4DCE8));
    g.drawText(juce::String::fromUTF8(bucket.brand.c_str()),
               10, 0, w - 48, h, juce::Justification::centredLeft, true);

    g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.0f)));
    g.setColour(juce::Colour(kPickerMuted));
    g.drawText(juce::String(count), w - 42, 0, 34, h, juce::Justification::centredRight, false);
}

void AutoEqPicker::BrandListModel::selectedRowsChanged(int lastRowSelected)
{
    owner_.selectBrandRow(lastRowSelected);
}

void AutoEqPicker::BrandListModel::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    owner_.selectBrandRow(row);
}

int AutoEqPicker::ModelListModel::getNumRows()
{
    if (owner_.selectedBrandIdx_ < 0
        || owner_.selectedBrandIdx_ >= static_cast<int>(owner_.filteredBrands_.size()))
        return 0;
    return static_cast<int>(
        owner_.filteredBrands_[static_cast<size_t>(owner_.selectedBrandIdx_)].models.size());
}

void AutoEqPicker::ModelListModel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (owner_.selectedBrandIdx_ < 0
        || owner_.selectedBrandIdx_ >= static_cast<int>(owner_.filteredBrands_.size()))
        return;
    const auto& models = owner_.filteredBrands_[static_cast<size_t>(owner_.selectedBrandIdx_)].models;
    if (row < 0 || row >= static_cast<int>(models.size())) return;
    const auto& item = models[static_cast<size_t>(row)];

    if (selected) {
        g.setColour(juce::Colour(kPickerCyan).withAlpha(0.18f));
        g.fillRect(0, 0, w, h);
    } else if ((row % 2) == 1) {
        g.setColour(juce::Colour(0x08FFFFFF));
        g.fillRect(0, 0, w, h);
    }

    const juce::String sep = utf8(" \xC2\xB7 ");
    juce::String meta = juce::String::fromUTF8(item.source.c_str());
    if (!item.formFactor.empty())
        meta += sep + juce::String::fromUTF8(item.formFactor.c_str());
    if (!item.rig.empty())
        meta += sep + juce::String::fromUTF8(item.rig.c_str());

    const int metaW = std::min(190, w / 2);
    g.setFont(juce::Font(juce::FontOptions{}.withHeight(12.5f)));
    g.setColour(juce::Colour(kPickerText));
    g.drawText(juce::String::fromUTF8(item.model.c_str()),
               10, 0, w - metaW - 18, h, juce::Justification::centredLeft, true);

    g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.0f)));
    g.setColour(juce::Colour(kPickerMuted));
    g.drawText(meta, w - metaW - 8, 0, metaW, h, juce::Justification::centredRight, true);
}

void AutoEqPicker::ModelListModel::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    owner_.activateModelRow(row);
}

void AutoEqPicker::ModelListModel::returnKeyPressed(int lastRowSelected)
{
    owner_.activateModelRow(lastRowSelected);
}

} // namespace hearGOD
