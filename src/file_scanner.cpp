#include "file_scanner.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace mfa {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

}  // namespace

ScanResult FileScanner::scan(const std::string& root_dir) {
    if (root_dir.empty()) {
        throw std::runtime_error("Directory path cannot be empty.");
    }

    std::error_code ec;
    const fs::path root_path(root_dir);

    if (!fs::exists(root_path, ec)) {
        if (ec) {
            throw std::runtime_error("Failed to access path '" + root_dir + "': " + ec.message());
        }
        throw std::runtime_error("Directory does not exist: " + root_dir);
    }

    if (!fs::is_directory(root_path, ec)) {
        if (ec) {
            throw std::runtime_error("Failed to inspect path '" + root_dir + "': " + ec.message());
        }
        throw std::runtime_error("Path is not a directory: " + root_dir);
    }

    ScanResult result;
    fs::recursive_directory_iterator it(
        root_path,
        fs::directory_options::skip_permission_denied,
        ec);

    if (ec) {
        throw std::runtime_error("Unable to open directory '" + root_dir + "': " + ec.message());
    }

    const fs::recursive_directory_iterator end;
    while (it != end) {
        const fs::directory_entry& entry = *it;
        std::error_code entry_ec;

        const bool is_reg = entry.is_regular_file(entry_ec);
        if (entry_ec) {
            result.errors.push_back(AnalysisError{
                entry.path().generic_string(),
                "Cannot inspect entry: " + entry_ec.message()
            });
        } else if (is_reg) {
            std::error_code size_ec;
            const std::uint64_t fsize = entry.file_size(size_ec);
            if (size_ec) {
                result.errors.push_back(AnalysisError{
                    entry.path().generic_string(),
                    "Cannot read file size: " + size_ec.message()
                });
            } else {
                FileInfo info;
                info.path = entry.path().generic_string();
                info.filename = entry.path().filename().generic_string();
                info.extension = to_lower_ascii(entry.path().extension().generic_string());
                info.size_bytes = fsize;
                result.files.push_back(std::move(info));
            }
        }

        it.increment(ec);
        if (ec) {
            result.errors.push_back(AnalysisError{
                root_dir,
                "Directory traversal warning: " + ec.message()
            });
            ec.clear();
        }
    }

    std::sort(result.files.begin(), result.files.end(),
              [](const FileInfo& a, const FileInfo& b) { return a.path < b.path; });

    return result;
}

}  // namespace mfa
