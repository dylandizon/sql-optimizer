#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opt/common/types.hpp"

namespace opt {

struct ColumnStats {
    uint64_t ndv{1};          // Number of distinct values
    double min_value{0.0};    // Numeric min
    double max_value{0.0};    // Numeric max
    double null_fraction{0.0};
};

struct ColumnDef {
    ColumnId id;
    TableId table_id;
    std::string name;
    DataType type{DataType::kInt64};
    ColumnStats stats{};
};

struct SortKey {
    ColumnId column_id;
    bool ascending{true};

    constexpr auto operator<=>(const SortKey&) const noexcept = default;
};

struct IndexDef {
    IndexId id;
    TableId table_id;
    std::string name;
    std::vector<SortKey> key_columns;
    bool is_unique{false};
};

struct TableDef {
    TableId id;
    std::string name;
    uint64_t row_count{0};
    std::vector<ColumnId> column_ids;
    std::vector<IndexId> index_ids;
};

class Catalog {
public:
    Catalog() = default;

    TableId AddTable(std::string name, uint64_t row_count);
    ColumnId AddColumn(TableId table_id, std::string name, DataType type, ColumnStats stats = {});
    IndexId AddIndex(TableId table_id, std::string name, std::vector<SortKey> key_columns,
                     bool is_unique = false);

    const TableDef& GetTable(TableId id) const;
    const TableDef* FindTable(const std::string& name) const;

    const ColumnDef& GetColumn(ColumnId id) const;
    const ColumnDef* FindColumn(TableId table_id, const std::string& col_name) const;
    const ColumnDef* FindColumnByQualifiedName(const std::string& table_Dot_col) const;

    const IndexDef& GetIndex(IndexId id) const;
    const IndexDef* FindIndex(const std::string& name) const;

    const std::vector<TableDef>& GetAllTables() const noexcept { return tables_; }
    const std::vector<ColumnDef>& GetAllColumns() const noexcept { return columns_; }
    const std::vector<IndexDef>& GetAllIndexes() const noexcept { return indexes_; }

    std::string GetQualifiedColumnName(ColumnId id) const;

private:
    std::vector<TableDef> tables_;
    std::vector<ColumnDef> columns_;
    std::vector<IndexDef> indexes_;

    std::map<std::string, TableId> table_name_to_id_;
    std::map<std::pair<TableId, std::string>, ColumnId> col_name_to_id_;
    std::map<std::string, IndexId> index_name_to_id_;
};

}  // namespace opt
