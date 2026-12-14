#include "file_processor.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void expect_true(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

template <typename A, typename B>
void expect_eq(const A& actual, const B& expected, const std::string& msg) {
    if (!(actual == static_cast<A>(expected))) {
        std::cerr << "[FAIL] " << msg << " (actual=" << actual
                  << ", expected=" << expected << ")\n";
        ++g_failures;
    }
}

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) {
        path = fs::temp_directory_path() / ("mfa_test_pat_" + name);
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_file(const fs::path& p, const std::string& content) {
    std::ofstream out(p, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void test_pattern_found_and_not_found(const fs::path& dir) {
    const fs::path p = dir / "logs.txt";
    write_file(p, "INFO start\nERROR disk full\nWARN retry\nERROR timeout\n");

    mfa::FileInfo info{p.generic_string(), "logs.txt", ".txt", fs::file_size(p)};

    mfa::AnalysisOptions found_opts;
    found_opts.search_pattern = "ERROR";
    const auto found = mfa::FileProcessor::analyze_file(info, found_opts);
    expect_true(found.ok, "logs.txt ok");
    expect_eq(found.pattern_occurrences, 2ULL, "ERROR occurs twice");

    mfa::AnalysisOptions missing_opts;
    missing_opts.search_pattern = "CRITICAL";
    const auto missing = mfa::FileProcessor::analyze_file(info, missing_opts);
    expect_eq(missing.pattern_occurrences, 0ULL, "CRITICAL occurs zero times");

    mfa::AnalysisOptions ci_opts;
    ci_opts.search_pattern = "error";
    ci_opts.case_sensitive = false;
    const auto ci = mfa::FileProcessor::analyze_file(info, ci_opts);
    expect_eq(ci.pattern_occurrences, 2ULL, "case-insensitive error occurs twice");
}

void test_multiple_and_boundary_spanning_occurrences(const fs::path& dir) {
    const fs::path p = dir / "boundary.txt";
    // Place "TODO_TOKEN" right across the kDefaultBufferSize chunk boundary.
    const std::size_t prefix_len = mfa::FileProcessor::kDefaultBufferSize - 4;
    std::string content(prefix_len, 'x');
    content += "TODO_TOKEN";  // spans across chunk boundary
    content += " mid TODO_TOKEN end TODO_TOKEN";
    // Also test non-overlapping behavior with "aaaa" vs "aa" in memory
    write_file(p, content);

    mfa::FileInfo info{p.generic_string(), "boundary.txt", ".txt", content.size()};
    mfa::AnalysisOptions opts;
    opts.search_pattern = "TODO_TOKEN";

    const auto res = mfa::FileProcessor::analyze_file(info, opts);
    expect_true(res.ok, "boundary.txt ok");
    expect_eq(res.pattern_occurrences, 3ULL, "TODO_TOKEN found across chunk boundary");

    const std::string overlap = "aaaa";
    mfa::AnalysisOptions ov_opts;
    ov_opts.search_pattern = "aa";
    const auto ov = mfa::FileProcessor::analyze_text_buffer(overlap.data(), overlap.size(), ov_opts);
    expect_eq(ov.pattern_occurrences, 2ULL, "non-overlapping 'aa' in 'aaaa' == 2");
}

}  // namespace

int main() {
    TempDir tmp("suite");
    test_pattern_found_and_not_found(tmp.path);
    test_multiple_and_boundary_spanning_occurrences(tmp.path);

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed in test_pattern_search.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All test_pattern_search tests passed.\n";
    return EXIT_SUCCESS;
}
