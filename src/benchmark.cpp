#include "benchmark.hpp"
#include "analyzer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <stdexcept>

namespace fs = std::filesystem;

namespace mfa {

namespace {

double median(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t mid = values.size() / 2;
    if (values.size() % 2 == 1) {
        return values[mid];
    }
    return 0.5 * (values[mid - 1] + values[mid]);
}

void verify_consistent(const AnalysisResult& baseline, const AnalysisResult& current) {
    if (baseline.total_files != current.total_files ||
        baseline.text_files != current.text_files ||
        baseline.binary_files != current.binary_files ||
        baseline.total_bytes != current.total_bytes ||
        baseline.total_words != current.total_words ||
        baseline.total_lines != current.total_lines ||
        baseline.total_chars != current.total_chars ||
        baseline.pattern_occurrences != current.pattern_occurrences ||
        baseline.matching_files != current.matching_files) {
        throw std::runtime_error(
            "Benchmark consistency check failed: multithreaded output differed from baseline.");
    }
}

}  // namespace

std::vector<BenchmarkRow> BenchmarkRunner::run(const BenchmarkConfig& config) {
    if (config.thread_counts.empty()) {
        throw std::invalid_argument("Benchmark requires at least one thread count.");
    }
    if (config.iterations == 0) {
        throw std::invalid_argument("Benchmark iterations must be greater than 0.");
    }
    for (std::size_t t : config.thread_counts) {
        if (t == 0) {
            throw std::invalid_argument("Benchmark thread count must be greater than 0.");
        }
    }

    // Warmup runs to stabilize OS page cache before timing.
    AnalysisResult baseline;
    bool has_baseline = false;
    for (std::size_t w = 0; w < config.warmup_runs; ++w) {
        AnalysisResult res = Analyzer::run(
            config.directory, ExecutionMode::Single, 1, config.options);
        if (!has_baseline) {
            baseline = std::move(res);
            has_baseline = true;
        }
    }

    std::vector<BenchmarkRow> rows;
    rows.reserve(config.thread_counts.size());

    for (std::size_t threads : config.thread_counts) {
        std::vector<double> total_samples;
        std::vector<double> scan_samples;
        std::vector<double> process_samples;
        std::vector<double> aggregate_samples;

        total_samples.reserve(config.iterations);
        scan_samples.reserve(config.iterations);
        process_samples.reserve(config.iterations);
        aggregate_samples.reserve(config.iterations);

        std::uint64_t files_processed = 0;
        std::uint64_t total_bytes = 0;

        for (std::size_t iter = 0; iter < config.iterations; ++iter) {
            const ExecutionMode mode =
                (threads == 1) ? ExecutionMode::Single : ExecutionMode::Multi;
            const AnalysisResult res = Analyzer::run(
                config.directory, mode, threads, config.options);

            if (!has_baseline) {
                baseline = res;
                has_baseline = true;
            } else {
                verify_consistent(baseline, res);
            }

            files_processed = res.total_files;
            total_bytes = res.total_bytes;
            total_samples.push_back(res.timing.total_seconds);
            scan_samples.push_back(res.timing.scan_seconds);
            process_samples.push_back(res.timing.process_seconds);
            aggregate_samples.push_back(res.timing.aggregate_seconds);
        }

        BenchmarkRow row;
        row.threads = threads;
        row.runtime_seconds = median(total_samples);
        row.scan_seconds = median(scan_samples);
        row.process_seconds = median(process_samples);
        row.aggregate_seconds = median(aggregate_samples);
        row.files_processed = files_processed;

        if (row.runtime_seconds > 0.0) {
            row.files_per_sec = static_cast<double>(files_processed) / row.runtime_seconds;
            const double megabytes = static_cast<double>(total_bytes) / (1024.0 * 1024.0);
            row.throughput_mb_s = megabytes / row.runtime_seconds;
        }

        rows.push_back(row);
    }

    if (!config.csv_output_path.empty()) {
        write_csv(config.csv_output_path, rows);
    }

    return rows;
}

void BenchmarkRunner::write_csv(
    const std::string& path,
    const std::vector<BenchmarkRow>& rows) {
    const fs::path out_path(path);
    if (out_path.has_parent_path()) {
        fs::create_directories(out_path.parent_path());
    }

    std::ofstream out(out_path, std::ios::trunc);
    if (!out.is_open()) {
        throw std::runtime_error("Unable to open CSV output file: " + path);
    }

    out << "threads,runtime_seconds,files_processed,throughput_mb_s,"
        << "scan_seconds,process_seconds,aggregate_seconds,files_per_sec\n";
    out << std::fixed << std::setprecision(6);

    for (const BenchmarkRow& row : rows) {
        out << row.threads << ","
            << row.runtime_seconds << ","
            << row.files_processed << ","
            << std::setprecision(2) << row.throughput_mb_s << ","
            << std::setprecision(6) << row.scan_seconds << ","
            << row.process_seconds << ","
            << row.aggregate_seconds << ","
            << std::setprecision(2) << row.files_per_sec << "\n"
            << std::setprecision(6);
    }
}

}  // namespace mfa
