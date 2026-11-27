#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

#include "opt/catalog/catalog.hpp"
#include "opt/catalog/catalog_loader.hpp"

namespace opt {
namespace {

TEST(CatalogLoader, ValidAndInvalidJson) {
    const std::string valid_json = R"({
        "tables": [
            {
                "name": "users",
                "row_count": 10000,
                "columns": [
                    {
                        "name": "id",
                        "type": "INT64",
                        "stats": { "ndv": 10000, "min": 1, "max": 10000, "null_fraction": 0.0 }
                    },
                    {
                        "name": "age",
                        "type": "INT64",
                        "stats": { "ndv": 80, "min": 18, "max": 98, "null_fraction": 0.05 }
                    },
                    {
                        "name": "country",
                        "type": "VARCHAR",
                        "stats": { "ndv": 50, "null_fraction": 0.01 }
                    }
                ],
                "indexes": [
                    {
                        "name": "idx_users_pk",
                        "unique": true,
                        "keys": ["id"]
                    },
                    {
                        "name": "idx_users_age_desc",
                        "unique": false,
                        "keys": [
                            { "column": "age", "direction": "DESC" },
                            { "column": "id", "direction": "ASC" }
                        ]
                    }
                ]
            },
            {
                "name": "orders",
                "row_count": 250000,
                "columns": [
                    { "name": "order_id", "type": "INT64" },
                    { "name": "user_id", "type": "INT64" },
                    { "name": "amount", "type": "FLOAT64" }
                ]
            }
        ]
    })";

    Catalog catalog = CatalogLoader::LoadFromJsonString(valid_json);
    EXPECT_EQ(catalog.GetAllTables().size(), 2u);
    EXPECT_EQ(catalog.GetAllColumns().size(), 6u);
    EXPECT_EQ(catalog.GetAllIndexes().size(), 2u);

    const TableDef* users = catalog.FindTable("users");
    ASSERT_NE(users, nullptr);
    EXPECT_EQ(users->row_count, 10000u);
    EXPECT_EQ(users->column_ids.size(), 3u);
    EXPECT_EQ(users->index_ids.size(), 2u);

    const ColumnDef* age_col = catalog.FindColumnByQualifiedName("users.age");
    ASSERT_NE(age_col, nullptr);
    EXPECT_EQ(age_col->type, DataType::kInt64);
    EXPECT_EQ(age_col->stats.ndv, 80u);
    EXPECT_DOUBLE_EQ(age_col->stats.min_value, 18.0);
    EXPECT_DOUBLE_EQ(age_col->stats.max_value, 98.0);
    EXPECT_DOUBLE_EQ(age_col->stats.null_fraction, 0.05);

    const IndexDef* idx_age = catalog.FindIndex("idx_users_age_desc");
    ASSERT_NE(idx_age, nullptr);
    EXPECT_FALSE(idx_age->is_unique);
    ASSERT_EQ(idx_age->key_columns.size(), 2u);
    EXPECT_EQ(idx_age->key_columns[0].column_id, age_col->id);
    EXPECT_FALSE(idx_age->key_columns[0].ascending);
    EXPECT_TRUE(idx_age->key_columns[1].ascending);

    // Invalid JSON cases
    // 1. Malformed syntax
    EXPECT_THROW(CatalogLoader::LoadFromJsonString("{ bad json "), std::runtime_error);

    // 2. Index referencing non-existent column
    const std::string bad_index_json = R"({
        "tables": [{
            "name": "t1",
            "row_count": 100,
            "columns": [{ "name": "c1", "type": "INT64" }],
            "indexes": [{ "name": "idx_bad", "keys": ["non_existent_col"] }]
        }]
    })";
    EXPECT_THROW(CatalogLoader::LoadFromJsonString(bad_index_json), std::runtime_error);

    // 3. Invalid null_fraction > 1.0
    const std::string bad_stats_json = R"({
        "tables": [{
            "name": "t1",
            "row_count": 100,
            "columns": [{
                "name": "c1",
                "type": "INT64",
                "stats": { "null_fraction": 1.5 }
            }]
        }]
    })";
    EXPECT_THROW(CatalogLoader::LoadFromJsonString(bad_stats_json), std::invalid_argument);
}

}  // namespace
}  // namespace opt
