#include "analyzer.hpp"
#include "benchmark.hpp"

#include <cctype>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

enum class CliMode {
    Single,
    Multi,
    Benchmark
};

struct CliConfig {
    std::string directory;
    CliMode mode = CliMode::Single;
    std::size_t threads = 0;
    bool threads_specified = false;
    std::vector<std::size_t> threads_list = {1, 2, 4, 8};
    std::size_t runs = 3;
    std::size_t warmup = 1;
    std::string csv_output = "benchmarks/results.csv";
    std::string search_pattern;
    bool case_sensitive = true;
    bool verbose = false;
    bool show_help = false;
};

void print_usage(const char* program_name) {
    std::cout
        << "Usage:\n"
        << "  " << program_name << " <directory> [options]\n\n"
        << "Options:\n"
        << "  -m, --mode <single|multi|benchmark>  Execution mode (default: single)\n"
        << "  -t, --threads <N>                    Worker thread count for multi mode (> 0)\n"
        << "      --threads-list <N1,N2,...>       Thread counts for benchmark mode (default: 1,2,4,8)\n"
        << "      --runs <N>                       Measured iterations per thread count (default: 3)\n"
        << "      --warmup <N>                     Warmup runs before benchmarking (default: 1)\n"
        << "  -o, --output <csv_path>              CSV output path in benchmark mode (default: benchmarks/results.csv)\n"
        << "  -s, --search <pattern>               Literal pattern to search in text files\n"
        << "  -i, --ignore-case                    Use case-insensitive pattern search\n"
        << "  -v, --verbose                        Print per-file warnings/errors\n"
        << "  -h, --help                           Show this help message\n";
}

std::size_t parse_positive_size(const std::string& value, const std::string& flag) {
    if (value.empty() || value[0] == '-') {
        throw std::invalid_argument("Invalid positive integer for " + flag + ": '" + value + "'");
    }
    for (char c : value) {
        if (std::isdigit(static_cast<unsigned char>(c)) == 0) {
            throw std::invalid_argument("Invalid positive integer for " + flag + ": '" + value + "'");
        }
    }
    try {
        const unsigned long long parsed = std::stoull(value);
        if (parsed == 0) {
            throw std::invalid_argument(flag + " must be greater than 0.");
        }
        return static_cast<std::size_t>(parsed);
    } catch (const std::out_of_range&) {
        throw std::invalid_argument("Value out of range for " + flag + ": '" + value + "'");
    }
}

std::vector<std::size_t> parse_thread_list(const std::string& raw) {
    if (raw.empty()) {
        throw std::invalid_argument("--threads-list cannot be empty.");
    }
    std::vector<std::size_t> result;
    std::stringstream ss(raw);
    std::string item;
    while (std::getline(ss, item, ',')) {
        result.push_back(parse_positive_size(item, "--threads-list"));
    }
    if (result.empty()) {
        throw std::invalid_argument("--threads-list must contain at least one thread count.");
    }
    return result;
}

CliConfig parse_args(int argc, char* argv[]) {
    CliConfig config;
    std::vector<std::string> positional;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto require_value = [&](const std::string& flag) -> std::string {
            if (i + 1 >= argc) {
                throw std::invalid_argument("Missing value after " + flag);
            }
            return argv[++i];
        };

        if (arg == "-h" || arg == "--help") {
            config.show_help = true;
            return config;
        } else if (arg == "-m" || arg == "--mode") {
            const std::string val = require_value(arg);
            if (val == "single") {
                config.mode = CliMode::Single;
            } else if (val == "multi") {
                config.mode = CliMode::Multi;
            } else if (val == "benchmark") {
                config.mode = CliMode::Benchmark;
            } else {
                throw std::invalid_argument(
                    "Invalid mode '" + val + "'. Expected 'single', 'multi', or 'benchmark'.");
            }
        } else if (arg == "-t" || arg == "--threads") {
            config.threads = parse_positive_size(require_value(arg), arg);
            config.threads_specified = true;
        } else if (arg == "--threads-list") {
            config.threads_list = parse_thread_list(require_value(arg));
        } else if (arg == "--runs") {
            config.runs = parse_positive_size(require_value(arg), arg);
        } else if (arg == "--warmup") {
            const std::string val = require_value(arg);
            if (val == "0") {
                config.warmup = 0;
            } else {
                config.warmup = parse_positive_size(val, arg);
            }
        } else if (arg == "-o" || arg == "--output") {
            config.csv_output = require_value(arg);
        } else if (arg == "-s" || arg == "--search") {
            config.search_pattern = require_value(arg);
        } else if (arg == "-i" || arg == "--ignore-case") {
            config.case_sensitive = false;
        } else if (arg == "-v" || arg == "--verbose") {
            config.verbose = true;
        } else if (!arg.empty() && arg[0] == '-') {
            throw std::invalid_argument("Unknown option: " + arg);
        } else {
            positional.push_back(arg);
        }
    }

    if (positional.empty()) {
        throw std::invalid_argument("Missing required <directory> argument.");
    }
    if (positional.size() > 1) {
        throw std::invalid_argument("Unexpected extra positional argument: " + positional[1]);
    }

    config.directory = positional[0];
    return config;
}

std::string format_bytes(std::uint64_t bytes) {
    const double kb = 1024.0;
    const double mb = kb * 1024.0;
    const double gb = mb * 1024.0;

    std::ostringstream oss;
    oss << bytes << " bytes";
    if (bytes >= static_cast<std::uint64_t>(gb)) {
        oss << " (" << std::fixed << std::setprecision(2) << (bytes / gb) << " GiB)";
    } else if (bytes >= static_cast<std::uint64_t>(mb)) {
        oss << " (" << std::fixed << std::setprecision(2) << (bytes / mb) << " MiB)";
    } else if (bytes >= static_cast<std::uint64_t>(kb)) {
        oss << " (" << std::fixed << std::setprecision(2) << (bytes / kb) << " KiB)";
    }
    return oss.str();
}

void print_report(const CliConfig& config, const mfa::AnalysisResult& result) {
    std::cout << "=== Multithreaded File Analyzer Report ===\n";
    std::cout << "Directory:           " << config.directory << "\n";
    std::cout << "Mode:                " << (config.mode == CliMode::Single ? "single" : "multi") << "\n";
    std::cout << "Threads used:        " << result.threads_used << "\n";
    std::cout << "Total files:         " << result.total_files << "\n";
    std::cout << "  Text files:        " << result.text_files << "\n";
    std::cout << "  Binary files:      " << result.binary_files << "\n";
    std::cout << "  Failed/unreadable: " << result.failed_files << "\n";
    std::cout << "Total storage size:  " << format_bytes(result.total_bytes) << "\n";
    std::cout << "Text stats:\n";
    std::cout << "  Total words:       " << result.total_words << "\n";
    std::cout << "  Total lines:       " << result.total_lines << "\n";
    std::cout << "  Total characters:  " << result.total_chars << "\n";

    if (!config.search_pattern.empty()) {
        std::cout << "Pattern search:\n";
        std::cout << "  Pattern:           \"" << config.search_pattern << "\" ("
                  << (config.case_sensitive ? "case-sensitive" : "case-insensitive") << ")\n";
        std::cout << "  Occurrences:       " << result.pattern_occurrences << "\n";
        std::cout << "  Matching files (" << result.matching_files.size() << "):\n";
        for (const std::string& path : result.matching_files) {
            std::cout << "    - " << path << "\n";
        }
    }

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "Performance:\n";
    std::cout << "  Scan time:         " << result.timing.scan_seconds << " s\n";
    std::cout << "  Process time:      " << result.timing.process_seconds << " s\n";
    std::cout << "  Aggregate time:    " << result.timing.aggregate_seconds << " s\n";
    std::cout << "  Total time:        " << result.timing.total_seconds << " s\n";
    std::cout << std::setprecision(2);
    std::cout << "  Files/sec:         " << result.files_per_sec() << "\n";
    std::cout << "  Throughput:        " << result.throughput_mb_per_sec() << " MB/s\n";

    if (config.verbose && !result.errors.empty()) {
        std::cout << "Warnings/Errors (" << result.errors.size() << "):\n";
        for (const auto& err : result.errors) {
            std::cout << "  [!] " << err.path << ": " << err.message << "\n";
        }
    }
}

void print_benchmark_table(
    const CliConfig& config,
    const std::vector<mfa::BenchmarkRow>& rows) {
    std::cout << "=== Benchmark Results ===\n";
    std::cout << "Directory:  " << config.directory << "\n";
    std::cout << "Warmup:     " << config.warmup << ", Iterations per config: " << config.runs << " (median)\n";
    if (!config.search_pattern.empty()) {
        std::cout << "Pattern:    \"" << config.search_pattern << "\"\n";
    }
    std::cout << "\n";
    std::cout << std::left
              << std::setw(9) << "Threads"
              << std::setw(13) << "Total(s)"
              << std::setw(12) << "Scan(s)"
              << std::setw(13) << "Process(s)"
              << std::setw(13) << "Aggreg(s)"
              << std::setw(10) << "Files"
              << std::setw(13) << "Files/sec"
              << std::setw(12) << "MB/s"
              << "\n";
    std::cout << std::string(95, '-') << "\n";

    for (const auto& row : rows) {
        std::cout << std::left
                  << std::setw(9) << row.threads
                  << std::fixed << std::setprecision(6)
                  << std::setw(13) << row.runtime_seconds
                  << std::setw(12) << row.scan_seconds
                  << std::setw(13) << row.process_seconds
                  << std::setw(13) << row.aggregate_seconds
                  << std::setw(10) << row.files_processed
                  << std::setprecision(2)
                  << std::setw(13) << row.files_per_sec
                  << std::setw(12) << row.throughput_mb_s
                  << "\n";
    }
    std::cout << "\nCSV saved to: " << config.csv_output << "\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    try {
        const CliConfig config = parse_args(argc, argv);
        if (config.show_help) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        }

        mfa::AnalysisOptions options;
        options.search_pattern = config.search_pattern;
        options.case_sensitive = config.case_sensitive;

        if (config.mode == CliMode::Benchmark) {
            mfa::BenchmarkConfig bench_cfg;
            bench_cfg.directory = config.directory;
            bench_cfg.options = options;
            bench_cfg.thread_counts = config.threads_list;
            bench_cfg.warmup_runs = config.warmup;
            bench_cfg.iterations = config.runs;
            bench_cfg.csv_output_path = config.csv_output;

            const auto rows = mfa::BenchmarkRunner::run(bench_cfg);
            print_benchmark_table(config, rows);
            return EXIT_SUCCESS;
        }

        const mfa::ExecutionMode exec_mode =
            (config.mode == CliMode::Single)
                ? mfa::ExecutionMode::Single
                : mfa::ExecutionMode::Multi;

        const std::size_t requested_threads =
            config.threads_specified ? config.threads : 0;

        const mfa::AnalysisResult result = mfa::Analyzer::run(
            config.directory,
            exec_mode,
            requested_threads,
            options);

        print_report(config, result);
        return EXIT_SUCCESS;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        std::cerr << "Run with --help for usage information.\n";
        return EXIT_FAILURE;
    }
}
