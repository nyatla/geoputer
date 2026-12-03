#pragma once

#include "DatasetPresentation.h"
#include "SettingsLayout.h"

namespace geoputer {

enum class DatasetInfoRowKind : uint8_t { Heading, Text, Field, Wordbook };

struct DatasetInfoRow {
    DatasetInfoRowKind kind;
    const char* label;
    bool nested = false;
    bool local_value = false;
};

class DatasetDetailLayout {
public:
    static constexpr int HeadingX = 4, FieldX = 20, TextX = 28, NestedFieldX = 36;

    DatasetDetailLayout(const DatasetView& view, bool japanese)
        : view_(view), japanese_(japanese),
          title_rows_(textRows(view.info.title)), description_rows_(textRows(view.info.description)) {}

    unsigned count() const {
        return overviewRows() + MapRows + IndexRows + 1 + 4 * wordbookCount();
    }
    unsigned lastFirstRow() const {
        constexpr auto visible = SettingsLayout::VisibleRows;
        const auto rows = count();
        return rows > visible ? rows - visible : 0;
    }

    DatasetInfoRow row(unsigned index, char* value, size_t size) const {
        const auto& data = view_.info;
        if (index < overviewRows()) return overview(index, value, size);
        index -= overviewRows();
        if (index < MapRows) return mapRow(index, value, size);
        index -= MapRows;
        if (index == 0) return heading(tr("索引", "Index"));
        if (index == 1) {
            std::snprintf(value, size, "%s", data.has_index ? tr("あり", "Present") : tr("なし", "Missing"));
            return {DatasetInfoRowKind::Field, tr("生成状態", "Status"), false, true};
        }
        if (index == 2) {
            if (data.has_index) std::snprintf(value, size, "%llu B", static_cast<unsigned long long>(data.index_bytes));
            else std::snprintf(value, size, "--");
            return field(tr("容量", "Size"));
        }
        index -= IndexRows;
        if (index == 0) return heading(tr("辞書", "Wordbooks"));
        --index;
        const auto wordbook = index / 4;
        const auto attribute = index % 4;
        if (attribute == 0) return {DatasetInfoRowKind::Wordbook, data.wordbook_types[wordbook]};
        const auto& book = data.books[wordbook];
        const char* label = attribute == 1 ? tr("登録件数", "Records") :
            attribute == 2 ? tr("階層数", "Depth") : tr("容量", "Size");
        if (!book.bytes) std::snprintf(value, size, "--");
        else if (attribute == 1) std::snprintf(value, size, "%lu", static_cast<unsigned long>(book.records));
        else if (attribute == 2) std::snprintf(value, size, "%lu", static_cast<unsigned long>(book.depth));
        else std::snprintf(value, size, "%lu B", static_cast<unsigned long>(book.bytes));
        return {DatasetInfoRowKind::Field, label, true};
    }

private:
    static constexpr unsigned MapRows = 10, IndexRows = 3;
    static constexpr unsigned TextColumns = (SettingsLayout::ValueRight - TextX) / 8;

    const char* tr(const char* japanese, const char* english) const { return japanese_ ? japanese : english; }
    unsigned overviewRows() const { return 4 + title_rows_ + description_rows_; }
    unsigned wordbookCount() const { return std::min<unsigned>(view_.info.language_count, config::MaxDatasetLanguages); }
    unsigned textRows(const char* text) const {
        char unused[1];
        return uiTextLines(text, japanese_, UINT32_MAX, unused, sizeof(unused), TextColumns);
    }
    static DatasetInfoRow heading(const char* label) { return {DatasetInfoRowKind::Heading, label}; }
    static DatasetInfoRow field(const char* label) { return {DatasetInfoRowKind::Field, label}; }

    DatasetInfoRow overview(unsigned index, char* value, size_t size) const {
        if (index == 0) return heading(tr("概要", "Overview"));
        if (index == 1) return field(tr("タイトル", "Title"));
        index -= 2;
        if (index < title_rows_) {
            uiTextLines(view_.info.title, japanese_, index, value, size, TextColumns);
            return {DatasetInfoRowKind::Text, nullptr};
        }
        index -= title_rows_;
        if (index == 0) {
            std::snprintf(value, size, "%s", view_.id.c_str());
            return field(tr("識別名", "ID"));
        }
        if (index == 1) return field(tr("説明", "Description"));
        uiTextLines(view_.info.description, japanese_, index - 2, value, size, TextColumns);
        return {DatasetInfoRowKind::Text, nullptr};
    }

    DatasetInfoRow mapRow(unsigned index, char* value, size_t size) const {
        const auto& d = view_.info;
        switch (index) {
            case 0: return heading(tr("地図", "Map"));
            case 1:
                std::snprintf(value, size, "1/%lu deg", static_cast<unsigned long>(d.unit_inv_x));
                return field(tr("経度解像度", "Lon resolution"));
            case 2:
                std::snprintf(value, size, "1/%lu deg", static_cast<unsigned long>(d.unit_inv_y));
                return field(tr("緯度解像度", "Lat resolution"));
            case 3: std::snprintf(value, size, "%.5f", d.west); return field(tr("西", "West"));
            case 4: std::snprintf(value, size, "%.5f", d.east); return field(tr("東", "East"));
            case 5: std::snprintf(value, size, "%.5f", d.south); return field(tr("南", "South"));
            case 6: std::snprintf(value, size, "%.5f", d.north); return field(tr("北", "North"));
            case 7:
                std::snprintf(value, size, "%llu / %zu", static_cast<unsigned long long>(d.chunks), config::MaxDatasetChunks);
                return field(tr("チャンク数", "Chunks"));
            case 8:
                std::snprintf(value, size, "%llu", static_cast<unsigned long long>(d.blocks));
                return field(tr("ブロック数", "Blocks"));
            default:
                std::snprintf(value, size, "%lu B", static_cast<unsigned long>(d.map_bytes));
                return field(tr("GLC容量", "GLC size"));
        }
    }

    const DatasetView& view_;
    bool japanese_;
    unsigned title_rows_, description_rows_;
};

} // namespace geoputer
