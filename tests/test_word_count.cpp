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
        path = fs::temp_directory_path() / ("mfa_test_wc_" + name);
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

void test_empty_text_file(const fs::path& dir) {
    const fs::path p = dir / "empty.txt";
    write_file(p, "");
    mfa::FileInfo info{p.generic_string(), "empty.txt", ".txt", 0};
    const mfa::FileAnalysis res = mfa::FileProcessor::analyze_file(info, {});
    expect_true(res.ok, "empty.txt ok");
    expect_true(res.is_text, "empty.txt is_text");
    expect_eq(res.words, 0ULL, "empty.txt words");
    expect_eq(res.lines, 0ULL, "empty.txt lines");
    expect_eq(res.chars, 0ULL, "empty.txt chars");
}

void test_single_word_file(const fs::path& dir) {
    const fs::path p = dir / "single.txt";
    write_file(p, "hello");
    mfa::FileInfo info{p.generic_string(), "single.txt", ".txt", 5};
    const mfa::FileAnalysis res = mfa::FileProcessor::analyze_file(info, {});
    expect_true(res.ok, "single.txt ok");
    expect_true(res.is_text, "single.txt is_text");
    expect_eq(res.words, 1ULL, "single.txt words");
    expect_eq(res.lines, 1ULL, "single.txt lines");
    expect_eq(res.chars, 5ULL, "single.txt chars");
}

void test_multiple_line_and_whitespace(const fs::path& dir) {
    const fs::path p = dir / "multi.txt";
    const std::string content = "  alpha\tbeta  \ngamma\r\ndelta  epsilon\n";
    write_file(p, content);
    mfa::FileInfo info{p.generic_string(), "multi.txt", ".txt", content.size()};
    const mfa::FileAnalysis res = mfa::FileProcessor::analyze_file(info, {});
    expect_true(res.ok, "multi.txt ok");
    expect_eq(res.words, 5ULL, "multi.txt words");
    expect_eq(res.lines, 3ULL, "multi.txt lines");
    expect_eq(res.chars, content.size(), "multi.txt chars");
}

void test_large_file_chunk_boundary(const fs::path& dir) {
    // Build a text file larger than kDefaultBufferSize where a word spans the read boundary.
    const fs::path p = dir / "large.txt";
    const std::size_t prefix_len = mfa::FileProcessor::kDefaultBufferSize - 6;
    std::string content(prefix_len, 'a');
    content += "boundaryword";  // spans across kDefaultBufferSize boundary
    content += "\nsecond line here\n";
    for (int i = 0; i < 10000; ++i) {
        content += "word1 word2 word3\n";
    }
    write_file(p, content);

    mfa::FileInfo info{p.generic_string(), "large.txt", ".txt", content.size()};
    const mfa::FileAnalysis res = mfa::FileProcessor::analyze_file(info, {});
    expect_true(res.ok, "large.txt ok");
    expect_true(res.is_text, "large.txt is_text");
    // Words: 1 ("aaa...boundaryword") + 3 ("second line here") + 10000 * 3
    expect_eq(res.words, 30004ULL, "large.txt words across chunk boundary");
    expect_eq(res.lines, 10002ULL, "large.txt lines");
    expect_eq(res.chars, content.size(), "large.txt chars");
}

void test_binary_file_ignored(const fs::path& dir) {
    const fs::path p = dir / "blob.dat";
    std::string data = "header\0\x01\x02\x03binary words here";
    data[6] = '\0';
    write_file(p, data);
    mfa::FileInfo info{p.generic_string(), "blob.dat", ".dat", data.size()};
    const mfa::FileAnalysis res = mfa::FileProcessor::analyze_file(info, {});
    expect_true(res.ok, "blob.dat ok");
    expect_true(!res.is_text, "blob.dat classified as binary");
    expect_eq(res.words, 0ULL, "blob.dat words skipped");

    const fs::path disguised = dir / "disguised.txt";
    std::string nul_data("hello\0world", 11);
    write_file(disguised, nul_data);
    mfa::FileInfo info2{disguised.generic_string(), "disguised.txt", ".txt", nul_data.size()};
    const mfa::FileAnalysis res2 = mfa::FileProcessor::analyze_file(info2, {});
    expect_true(res2.ok, "disguised.txt ok");
    expect_true(!res2.is_text, "disguised.txt with NUL rejected as binary");
}

}  // namespace

int main() {
    TempDir tmp("suite");
    test_empty_text_file(tmp.path);
    test_single_word_file(tmp.path);
    test_multiple_line_and_whitespace(tmp.path);
    test_large_file_chunk_boundary(tmp.path);
    test_binary_file_ignored(tmp.path);

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed in test_word_count.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All test_word_count tests passed.\n";
    return EXIT_SUCCESS;
}
