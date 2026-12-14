#include "file_scanner.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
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
        path = fs::temp_directory_path() / ("mfa_test_scan_" + name);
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

void test_empty_directory() {
    TempDir tmp("empty");
    const mfa::ScanResult res = mfa::FileScanner::scan(tmp.path.string());
    expect_eq(res.files.size(), 0ULL, "empty dir has 0 files");
    expect_eq(res.errors.size(), 0ULL, "empty dir has 0 errors");
}

void test_nested_directories() {
    TempDir tmp("nested");
    write_file(tmp.path / "root.txt", "abc");
    write_file(tmp.path / "a" / "b" / "nested.CPP", "int main() {}");
    write_file(tmp.path / "a" / "c" / "data.bin", "123456");

    const mfa::ScanResult res = mfa::FileScanner::scan(tmp.path.string());
    expect_eq(res.files.size(), 3ULL, "nested dir finds 3 regular files");
    expect_eq(res.errors.size(), 0ULL, "nested dir has 0 errors");
    expect_eq(res.files[0].extension, std::string(".cpp"), "extension normalized to lowercase");
}

void test_missing_directory() {
    const fs::path missing = fs::temp_directory_path() / "mfa_definitely_does_not_exist_12345";
    bool threw = false;
    try {
        (void)mfa::FileScanner::scan(missing.string());
    } catch (const std::runtime_error&) {
        threw = true;
    }
    expect_true(threw, "missing directory throws std::runtime_error");
}

}  // namespace

int main() {
    test_empty_directory();
    test_nested_directories();
    test_missing_directory();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed in test_file_scanner.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All test_file_scanner tests passed.\n";
    return EXIT_SUCCESS;
}
