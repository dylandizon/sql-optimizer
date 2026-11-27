#include "opt/catalog/catalog_loader.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace opt {

namespace {

DataType ParseDataType(std::string type_str) {
    std::transform(type_str.begin(), type_str.end(), type_str.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (type_str == "INT" || type_str == "INT64" || type_str == "INTEGER" || type_str == "BIGINT") {
        return DataType::kInt64;
    }
    if (type_str == "FLOAT" || type_str == "FLOAT64" || type_str == "DOUBLE" ||
        type_str == "DECIMAL") {
        return DataType::kFloat64;
    }
    if (type_str == "STRING" || type_str == "VARCHAR" || type_str == "TEXT") {
        return DataType::kString;
    }
    if (type_str == "BOOL" || type_str == "BOOLEAN") {
        return DataType::kBool;
    }
    throw std::runtime_error("Unsupported column data type in catalog: " + type_str);
}

}  // namespace

Catalog CatalogLoader::LoadFromJsonString(const std::string& json_str) {
    nlohmann::json root;
    try {
        root = nlohmann::json::parse(json_str);
    } catch (const nlohmann::json::parse_error& e) {
        throw std::runtime_error(std::string("Failed to parse catalog JSON: ") + e.what());
    }

    if (!root.is_object() || !root.contains("tables") || !root["tables"].is_array()) {
        throw std::runtime_error("Catalog JSON must contain a top-level 'tables' array");
    }

    Catalog catalog;

    for (const auto& table_json : root["tables"]) {
        if (!table_json.is_object()) {
            throw std::runtime_error("Each entry in 'tables' must be a JSON object");
        }
        if (!table_json.contains("name") || !table_json["name"].is_string()) {
            throw std::runtime_error("Table entry missing string field 'name'");
        }
        if (!table_json.contains("row_count") || !table_json["row_count"].is_number_unsigned()) {
            throw std::runtime_error("Table '" + table_json["name"].get<std::string>() +
                                     "' missing unsigned integer 'row_count'");
        }
        if (!table_json.contains("columns") || !table_json["columns"].is_array() ||
            table_json["columns"].empty()) {
            throw std::runtime_error("Table '" + table_json["name"].get<std::string>() +
                                     "' must have a non-empty 'columns' array");
        }

        std::string table_name = table_json["name"].get<std::string>();
        uint64_t row_count = table_json["row_count"].get<uint64_t>();
        TableId table_id = catalog.AddTable(table_name, row_count);

        for (const auto& col_json : table_json["columns"]) {
            if (!col_json.is_object() || !col_json.contains("name") ||
                !col_json["name"].is_string() || !col_json.contains("type") ||
                !col_json["type"].is_string()) {
                throw std::runtime_error("Column in table '" + table_name +
                                         "' missing 'name' or 'type'");
            }

            std::string col_name = col_json["name"].get<std::string>();
            DataType col_type = ParseDataType(col_json["type"].get<std::string>());

            ColumnStats stats{};
            stats.ndv = std::max<uint64_t>(1, row_count);
            if (col_json.contains("stats")) {
                const auto& stats_json = col_json["stats"];
                if (!stats_json.is_object()) {
                    throw std::runtime_error("Field 'stats' on column '" + col_name +
                                             "' must be an object");
                }
                if (stats_json.contains("ndv")) {
                    if (!stats_json["ndv"].is_number_unsigned()) {
                        throw std::runtime_error("Stats 'ndv' must be an unsigned integer");
                    }
                    stats.ndv = stats_json["ndv"].get<uint64_t>();
                }
                if (stats_json.contains("min")) {
                    if (!stats_json["min"].is_number()) {
                        throw std::runtime_error("Stats 'min' must be a number");
                    }
                    stats.min_value = stats_json["min"].get<double>();
                }
                if (stats_json.contains("max")) {
                    if (!stats_json["max"].is_number()) {
                        throw std::runtime_error("Stats 'max' must be a number");
                    }
                    stats.max_value = stats_json["max"].get<double>();
                }
                if (stats_json.contains("null_fraction")) {
                    if (!stats_json["null_fraction"].is_number()) {
                        throw std::runtime_error("Stats 'null_fraction' must be a number");
                    }
                    stats.null_fraction = stats_json["null_fraction"].get<double>();
                }
            }

            catalog.AddColumn(table_id, col_name, col_type, stats);
        }

        if (table_json.contains("indexes")) {
            if (!table_json["indexes"].is_array()) {
                throw std::runtime_error("Field 'indexes' in table '" + table_name +
                                         "' must be an array");
            }
            for (const auto& idx_json : table_json["indexes"]) {
                if (!idx_json.is_object() || !idx_json.contains("name") ||
                    !idx_json["name"].is_string() || !idx_json.contains("keys") ||
                    !idx_json["keys"].is_array()) {
                    throw std::runtime_error("Index in table '" + table_name +
                                             "' must contain 'name' and 'keys' array");
                }

                std::string idx_name = idx_json["name"].get<std::string>();
                bool is_unique = idx_json.value("unique", false);
                std::vector<SortKey> keys;

                for (const auto& key_entry : idx_json["keys"]) {
                    std::string key_col_name;
                    bool ascending = true;
                    if (key_entry.is_string()) {
                        key_col_name = key_entry.get<std::string>();
                    } else if (key_entry.is_object() && key_entry.contains("column") &&
                               key_entry["column"].is_string()) {
                        key_col_name = key_entry["column"].get<std::string>();
                        if (key_entry.contains("direction") && key_entry["direction"].is_string()) {
                            std::string dir = key_entry["direction"].get<std::string>();
                            std::transform(dir.begin(), dir.end(), dir.begin(),
                                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                            if (dir == "DESC" || dir == "DESCENDING") {
                                ascending = false;
                            } else if (dir == "ASC" || dir == "ASCENDING") {
                                ascending = true;
                            } else {
                                throw std::runtime_error("Invalid index key sort direction: " + dir);
                            }
                        }
                    } else {
                        throw std::runtime_error("Invalid index key specification in index '" +
                                                 idx_name + "'");
                    }

                    const ColumnDef* col_def = catalog.FindColumn(table_id, key_col_name);
                    if (!col_def) {
                        throw std::runtime_error("Index '" + idx_name +
                                                 "' references unknown column '" + key_col_name +
                                                 "' in table '" + table_name + "'");
                    }
                    keys.push_back(SortKey{col_def->id, ascending});
                }

                catalog.AddIndex(table_id, idx_name, std::move(keys), is_unique);
            }
        }
    }

    return catalog;
}

Catalog CatalogLoader::LoadFromFile(const std::filesystem::path& file_path) {
    std::ifstream in(file_path);
    if (!in.is_open()) {
        throw std::runtime_error("Cannot open catalog file: " + file_path.string());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return LoadFromJsonString(ss.str());
}

}  // namespace opt
