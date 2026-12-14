#pragma once

#include "file_processor.hpp"
#include "result.hpp"

#include <cstddef>
#include <string>

namespace mfa {

enum class ExecutionMode {
    Single,
    Multi
};

/**
 * @brief High-level coordinator that scans a directory, processes files
 *        (single-threaded or multithreaded), and aggregates the final report.
 */
class Analyzer {
public:
    /**
     * @brief Run file analysis in the requested mode.
     * @param root_dir Directory to analyze.
     * @param mode Single or Multi execution mode.
     * @param num_threads Thread count for Multi mode (0 -> hardware_concurrency fallback).
     * @param options Search and analysis options.
     */
    static AnalysisResult run(
        const std::string& root_dir,
        ExecutionMode mode,
        std::size_t num_threads,
        const AnalysisOptions& options);

    /**
     * @brief Determine effective default thread count using std::thread::hardware_concurrency().
     */
    static std::size_t default_thread_count() noexcept;
};

}  // namespace mfa
