#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "hearGOD/autoeq_catalog.h"
#include <array>
#include <functional>
#include <vector>

namespace hearGOD {

// Two-column Brand -> Headphone selector popup with instant search for the AutoEq catalog.
class AutoEqPicker : public juce::Component {
public:
    using SelectCallback = std::function<void(const juce::File& file, const juce::String& brand)>;
    using BrowseCallback = std::function<void()>;

    AutoEqPicker(const AutoEqCatalog& catalog,
                 const juce::String& initialBrand,
                 SelectCallback onSelect,
                 BrowseCallback onBrowse);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    class LetterBar : public juce::Component {
    public:
        explicit LetterBar(std::function<void(char)> onPick);
        void setEnabledMask(const std::array<bool, 27>& mask);
        void paint(juce::Graphics& g) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
    private:
        static constexpr const char kBuckets[] = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        std::function<void(char)> onPick_;
        std::array<bool, 27> enabled_{};
        int hoverIdx_ = -1;
        int indexAtX(int x) const noexcept;
    };

    class BrandListModel : public juce::ListBoxModel {
    public:
        explicit BrandListModel(AutoEqPicker& owner) : owner_(owner) {}
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
        void selectedRowsChanged(int lastRowSelected) override;
        void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    private:
        AutoEqPicker& owner_;
    };

    class ModelListModel : public juce::ListBoxModel {
    public:
        explicit ModelListModel(AutoEqPicker& owner) : owner_(owner) {}
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
        void listBoxItemClicked(int row, const juce::MouseEvent&) override;
        void returnKeyPressed(int lastRowSelected) override;
    private:
        AutoEqPicker& owner_;
    };

    const AutoEqCatalog& catalog_;
    SelectCallback onSelect_;
    BrowseCallback onBrowse_;

    juce::Label      titleLabel_;
    juce::TextButton browseBtn_;
    juce::TextEditor searchBox_;
    juce::TextButton clearSearchBtn_;
    LetterBar        letterBar_;

    BrandListModel brandModel_;
    ModelListModel modelModel_;
    juce::ListBox  brandList_;
    juce::ListBox  modelList_;

    std::vector<AutoEqBrandFilterResult> filteredBrands_;
    int selectedBrandIdx_ = 0;

    void applyFilter(const juce::String& preferredBrand);
    void updateLetterButtons();
    void selectBrandRow(int row);
    void jumpToPrefix(char key);
    void activateModelRow(int row);
    void dismissParentCallOut();
};

} // namespace hearGOD
