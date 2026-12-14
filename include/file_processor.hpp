#pragma once

#include "result.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace mfa {

/**
 * @brief Options controlling text analysis and pattern search.
 */
struct AnalysisOptions {
    std::string search_pattern;
    bool case_sensitive = true;
};

/**
 * @brief Analyzes individual files (text vs binary classification, word/line/char
 *        counts, and streaming literal pattern search).
 *
 * Text-file selection rules:
 *  - Files with known binary extensions (.exe, .dll, .png, .zip, etc.) are
 *    immediately classified as binary without full scanning.
 *  - Files with known text extensions (.txt, .cpp, .py, .md, .log, etc.) or
 *    unknown/empty extensions are probed by reading the first 8 KiB. If any NUL
 *    byte ('\\0') or >30% non-printable control characters are found, the file is
 *    treated as binary; otherwise it is treated as text.
 *
 * Word/line/character counting rules:
 *  - Words: contiguous sequences of non-whitespace bytes (std::isspace == 0).
 *  - Lines: number of '\\n' bytes; if a non-empty text file does not end with
 *    '\\n', the final unterminated line is counted (+1). Empty files have 0 lines.
 *  - Characters: total byte count of the text file.
 *  - Pattern search: non-overlapping literal substring occurrences.
 */
class FileProcessor {
public:
    static constexpr std::size_t kDefaultBufferSize = 256 * 1024;

    /**
     * @brief Check if an extension (lowercase, with leading dot) is known binary.
     */
    static bool is_known_binary_extension(const std::string& ext_lower);

    /**
     * @brief Check if an extension (lowercase, with leading dot) is known text.
     */
    static bool is_known_text_extension(const std::string& ext_lower);

    /**
     * @brief Inspect a sample buffer to determine whether content looks like text.
     */
    static bool is_text_buffer(const char* data, std::size_t length) noexcept;

    /**
     * @brief Analyze an in-memory text buffer (useful for unit tests and direct calls).
     */
    static FileAnalysis analyze_text_buffer(
        const char* data,
        std::size_t length,
        const AnalysisOptions& options);

    /**
     * @brief Analyze a file on disk using an internal read buffer.
     */
    static FileAnalysis analyze_file(
        const FileInfo& file_info,
        const AnalysisOptions& options);

    /**
     * @brief Analyze a file on disk reusing a caller-supplied read buffer.
     *        Avoids repeated heap allocations across files on a worker thread.
     */
    static FileAnalysis analyze_file(
        const FileInfo& file_info,
        const AnalysisOptions& options,
        std::vector<char>& reusable_buffer);
};

}  // namespace mfa
