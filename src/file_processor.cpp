#include "file_processor.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <unordered_set>

namespace fs = std::filesystem;

namespace mfa {

namespace {

const std::unordered_set<std::string>& known_binary_extensions() {
    static const std::unordered_set<std::string> exts = {
        ".exe", ".dll", ".so", ".dylib", ".a", ".lib", ".o", ".obj", ".pdb",
        ".bin", ".dat", ".iso", ".img", ".class", ".pyc", ".pyo", ".wasm",
        ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".ico", ".webp", ".tiff",
        ".mp3", ".wav", ".flac", ".ogg", ".mp4", ".avi", ".mkv", ".mov",
        ".zip", ".gz", ".tar", ".bz2", ".xz", ".7z", ".rar",
        ".pdf", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx",
        ".db", ".sqlite", ".sqlite3", ".ttf", ".otf", ".woff", ".woff2"
    };
    return exts;
}

const std::unordered_set<std::string>& known_text_extensions() {
    static const std::unordered_set<std::string> exts = {
        ".txt", ".md", ".markdown", ".rst", ".csv", ".tsv", ".log",
        ".json", ".xml", ".yaml", ".yml", ".toml", ".ini", ".cfg", ".conf",
        ".c", ".h", ".cpp", ".hpp", ".cc", ".hh", ".cxx", ".hxx", ".inl",
        ".py", ".js", ".ts", ".jsx", ".tsx", ".java", ".rs", ".go", ".rb",
        ".php", ".pl", ".sh", ".bash", ".zsh", ".ps1", ".bat", ".cmd",
        ".html", ".htm", ".css", ".scss", ".sass", ".less", ".sql",
        ".cmake", ".gradle", ".properties", ".env", ".gitignore"
    };
    return exts;
}

constexpr std::array<unsigned char, 256> make_whitespace_table() noexcept {
    std::array<unsigned char, 256> table{};
    table[static_cast<unsigned char>(' ')] = 1;
    table[static_cast<unsigned char>('\t')] = 1;
    table[static_cast<unsigned char>('\n')] = 1;
    table[static_cast<unsigned char>('\r')] = 1;
    table[static_cast<unsigned char>('\v')] = 1;
    table[static_cast<unsigned char>('\f')] = 1;
    return table;
}

constexpr std::array<unsigned char, 256> kWhitespaceTable = make_whitespace_table();

inline bool is_ascii_space(unsigned char c) noexcept {
    return kWhitespaceTable[c] != 0;
}

bool char_equals(char a, char b, bool case_sensitive) noexcept {
    if (case_sensitive) {
        return a == b;
    }
    return std::tolower(static_cast<unsigned char>(a)) ==
           std::tolower(static_cast<unsigned char>(b));
}

std::size_t find_substring(
    std::string_view haystack,
    std::string_view needle,
    std::size_t start_pos,
    bool case_sensitive) noexcept {
    if (needle.empty()) {
        return std::string_view::npos;
    }
    if (case_sensitive) {
        return haystack.find(needle, start_pos);
    }
    if (start_pos + needle.size() > haystack.size()) {
        return std::string_view::npos;
    }
    auto it = std::search(
        haystack.begin() + static_cast<std::ptrdiff_t>(start_pos),
        haystack.end(),
        needle.begin(),
        needle.end(),
        [](char a, char b) {
            return char_equals(a, b, false);
        });
    if (it == haystack.end()) {
        return std::string_view::npos;
    }
    return static_cast<std::size_t>(it - haystack.begin());
}

/**
 * @brief Zero-copy streaming literal pattern counter across sequential chunks.
 *
 * Maintains only a tiny `tail` buffer (length < pattern.size()) between chunks
 * so matches spanning chunk boundaries are counted accurately without copying
 * the full chunk into an auxiliary window string.
 */
std::uint64_t count_pattern_chunk(
    std::string& tail,
    const char* chunk_data,
    std::size_t chunk_len,
    const std::string& pattern,
    bool case_sensitive,
    bool is_eof) {
    if (pattern.empty()) {
        return 0;
    }

    const std::size_t m = pattern.size();
    const std::string_view needle(pattern);
    std::uint64_t count = 0;

    if (chunk_len < m) {
        if (chunk_len > 0) {
            tail.append(chunk_data, chunk_len);
        }
        std::size_t pos = 0;
        const std::string_view view(tail);
        while (pos + m <= view.size()) {
            const std::size_t found = find_substring(view, needle, pos, case_sensitive);
            if (found == std::string_view::npos) {
                break;
            }
            ++count;
            pos = found + m;
        }
        if (is_eof) {
            tail.clear();
        } else {
            const std::size_t min_keep =
                tail.size() > (m - 1) ? tail.size() - (m - 1) : 0;
            const std::size_t keep_from = std::max(pos, min_keep);
            if (keep_from >= tail.size()) {
                tail.clear();
            } else if (keep_from > 0) {
                tail.erase(0, keep_from);
            }
        }
        return count;
    }

    std::size_t chunk_start = 0;
    if (!tail.empty()) {
        const std::size_t tail_len = tail.size();
        tail.append(chunk_data, m - 1);
        const std::size_t found =
            find_substring(std::string_view(tail), needle, 0, case_sensitive);
        if (found != std::string_view::npos && found < tail_len) {
            ++count;
            chunk_start = (found + m) - tail_len;
        }
        tail.clear();
    }

    const std::string_view chunk_view(chunk_data, chunk_len);
    std::size_t pos = chunk_start;
    while (pos + m <= chunk_len) {
        const std::size_t found = find_substring(chunk_view, needle, pos, case_sensitive);
        if (found == std::string_view::npos) {
            break;
        }
        ++count;
        pos = found + m;
    }

    if (!is_eof && m > 1) {
        const std::size_t min_keep = chunk_len - (m - 1);
        const std::size_t keep_from = std::max(pos, min_keep);
        if (keep_from < chunk_len) {
            tail.assign(chunk_data + keep_from, chunk_len - keep_from);
        }
    }

    return count;
}

}  // namespace

bool FileProcessor::is_known_binary_extension(const std::string& ext_lower) {
    return known_binary_extensions().count(ext_lower) > 0;
}

bool FileProcessor::is_known_text_extension(const std::string& ext_lower) {
    return known_text_extensions().count(ext_lower) > 0;
}

bool FileProcessor::is_text_buffer(const char* data, std::size_t length) noexcept {
    if (length == 0) {
        return true;
    }

    std::size_t control_chars = 0;
    for (std::size_t i = 0; i < length; ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        if (c == '\0') {
            return false;
        }
        const bool is_allowed_ws = (c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v');
        if (!is_allowed_ws && (c < 0x20 || c == 0x7F)) {
            ++control_chars;
        }
    }

    // Reject buffers where more than 30% of bytes are non-whitespace ASCII control bytes.
    return (control_chars * 10) <= (length * 3);
}

FileAnalysis FileProcessor::analyze_text_buffer(
    const char* data,
    std::size_t length,
    const AnalysisOptions& options) {
    FileAnalysis result;
    result.is_text = true;
    result.ok = true;
    result.size_bytes = length;
    result.chars = length;

    if (length == 0) {
        return result;
    }

    bool in_word = false;
    for (std::size_t i = 0; i < length; ++i) {
        const unsigned char c = static_cast<unsigned char>(data[i]);
        if (c == '\n') {
            ++result.lines;
        }
        if (is_ascii_space(c)) {
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            ++result.words;
        }
    }

    if (data[length - 1] != '\n') {
        ++result.lines;
    }

    if (!options.search_pattern.empty()) {
        std::string window;
        result.pattern_occurrences = count_pattern_chunk(
            window, data, length, options.search_pattern, options.case_sensitive, true);
    }

    return result;
}

FileAnalysis FileProcessor::analyze_file(
    const FileInfo& file_info,
    const AnalysisOptions& options) {
    std::vector<char> buffer(kDefaultBufferSize);
    return analyze_file(file_info, options, buffer);
}

FileAnalysis FileProcessor::analyze_file(
    const FileInfo& file_info,
    const AnalysisOptions& options,
    std::vector<char>& reusable_buffer) {
    FileAnalysis result;
    result.size_bytes = file_info.size_bytes;

    if (is_known_binary_extension(file_info.extension)) {
        result.is_text = false;
        result.ok = true;
        return result;
    }

    std::ifstream stream(fs::path(file_info.path), std::ios::binary);
    if (!stream.is_open()) {
        result.ok = false;
        result.error_message = "Unable to open file";
        return result;
    }

    if (reusable_buffer.size() < kDefaultBufferSize) {
        reusable_buffer.resize(kDefaultBufferSize);
    }

    bool first_chunk = true;
    bool in_word = false;
    char last_char = '\n';
    std::string pattern_tail;
    if (!options.search_pattern.empty()) {
        pattern_tail.reserve(options.search_pattern.size() * 2);
    }

    while (true) {
        stream.read(reusable_buffer.data(), static_cast<std::streamsize>(reusable_buffer.size()));
        const std::size_t bytes_read = static_cast<std::size_t>(stream.gcount());
        const bool is_eof = stream.eof();

        if (stream.bad()) {
            result.ok = false;
            result.error_message = "I/O error while reading file";
            return result;
        }

        if (first_chunk) {
            first_chunk = false;
            if (bytes_read == 0) {
                // Empty file (0 bytes) with non-binary extension is treated as empty text.
                result.is_text = true;
                result.ok = true;
                return result;
            }
            const std::size_t probe_len = std::min<std::size_t>(bytes_read, 8192);
            if (!is_text_buffer(reusable_buffer.data(), probe_len)) {
                result.is_text = false;
                result.ok = true;
                return result;
            }
            result.is_text = true;
        }

        if (bytes_read > 0) {
            result.chars += bytes_read;
            last_char = reusable_buffer[bytes_read - 1];

            for (std::size_t i = 0; i < bytes_read; ++i) {
                const unsigned char c = static_cast<unsigned char>(reusable_buffer[i]);
                if (c == '\n') {
                    ++result.lines;
                }
                if (is_ascii_space(c)) {
                    in_word = false;
                } else if (!in_word) {
                    in_word = true;
                    ++result.words;
                }
            }
        }

        if (!options.search_pattern.empty()) {
            result.pattern_occurrences += count_pattern_chunk(
                pattern_tail,
                reusable_buffer.data(),
                bytes_read,
                options.search_pattern,
                options.case_sensitive,
                is_eof);
        }

        if (is_eof || bytes_read == 0) {
            break;
        }
    }

    if (result.chars > 0 && last_char != '\n') {
        ++result.lines;
    }

    result.ok = true;
    return result;
}

}  // namespace mfa
