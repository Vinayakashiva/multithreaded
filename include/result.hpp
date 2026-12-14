#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mfa {

/**
 * @brief Metadata collected for a single regular file during directory scanning.
 */
struct FileInfo {
    std::string path;
    std::string filename;
    std::string extension;
    std::uint64_t size_bytes = 0;
};

/**
 * @brief Per-file analysis metrics produced by FileProcessor.
 */
struct FileAnalysis {
    bool is_text = false;
    bool ok = true;
    std::string error_message;
    std::uint64_t size_bytes = 0;
    std::uint64_t words = 0;
    std::uint64_t lines = 0;
    std::uint64_t chars = 0;
    std::uint64_t pattern_occurrences = 0;
};

/**
 * @brief Error record for a file or directory entry that could not be processed.
 */
struct AnalysisError {
    std::string path;
    std::string message;
};

/**
 * @brief High-resolution timing breakdown (in seconds) for an analysis run.
 */
struct TimingBreakdown {
    double scan_seconds = 0.0;
    double process_seconds = 0.0;
    double aggregate_seconds = 0.0;
    double total_seconds = 0.0;
};

/**
 * @brief Aggregated analysis report for a directory tree.
 */
struct AnalysisResult {
    std::uint64_t total_files = 0;
    std::uint64_t text_files = 0;
    std::uint64_t binary_files = 0;
    std::uint64_t failed_files = 0;
    std::uint64_t total_bytes = 0;
    std::uint64_t text_bytes = 0;
    std::uint64_t total_words = 0;
    std::uint64_t total_lines = 0;
    std::uint64_t total_chars = 0;
    std::uint64_t pattern_occurrences = 0;

    std::size_t threads_used = 1;
    std::vector<std::string> matching_files;
    std::vector<AnalysisError> errors;
    TimingBreakdown timing;

    /**
     * @brief Merge another partial result into this result (without sorting).
     */
    void merge(const AnalysisResult& other);

    /**
     * @brief Sort matching_files and errors to guarantee deterministic output.
     */
    void finalize();

    /**
     * @brief Throughput across all analyzed bytes (MB/s, 1 MB = 1024*1024 bytes).
     */
    double throughput_mb_per_sec() const noexcept;

    /**
     * @brief Processed files per second based on total execution time.
     */
    double files_per_sec() const noexcept;
};

}  // namespace mfa
