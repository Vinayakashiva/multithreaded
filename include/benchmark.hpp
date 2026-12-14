#pragma once

#include "file_processor.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mfa {

struct BenchmarkConfig {
    std::string directory;
    AnalysisOptions options;
    std::vector<std::size_t> thread_counts = {1, 2, 4, 8};
    std::size_t warmup_runs = 1;
    std::size_t iterations = 3;
    std::string csv_output_path = "benchmarks/results.csv";
};

struct BenchmarkRow {
    std::size_t threads = 1;
    double runtime_seconds = 0.0;
    double scan_seconds = 0.0;
    double process_seconds = 0.0;
    double aggregate_seconds = 0.0;
    std::uint64_t files_processed = 0;
    double files_per_sec = 0.0;
    double throughput_mb_s = 0.0;
};

class BenchmarkRunner {
public:
    /**
     * @brief Execute multi-thread scaling benchmarks on the target directory.
     *        Verifies result consistency across all thread counts.
     */
    static std::vector<BenchmarkRow> run(const BenchmarkConfig& config);

    /**
     * @brief Write benchmark rows to a CSV file (creates parent directories if needed).
     */
    static void write_csv(const std::string& path, const std::vector<BenchmarkRow>& rows);
};

}  // namespace mfa
