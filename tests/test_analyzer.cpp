#include "analyzer.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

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
        path = fs::temp_directory_path() / ("mfa_test_an_" + name);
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
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

void test_single_threaded_end_to_end() {
    TempDir tmp("e2e");
    write_file(tmp.path / "a.txt", "hello world\nTODO fix this\n");
    write_file(tmp.path / "sub" / "b.md", "TODO: second item\n");
    write_file(tmp.path / "sub" / "img.png", std::string("\x89PNG\r\n\x1a\nTODO", 12));

    mfa::AnalysisOptions opts;
    opts.search_pattern = "TODO";
    const auto res = mfa::Analyzer::run(tmp.path.string(), mfa::ExecutionMode::Single, 1, opts);

    expect_eq(res.total_files, 3ULL, "total_files == 3");
    expect_eq(res.text_files, 2ULL, "text_files == 2");
    expect_eq(res.binary_files, 1ULL, "binary_files == 1");
    expect_eq(res.failed_files, 0ULL, "failed_files == 0");
    expect_eq(res.total_words, 8ULL, "total_words == 8");
    expect_eq(res.total_lines, 3ULL, "total_lines == 3");
    expect_eq(res.pattern_occurrences, 2ULL, "TODO occurrences in text files == 2 (png skipped)");
    expect_eq(res.matching_files.size(), 2ULL, "matching_files == 2");
}

void test_single_vs_multithreaded_equivalence() {
    TempDir tmp("compare");
    for (int d = 0; d < 4; ++d) {
        for (int f = 0; f < 15; ++f) {
            const fs::path p = tmp.path / ("dir_" + std::to_string(d)) / ("f_" + std::to_string(f) + ".txt");
            std::string body = "line one alpha beta\nline two gamma\n";
            if ((d + f) % 3 == 0) {
                body += "TODO check item " + std::to_string(f) + " TODO\n";
            }
            write_file(p, body);
        }
    }
    write_file(tmp.path / "bin.dat", std::string("\x00\x01\x02TODO\x00", 9));

    mfa::AnalysisOptions opts;
    opts.search_pattern = "TODO";

    const auto single = mfa::Analyzer::run(tmp.path.string(), mfa::ExecutionMode::Single, 1, opts);

    for (std::size_t threads : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}}) {
        const auto multi = mfa::Analyzer::run(tmp.path.string(), mfa::ExecutionMode::Multi, threads, opts);
        expect_eq(multi.total_files, single.total_files, "multi total_files matches single");
        expect_eq(multi.text_files, single.text_files, "multi text_files matches single");
        expect_eq(multi.binary_files, single.binary_files, "multi binary_files matches single");
        expect_eq(multi.failed_files, single.failed_files, "multi failed_files matches single");
        expect_eq(multi.total_bytes, single.total_bytes, "multi total_bytes matches single");
        expect_eq(multi.total_words, single.total_words, "multi total_words matches single");
        expect_eq(multi.total_lines, single.total_lines, "multi total_lines matches single");
        expect_eq(multi.total_chars, single.total_chars, "multi total_chars matches single");
        expect_eq(multi.pattern_occurrences, single.pattern_occurrences, "multi pattern_occurrences matches single");
        expect_true(multi.matching_files == single.matching_files, "multi matching_files deterministic and equal");
        expect_true(multi.threads_used >= 1, "threads_used >= 1");
    }
}

void test_unreadable_file_handled_safely() {
    TempDir tmp("unreadable");
    const fs::path good = tmp.path / "good.txt";
    const fs::path locked = tmp.path / "locked.txt";
    write_file(good, "one two three\n");
    write_file(locked, "cannot read me\n");

#ifdef _WIN32
    // Hold an exclusive Windows file handle (share mode = 0) so std::ifstream fails to open it.
    HANDLE h = CreateFileW(
        locked.wstring().c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    expect_true(h != INVALID_HANDLE_VALUE, "opened exclusive lock handle on Windows");

    const auto res = mfa::Analyzer::run(tmp.path.string(), mfa::ExecutionMode::Single, 1, {});
    CloseHandle(h);

    expect_eq(res.total_files, 2ULL, "unreadable test total_files == 2");
    expect_eq(res.text_files, 1ULL, "unreadable test text_files == 1");
    expect_eq(res.failed_files, 1ULL, "unreadable test failed_files == 1");
    expect_eq(res.total_words, 3ULL, "good file still counted");
#else
    if (geteuid() != 0) {
        chmod(locked.c_str(), 0000);
        const auto res = mfa::Analyzer::run(tmp.path.string(), mfa::ExecutionMode::Single, 1, {});
        chmod(locked.c_str(), 0644);
        expect_eq(res.total_files, 2ULL, "unreadable test total_files == 2");
        expect_eq(res.text_files, 1ULL, "unreadable test text_files == 1");
        expect_eq(res.failed_files, 1ULL, "unreadable test failed_files == 1");
        expect_eq(res.total_words, 3ULL, "good file still counted");
    }
#endif
}

}  // namespace

int main() {
    test_single_threaded_end_to_end();
    test_single_vs_multithreaded_equivalence();
    test_unreadable_file_handled_safely();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed in test_analyzer.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All test_analyzer tests passed.\n";
    return EXIT_SUCCESS;
}
