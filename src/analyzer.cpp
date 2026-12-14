#include "analyzer.hpp"
#include "file_scanner.hpp"
#include "thread_pool.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <vector>

namespace mfa {

namespace {

using Clock = std::chrono::steady_clock;

double elapsed_seconds(Clock::time_point start, Clock::time_point end) noexcept {
    return std::chrono::duration<double>(end - start).count();
}

void accumulate_file(
    AnalysisResult& target,
    const FileInfo& info,
    const FileAnalysis& stats) {
    ++target.total_files;
    target.total_bytes += info.size_bytes;

    if (!stats.ok) {
        ++target.failed_files;
        target.errors.push_back(AnalysisError{info.path, stats.error_message});
        return;
    }

    if (stats.is_text) {
        ++target.text_files;
        target.text_bytes += info.size_bytes;
        target.total_words += stats.words;
        target.total_lines += stats.lines;
        target.total_chars += stats.chars;
        if (stats.pattern_occurrences > 0) {
            target.pattern_occurrences += stats.pattern_occurrences;
            target.matching_files.push_back(info.path);
        }
    } else {
        ++target.binary_files;
    }
}

}  // namespace

void AnalysisResult::merge(const AnalysisResult& other) {
    total_files += other.total_files;
    text_files += other.text_files;
    binary_files += other.binary_files;
    failed_files += other.failed_files;
    total_bytes += other.total_bytes;
    text_bytes += other.text_bytes;
    total_words += other.total_words;
    total_lines += other.total_lines;
    total_chars += other.total_chars;
    pattern_occurrences += other.pattern_occurrences;

    matching_files.insert(
        matching_files.end(),
        other.matching_files.begin(),
        other.matching_files.end());
    errors.insert(
        errors.end(),
        other.errors.begin(),
        other.errors.end());
}

void AnalysisResult::finalize() {
    std::sort(matching_files.begin(), matching_files.end());
    std::sort(errors.begin(), errors.end(),
              [](const AnalysisError& a, const AnalysisError& b) {
                  if (a.path != b.path) {
                      return a.path < b.path;
                  }
                  return a.message < b.message;
              });
}

double AnalysisResult::throughput_mb_per_sec() const noexcept {
    if (timing.total_seconds <= 0.0) {
        return 0.0;
    }
    const double megabytes = static_cast<double>(total_bytes) / (1024.0 * 1024.0);
    return megabytes / timing.total_seconds;
}

double AnalysisResult::files_per_sec() const noexcept {
    if (timing.total_seconds <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(total_files) / timing.total_seconds;
}

std::size_t Analyzer::default_thread_count() noexcept {
    const unsigned int hw = std::thread::hardware_concurrency();
    return hw == 0 ? 4 : static_cast<std::size_t>(hw);
}

AnalysisResult Analyzer::run(
    const std::string& root_dir,
    ExecutionMode mode,
    std::size_t num_threads,
    const AnalysisOptions& options) {
    const auto total_start = Clock::now();

    const auto scan_start = Clock::now();
    ScanResult scan_result = FileScanner::scan(root_dir);
    const auto scan_end = Clock::now();

    AnalysisResult final_result;
    final_result.errors = std::move(scan_result.errors);

    const auto process_start = Clock::now();
    std::vector<AnalysisResult> worker_results;
    if (mode == ExecutionMode::Single) {
        final_result.threads_used = 1;
        std::vector<char> reusable_buffer(FileProcessor::kDefaultBufferSize);
        for (const FileInfo& info : scan_result.files) {
            const FileAnalysis stats = FileProcessor::analyze_file(info, options, reusable_buffer);
            accumulate_file(final_result, info, stats);
        }
    } else {
        const std::size_t worker_count =
            (num_threads == 0) ? default_thread_count() : num_threads;
        final_result.threads_used = worker_count;

        const std::size_t total_count = scan_result.files.size();
        if (total_count > 0) {
            const std::size_t active_threads = std::min(worker_count, total_count);
            worker_results.resize(active_threads);

            // Schedule largest files first (LPT heuristic) with unit work-stealing
            // to avoid tail-latency stragglers on skewed file sizes while keeping
            // per-worker reusable buffers and per-worker result accumulation.
            std::vector<std::size_t> dispatch_order(total_count);
            for (std::size_t i = 0; i < total_count; ++i) {
                dispatch_order[i] = i;
            }
            std::sort(dispatch_order.begin(), dispatch_order.end(),
                      [&](std::size_t a, std::size_t b) {
                          return scan_result.files[a].size_bytes > scan_result.files[b].size_bytes;
                      });

            std::atomic<std::size_t> next_index{0};

            ThreadPool pool(active_threads);
            for (std::size_t w = 0; w < active_threads; ++w) {
                pool.enqueue([&, w]() {
                    std::vector<char> reusable_buffer(FileProcessor::kDefaultBufferSize);
                    AnalysisResult& local = worker_results[w];
                    while (true) {
                        const std::size_t slot =
                            next_index.fetch_add(1, std::memory_order_relaxed);
                        if (slot >= total_count) {
                            break;
                        }
                        const FileInfo& info = scan_result.files[dispatch_order[slot]];
                        const FileAnalysis stats =
                            FileProcessor::analyze_file(info, options, reusable_buffer);
                        accumulate_file(local, info, stats);
                    }
                });
            }
            pool.wait_idle();
        }
    }
    const auto process_end = Clock::now();

    const auto agg_start = Clock::now();
    for (const AnalysisResult& local : worker_results) {
        final_result.merge(local);
    }
    final_result.finalize();
    const auto agg_end = Clock::now();

    const auto total_end = Clock::now();
    final_result.timing.scan_seconds = elapsed_seconds(scan_start, scan_end);
    final_result.timing.process_seconds = elapsed_seconds(process_start, process_end);
    final_result.timing.aggregate_seconds = elapsed_seconds(agg_start, agg_end);
    final_result.timing.total_seconds = elapsed_seconds(total_start, total_end);

    return final_result;
}

}  // namespace mfa
