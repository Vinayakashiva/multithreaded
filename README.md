# Multithreaded File Analyzer

A modular, cross-platform C++17 systems application that recursively scans directory trees, classifies text vs. binary files, computes word/line/character statistics and literal pattern occurrences, and compares single-threaded vs. worker-thread-pool execution with reproducible benchmarking.

---

## 1. Project Overview

**Multithreaded File Analyzer** (`file_analyzer`) is designed as a realistic C++17 systems engineering project demonstrating concurrency, thread-pool architecture, synchronization discipline, automated testing with CTest, benchmarking, and empirical bottleneck optimization.

It processes large directory trees under both sequential (`--mode single`) and parallel (`--mode multi`) execution modes, producing **identical, deterministic** analysis reports across all thread counts, and provides an integrated `--mode benchmark` runner that exports CSV scaling metrics.

## 2. Main Objectives

- Build a clean, maintainable C++17 architecture with separated scanning, file processing, thread pooling, coordination, and benchmarking responsibilities.
- Establish a verified single-threaded baseline as the correctness oracle.
- Implement a reusable `ThreadPool` using `std::thread`, `std::mutex`, `std::condition_variable`, and `std::atomic` without global result-mutex contention.
- Benchmark scaling across `1, 2, 4, 8` worker threads on a reproducible multi-hundred-megabyte dataset.
- Identify bottlenecks empirically and validate each optimization with before-and-after measurements.

## 3. Features

### Implemented & Verified
- **Recursive Directory Scanner (`FileScanner`)**: Uses `std::filesystem::recursive_directory_iterator` to collect regular file paths, filenames, normalized lowercase extensions, and byte sizes while safely recording inaccessible entries instead of crashing.
- **Text vs. Binary Classification (`FileProcessor`)**:
  - Rejects known binary extensions (`.exe`, `.dll`, `.png`, `.zip`, `.pdf`, `.bin`, etc.) immediately.
  - Probes the first `8 KiB` of other files for NUL bytes (`\0`) or `> 30%` non-whitespace ASCII control bytes; binary files contribute to `total_files` and `total_bytes` but are excluded from text word/line/character and pattern counts.
- **Documented Text Analysis Rules**:
  - **Words**: Maximal contiguous runs of non-whitespace ASCII bytes (`' '`, `'\t'`, `'\n'`, `'\r'`, `'\v'`, `'\f'`), tracked across streaming chunk boundaries.
  - **Lines**: Count of `'\n'` bytes, plus `1` if a non-empty text file does not end with `'\n'` (empty files report `0` lines).
  - **Characters**: Total byte count in text files.
  - **Pattern Search**: Non-overlapping literal substring search (`--search <pattern>`), case-sensitive by default with optional `-i` / `--ignore-case`, streaming safely across read-buffer boundaries.
- **Single-Threaded & Multithreaded Execution**: `--mode single`, `--mode multi --threads N` (defaulting to `std::thread::hardware_concurrency()` with fallback to `4` if `0`), and `--mode benchmark`.
- **Deterministic Output**: Matching file paths and error records are sorted lexicographically so single-threaded and multithreaded outputs match identically.
- **Reproducible Dataset Generator (`scripts/generate_dataset.py`)**: Creates nested directories of small, medium, and large text and binary files with predictable counts and overwrite protection (`--overwrite`).
- **Automated Test Suite**: 10 CTest targets covering unit tests, concurrency, error handling, and CLI validation.

### Documented for Linux Environments (Not Executed on Windows Host)
- Linux profiling and race-checking workflows (`perf`, `htop`, `valgrind --tool=memcheck`, `valgrind --tool=helgrind`, and `-DENABLE_TSAN=ON`) are documented below and configured in `CMakeLists.txt`, but were not executed directly on the Windows development host.

### Planned Future Improvements
- Parallel directory traversal (producer-consumer scanner + workers) to overlap directory `stat`/enumeration with file reading.
- Memory-mapped I/O (`mmap` / `MapViewOfFile`) backend option for large contiguous text files.
- Regular-expression search mode and JSON report export (`--format json`).

## 4. Technology Stack

| Component | Technology |
|---|---|
| Language | C++17 (`std::filesystem`, `std::string_view`, `std::chrono`) |
| Build & Test | CMake 3.16+, Ninja / Make, CTest |
| Concurrency | `std::thread`, `std::mutex`, `std::condition_variable`, `std::atomic`, `std::future` |
| Dataset Tooling | Python 3 (`scripts/generate_dataset.py`) |
| Profiling / Debug (Linux) | `perf`, `htop`, GDB, Valgrind (`memcheck`, `helgrind`), ThreadSanitizer |

## 5. Architecture Diagram

```text
                       +----------------------+
                       |   CLI / Main (main)  |
                       +----------+-----------+
                                  |
                                  v
                       +----------------------+
                       |  Directory Scanner   |
                       |    (FileScanner)     |
                       +----------+-----------+
                                  |
                     Sorted FileInfo list + LPT order
                                  |
                                  v
            +-------------------------------------------+
            |       ThreadPool & Atomic Work Index      |
            |  (std::mutex + std::condition_variable)   |
            +-----+---------------+---------------+-----+
                  |               |               |
                  v               v               v
           +------------+  +------------+  +------------+
           |  Worker 0  |  |  Worker 1  |  |  Worker N  |
           | Local Buf  |  | Local Buf  |  | Local Buf  |
           | Local Res  |  | Local Res  |  | Local Res  |
           +-----+------+  +-----+------+  +-----+------+
                 |               |               |
                 +---------------+---------------+
                                 |
                                 v
                       +----------------------+
                       |  Result Aggregator   |
                       | merge() + finalize() |
                       +----------+-----------+
                                  |
                                  v
                       +----------------------+
                       |   Final Report / CSV |
                       +----------------------+
```

## 6. Single-Threaded Implementation

In `ExecutionMode::Single` (`src/analyzer.cpp`):
1. `FileScanner::scan()` recursively enumerates all regular files under the root directory and records `scan_seconds`.
2. A single reusable read buffer (`std::vector<char>`) is allocated once.
3. Each file is sequentially analyzed by `FileProcessor::analyze_file()`, accumulating counts directly into `AnalysisResult`.
4. `AnalysisResult::finalize()` sorts `matching_files` and `errors` and records `process_seconds`, `aggregate_seconds`, and `total_seconds`.

This sequential path serves as the exact correctness oracle for multithreaded execution.

## 7. Multithreaded Implementation

In `ExecutionMode::Multi` (`src/analyzer.cpp`):
1. `FileScanner::scan()` collects all `FileInfo` entries.
2. Thread count defaults to `std::thread::hardware_concurrency()` (falling back to `4` if `0`) when `--threads` is omitted.
3. File indices are ordered descending by `size_bytes` (Longest Processing Time first) so large files start immediately rather than creating tail stragglers.
4. `ThreadPool` launches `min(worker_count, file_count)` workers. Each worker owns one thread-local reusable read buffer and one disjoint `AnalysisResult` slot (`worker_results[w]`).
5. Workers claim the next file index via `std::atomic<std::size_t>::fetch_add(1, std::memory_order_relaxed)` until all files are processed.
6. After `pool.wait_idle()`, the coordinator merges the `worker_results` vector sequentially and calls `finalize()`.

## 8. Thread-Pool Explanation

`ThreadPool` (`include/thread_pool.hpp`, `src/thread_pool.cpp`) manages a fixed pool of `std::thread` workers:
- **Work Queue**: `std::queue<std::function<void()>> tasks_` guarded by `queue_mutex_`.
- **Worker Coordination**: Workers block on `work_cv_.wait(...)` until either a task arrives or `stopping_` is set.
- **Completion Barrier**: `wait_idle()` waits on `idle_cv_` until `tasks_.empty() && active_workers_ == 0`.
- **Exception Safety**:
  - `submit()` wraps callables in `std::packaged_task` and propagates exceptions through `std::future<R>`.
  - `enqueue()` catches uncaught exceptions inside `worker_loop()`, stores the first `std::exception_ptr` under `queue_mutex_`, keeps the worker alive, and rethrows it in `wait_idle()`.
- **RAII Shutdown**: `shutdown()` sets `stopping_ = true`, broadcasts `work_cv_.notify_all()`, drains remaining queued tasks, and joins all threads. `~ThreadPool()` calls `shutdown()` automatically.

## 9. Mutex and Atomic Usage

- **`std::mutex` (`queue_mutex_`)**: Protects only the `ThreadPool` task queue, `active_workers_`, `stopping_`, and `first_exception_`. **No mutex is ever acquired during file analysis or result accumulation.**
- **`std::condition_variable` (`work_cv_`, `idle_cv_`)**: Eliminates busy-waiting when workers wait for tasks or the main thread waits for `wait_idle()`.
- **`std::atomic<std::size_t>`**:
  - `ThreadPool::completed_tasks_` tracks completed pool tasks lock-free.
  - `next_index` in `Analyzer::run()` distributes file indices lock-free (`fetch_add(1, std::memory_order_relaxed)`).

## 10. Installation & Prerequisites

- **C++17 Compiler**: GCC 9+ / Clang 10+ / MinGW-w64 GCC / MSVC 2019+
- **CMake**: 3.16+
- **Python 3**: Optional, for `scripts/generate_dataset.py`

On Ubuntu/Debian/Kali:
```bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build python3
```

## 11. Build Instructions

### Standard Build (Linux / macOS / Windows MinGW)
```bash
mkdir build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
```

### Sanitizer Builds (Linux / GCC or Clang)
```bash
# ThreadSanitizer (data-race detection)
cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_TSAN=ON
cmake --build build-tsan -j

# AddressSanitizer + UBSan
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_ASAN=ON
cmake --build build-asan -j
```

## 12. Usage Examples

Generate a 250 MiB benchmark dataset (500 files across nested directories):
```bash
python3 scripts/generate_dataset.py --files 500 --size-mb 250 --output testdata
```

Run single-threaded analysis:
```bash
./build/file_analyzer ./testdata --mode single
./build/file_analyzer ./testdata --mode single --search error
```

Run multithreaded analysis:
```bash
./build/file_analyzer ./testdata --mode multi --threads 4
./build/file_analyzer ./testdata --mode multi --threads 8 --search TODO
```

Run benchmark suite (1, 2, 4, 8 threads) and export CSV:
```bash
./build/file_analyzer ./testdata --mode benchmark --threads-list 1,2,4,8 --runs 5 --warmup 1 --search TODO --output benchmarks/results.csv
```

## 13. Unit Testing Instructions

Run all CTest unit and CLI validation tests:
```bash
ctest --test-dir build --output-on-failure
```

Test targets included:
- `test_word_count`: Empty file, single word, multiline whitespace, >256 KiB chunk-boundary word splitting, binary & NUL-byte rejection.
- `test_pattern_search`: Pattern found/not found, case-insensitive search, non-overlapping counts, >256 KiB chunk-boundary pattern spanning.
- `test_file_scanner`: Empty directory, nested directories, lowercase extension normalization, missing directory exception.
- `test_thread_pool`: Zero-thread rejection, 1,000 concurrent tasks, futures, exception propagation via `submit()` and `enqueue()`, idempotent shutdown.
- `test_analyzer`: End-to-end report accuracy, unreadable/locked file resilience, single-threaded vs. multithreaded equivalence across `0, 1, 2, 4, 8` threads.
- `cli_*` tests: `--help`, `--threads 0` rejection, invalid flags, invalid `--mode`, missing directory.

## 14. Profiling & Concurrency Debugging Instructions (Linux)

Run hardware performance counter summary across 5 runs:
```bash
perf stat -r 5 -d ./build/file_analyzer ./testdata --mode multi --threads 4 --search TODO
```

Record call-graph profile and inspect hotspots:
```bash
perf record -g -- ./build/file_analyzer ./testdata --mode multi --threads 4 --search TODO
perf report
```

Monitor live per-core CPU saturation during large runs:
```bash
htop
```

Memory leak & invalid access check with Valgrind Memcheck:
```bash
valgrind --tool=memcheck --leak-check=full ./build/file_analyzer ./testdata --mode multi --threads 4 --search TODO
```

Data-race & lock-order check with Valgrind Helgrind:
```bash
valgrind --tool=helgrind ./build/file_analyzer ./testdata --mode multi --threads 4 --search TODO
```

ThreadSanitizer check:
```bash
ctest --test-dir build-tsan --output-on-failure
./build-tsan/file_analyzer ./testdata --mode multi --threads 8 --search TODO
```

Debugging with GDB:
```bash
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug -j
gdb --args ./build-debug/file_analyzer ./testdata --mode multi --threads 4 --search TODO
```

## 15. Benchmarking Methodology

- **Test Host**: Windows (MinGW-w64 GCC 16.2.0 `-O3` Release build via CMake/Ninja), AMD Ryzen 7 250 (8 physical cores, 16 logical processors).
- **Dataset**: Generated by `scripts/generate_dataset.py --files 500 --size-mb 250 --seed 42` (`500` total files: `475` text, `25` binary; `262,164,316` bytes / `250.02 MiB`; `35,306,008` words; `2,942,238` lines; `212` occurrences of `"TODO"` across `106` files).
- **Protocol**: `1` warmup run to stabilize the OS page cache, followed by `5` measured iterations per thread count (`1, 2, 4, 8`), reporting the **median** for `Total(s)`, `Scan(s)`, `Process(s)`, and `Aggreg(s)`, and verifying identical output counts across all runs.

## 16. Actual Benchmark Results

Measured final results saved in [benchmarks/results.csv](file:///c:/Users/Admin/PycharmProjects/multithreaded/benchmarks/results.csv) (`--search TODO`):

| Threads | Total (s) | Scan (s) | Process (s) | Aggregate (s) | Files/sec | Throughput (MB/s) | Speedup vs 1T |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 0.552153 | 0.083351 | 0.468785 | 0.000013 | 905.55 | 452.81 | 1.00x |
| 2 | 0.316363 | 0.079450 | 0.236873 | 0.000047 | 1580.46 | 790.29 | 1.75x |
| 4 | 0.202149 | 0.074719 | 0.126815 | 0.000042 | 2473.42 | 1236.81 | 2.73x |
| 8 | 0.135067 | 0.073117 | 0.063668 | 0.000049 | 3701.88 | 1851.08 | 4.09x |

Additional 1–16 thread run without `--search`:
- `Process(s)` scaled from `0.427405 s` (1T) -> `0.218741 s` (2T) -> `0.114376 s` (4T) -> `0.059728 s` (8T) -> `0.043562 s` (16T SMT), while `Scan(s)` remained roughly constant at `0.069–0.081 s`.

## 17. Bottleneck Identification

Analyzing the Stage 3 baseline (`1.236329 s` at 1 thread, `0.226627 s` at 8 threads) exposed four real bottlenecks:
1. **Full-chunk copying in pattern search**: `count_pattern_chunk` appended every `64 KiB` read chunk into a `std::string` window and erased processed prefixes, copying ~250 MiB of text an extra time per run.
2. **Per-byte `std::isspace()` overhead**: Calling C-locale `std::isspace` ~247 million times per run added substantial per-character branch/call overhead.
3. **Per-file heap buffer allocation & queue tasks**: Submitting 500 separate `ThreadPool` tasks with per-task `64 KiB` `std::vector<char>` allocations added avoidable allocator and synchronization work.
4. **Serial directory scan & skewed file sizes (Amdahl's Law)**: At 8 threads, serial `FileScanner::scan()` (`~0.073 s`) accounts for >50% of total wall-clock time; additionally, naive static batching (`batch_size = 16`) caused tail-latency stragglers when large (~2 MiB) files clustered in one batch.

## 18. Optimization Techniques (One Factor at a Time)

1. **Optimization 1a — Static Batching (`batch_size = 16`) + Per-Worker Buffer/Result Reuse** *(Rejected)*:
   - Grouping 16 files per atomic fetch caused straggler imbalance on skewed file sizes, *slowing down* 4T (`0.353s -> 0.417s`) and 8T (`0.226s -> 0.289s`).
2. **Optimization 1b — LPT Scheduling + Unit Work-Stealing + Per-Worker Buffer/Result Reuse** *(Kept)*:
   - Sorted dispatch indices descending by `size_bytes`, kept `batch_size = 1` via `std::atomic<std::size_t>`, and gave each worker one reusable read buffer and one disjoint `AnalysisResult` slot.
3. **Optimization 2 — `constexpr` ASCII Whitespace Table + Zero-Copy Streaming Pattern Search** *(Kept)*:
   - Replaced `std::isspace()` with a 256-byte `constexpr` lookup table and replaced the `64 KiB` `pattern_window` copy/erase with in-place `std::string_view` scanning plus a tiny `< pattern.size()` boundary tail.
4. **Optimization 3 — Read Buffer Sizing (`64 KiB -> 256 KiB`)** *(Kept)*:
   - Reduced `std::ifstream::read` call frequency by 4x on larger files, further reducing 8-thread `Process(s)` from `0.068759 s` to `0.063668 s`.

## 19. Before-and-After Performance Comparison

All measurements use the exact same 250.02 MiB (`500` files) dataset with `--search TODO` (median of 5 iterations after 1 warmup):

| Configuration | Stage 3 Baseline | After Opt 1b (LPT + Reuse) | After Opt 2 (Table + Zero-Copy) | After Opt 3 (256 KiB Buf) | Total Improvement |
|---|---:|---:|---:|---:|---:|
| **1 Thread** | 1.236329 s (202.23 MB/s) | 1.076948 s (232.16 MB/s) | 0.530399 s (471.38 MB/s) | 0.552153 s (452.81 MB/s) | **2.24x faster** |
| **2 Threads** | 0.646129 s (386.95 MB/s) | 0.625532 s (399.69 MB/s) | 0.322434 s (775.41 MB/s) | 0.316363 s (790.29 MB/s) | **2.04x faster** |
| **4 Threads** | 0.353175 s (707.92 MB/s) | 0.348527 s (717.36 MB/s) | 0.198837 s (1257.41 MB/s) | 0.202149 s (1236.81 MB/s) | **1.75x faster** |
| **8 Threads** | 0.226627 s (1103.22 MB/s) | 0.222019 s (1126.12 MB/s) | 0.142669 s (1752.45 MB/s) | 0.135067 s (1851.08 MB/s) | **1.68x faster** |

Comparing the Stage 3 single-threaded baseline (`1.236329 s`, `202.23 MB/s`) to the optimized 8-threaded execution (`0.135067 s`, `1851.08 MB/s`) yields a **9.15x end-to-end speedup**.

## 20. Limitations and Future Improvements

- **CPU vs. Disk I/O Bound Behavior**: Warm-cache runs reflect CPU + OS page-cache memory bandwidth; on cold caches or spinning HDDs, disk seek/read latency dominates and extra threads beyond storage queue depth yield little or negative speedup.
- **Serial Directory Scan**: `FileScanner::scan()` is single-threaded (`~73 ms` for 500 files on Windows NTFS), capping end-to-end speedup per Amdahl's Law.
- **ASCII Whitespace & Byte Character Counts**: Word splitting uses ASCII whitespace and character count reports raw byte count rather than Unicode grapheme clusters.
- **Future Work**: Parallel directory traversal, memory-mapped reading for large files, and SIMD newline/whitespace scanning (AVX2/NEON).
