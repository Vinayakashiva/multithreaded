#pragma once

#include "result.hpp"

#include <string>
#include <vector>

namespace mfa {

/**
 * @brief Result returned by FileScanner::scan.
 */
struct ScanResult {
    std::vector<FileInfo> files;
    std::vector<AnalysisError> errors;
};

/**
 * @brief Recursively scans directories and collects regular file metadata.
 *
 * Safely handles missing directories (throws std::runtime_error) and individual
 * inaccessible entries (recorded in ScanResult::errors without aborting the scan).
 */
class FileScanner {
public:
    /**
     * @brief Recursively scan root_dir and return metadata for all regular files.
     * @throws std::runtime_error if root_dir does not exist or is not a directory.
     */
    static ScanResult scan(const std::string& root_dir);
};

}  // namespace mfa
