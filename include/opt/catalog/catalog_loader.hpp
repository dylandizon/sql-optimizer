#pragma once

#include <filesystem>
#include <string>

#include "opt/catalog/catalog.hpp"

namespace opt {

class CatalogLoader {
public:
    // Parses a JSON string into a Catalog. Throws std::runtime_error on validation or schema error.
    static Catalog LoadFromJsonString(const std::string& json_str);

    // Parses a JSON file from disk into a Catalog.
    static Catalog LoadFromFile(const std::filesystem::path& file_path);
};

}  // namespace opt
