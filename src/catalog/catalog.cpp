#include "opt/catalog/catalog.hpp"

#include <stdexcept>

namespace opt {

TableId Catalog::AddTable(std::string name, uint64_t row_count) {
    if (name.empty()) {
        throw std::invalid_argument("Table name cannot be empty");
    }
    if (table_name_to_id_.contains(name)) {
        throw std::invalid_argument("Duplicate table name: " + name);
    }
    TableId id{static_cast<uint32_t>(tables_.size())};
    table_name_to_id_.emplace(name, id);
    tables_.push_back(TableDef{
        .id = id,
        .name = std::move(name),
        .row_count = row_count,
        .column_ids = {},
        .index_ids = {},
    });
    return id;
}

ColumnId Catalog::AddColumn(TableId table_id, std::string name, DataType type, ColumnStats stats) {
    if (!table_id.IsValid() || table_id.value >= tables_.size()) {
        throw std::out_of_range("Invalid TableId in AddColumn");
    }
    if (name.empty()) {
        throw std::invalid_argument("Column name cannot be empty");
    }
    auto key = std::make_pair(table_id, name);
    if (col_name_to_id_.contains(key)) {
        throw std::invalid_argument("Duplicate column name '" + name + "' in table '" +
                                    tables_[table_id.value].name + "'");
    }
    if (stats.null_fraction < 0.0 || stats.null_fraction > 1.0) {
        throw std::invalid_argument("Column null_fraction must be in [0.0, 1.0]");
    }
    if (stats.min_value > stats.max_value) {
        throw std::invalid_argument("Column min_value cannot exceed max_value");
    }
    ColumnId id{static_cast<uint32_t>(columns_.size())};
    col_name_to_id_.emplace(std::move(key), id);
    columns_.push_back(ColumnDef{
        .id = id,
        .table_id = table_id,
        .name = std::move(name),
        .type = type,
        .stats = stats,
    });
    tables_[table_id.value].column_ids.push_back(id);
    return id;
}

IndexId Catalog::AddIndex(TableId table_id, std::string name, std::vector<SortKey> key_columns,
                          bool is_unique) {
    if (!table_id.IsValid() || table_id.value >= tables_.size()) {
        throw std::out_of_range("Invalid TableId in AddIndex");
    }
    if (name.empty()) {
        throw std::invalid_argument("Index name cannot be empty");
    }
    if (key_columns.empty()) {
        throw std::invalid_argument("Index '" + name + "' must have at least one key column");
    }
    if (index_name_to_id_.contains(name)) {
        throw std::invalid_argument("Duplicate index name: " + name);
    }
    for (const auto& sk : key_columns) {
        if (!sk.column_id.IsValid() || sk.column_id.value >= columns_.size()) {
            throw std::out_of_range("Invalid ColumnId in index key");
        }
        if (columns_[sk.column_id.value].table_id != table_id) {
            throw std::invalid_argument("Index key column does not belong to target table");
        }
    }

    IndexId id{static_cast<uint32_t>(indexes_.size())};
    index_name_to_id_.emplace(name, id);
    indexes_.push_back(IndexDef{
        .id = id,
        .table_id = table_id,
        .name = std::move(name),
        .key_columns = std::move(key_columns),
        .is_unique = is_unique,
    });
    tables_[table_id.value].index_ids.push_back(id);
    return id;
}

const TableDef& Catalog::GetTable(TableId id) const {
    if (!id.IsValid() || id.value >= tables_.size()) {
        throw std::out_of_range("Invalid TableId");
    }
    return tables_[id.value];
}

const TableDef* Catalog::FindTable(const std::string& name) const {
    auto it = table_name_to_id_.find(name);
    if (it == table_name_to_id_.end()) {
        return nullptr;
    }
    return &tables_[it->second.value];
}

const ColumnDef& Catalog::GetColumn(ColumnId id) const {
    if (!id.IsValid() || id.value >= columns_.size()) {
        throw std::out_of_range("Invalid ColumnId");
    }
    return columns_[id.value];
}

const ColumnDef* Catalog::FindColumn(TableId table_id, const std::string& col_name) const {
    auto it = col_name_to_id_.find(std::make_pair(table_id, col_name));
    if (it == col_name_to_id_.end()) {
        return nullptr;
    }
    return &columns_[it->second.value];
}

const ColumnDef* Catalog::FindColumnByQualifiedName(const std::string& table_dot_col) const {
    auto dot_pos = table_dot_col.find('.');
    if (dot_pos == std::string::npos) {
        return nullptr;
    }
    std::string table_name = table_dot_col.substr(0, dot_pos);
    std::string col_name = table_dot_col.substr(dot_pos + 1);
    const TableDef* table = FindTable(table_name);
    if (!table) {
        return nullptr;
    }
    return FindColumn(table->id, col_name);
}

const IndexDef& Catalog::GetIndex(IndexId id) const {
    if (!id.IsValid() || id.value >= indexes_.size()) {
        throw std::out_of_range("Invalid IndexId");
    }
    return indexes_[id.value];
}

const IndexDef* Catalog::FindIndex(const std::string& name) const {
    auto it = index_name_to_id_.find(name);
    if (it == index_name_to_id_.end()) {
        return nullptr;
    }
    return &indexes_[it->second.value];
}

std::string Catalog::GetQualifiedColumnName(ColumnId id) const {
    const auto& col = GetColumn(id);
    const auto& tbl = GetTable(col.table_id);
    return tbl.name + "." + col.name;
}

}  // namespace opt
