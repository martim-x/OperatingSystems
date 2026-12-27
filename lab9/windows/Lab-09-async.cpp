#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <cstddef>
#include <utility>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr DWORD BLOCK_SIZE = 64u * 1024u;

class Handle {
    HANDLE value_ = INVALID_HANDLE_VALUE;
public:
    Handle() = default;
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(other.value_) { other.value_ = INVALID_HANDLE_VALUE; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) { reset(); value_ = other.value_; other.value_ = INVALID_HANDLE_VALUE; }
        return *this;
    }
    bool valid() const { return value_ != nullptr && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return value_; }
    void reset() { if (valid()) CloseHandle(value_); value_ = INVALID_HANDLE_VALUE; }
};

// The control handler runs on a separate system thread. It only signals; it
// never closes a file or touches a live buffer/OVERLAPPED structure.
std::atomic<HANDLE> stopEvent{nullptr};
BOOL WINAPI controlHandler(DWORD type) {
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT) return FALSE;
    HANDLE event = stopEvent.load();
    if (event != nullptr) SetEvent(event);
    return TRUE;
}

void output(const std::wstring& text) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(out, &mode)) {
        (void)WriteConsoleW(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        return;
    }
    const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return;
    std::string utf8(static_cast<std::size_t>(count), '\0');
    (void)WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), count, nullptr, nullptr);
    (void)WriteFile(out, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
}

std::wstring errorText(const wchar_t* operation, DWORD error) {
    return std::wstring(operation) + L" (Win32 error " + std::to_wstring(error) + L")";
}

struct FileSpec { std::wstring name; std::uint64_t size; };
struct Options { fs::path source, destination; std::size_t workers = 4; DWORD delayMs = 0; };

struct Statistics {
    std::uint64_t total = 0, copied = 0;
    std::size_t files = 0, attempted = 0, started = 0, completed = 0, partial = 0, failed = 0, active = 0, peak = 0;
    bool stopped = false, done = false;
    std::wstring activeFiles;
    std::vector<std::wstring> lines;
};

// A separate scheduler thread owns every handle and buffer. The main thread
// only renders snapshots delivered by this event and never waits on disk I/O.
struct Progress {
    std::mutex mutex;
    Statistics stats;
    Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    template<class F> void update(F&& f) {
        { std::lock_guard<std::mutex> guard(mutex); f(stats); }
        SetEvent(event.get());
    }
    Statistics take() {
        std::lock_guard<std::mutex> guard(mutex);
        Statistics snapshot = stats;
        stats.lines.clear();
        return snapshot;
    }
};

enum class Stage { Read, Write, Delay };
struct FileCopy {
    FileSpec spec;
    Handle source, destination, event;
    // Each concurrent file has its own fixed 64 KiB buffer and event.
    std::array<char, BLOCK_SIZE> buffer{};
    OVERLAPPED ov{};
    Stage stage = Stage::Read;
    bool pending = false, cancelRead = false;
    std::uint64_t committed = 0;
    DWORD blockSize = 0, blockWritten = 0;
    Clock::time_point due{};

    explicit FileCopy(FileSpec file) : spec(std::move(file)) {}
    ~FileCopy() {
        // Defensive exception path: never free an OVERLAPPED/buffer while
        // the kernel holds it. Preserve only the last confirmed prefix.
        if (pending) {
            HANDLE h = stage == Stage::Read ? source.get() : destination.get();
            (void)CancelIoEx(h, &ov);
            DWORD ignored = 0;
            (void)GetOverlappedResult(h, &ov, &ignored, TRUE);
            pending = false;
        }
        if (destination.valid()) {
            LARGE_INTEGER end{}; end.QuadPart = static_cast<LONGLONG>(committed);
            (void)SetFilePointerEx(destination.get(), end, nullptr, FILE_BEGIN);
            (void)SetEndOfFile(destination.get());
            (void)FlushFileBuffers(destination.get());
        }
    }
};

bool stopped() { return WaitForSingleObject(stopEvent.load(), 0) == WAIT_OBJECT_0; }

void initializeOverlapped(FileCopy& file, std::uint64_t offset) {
    ResetEvent(file.event.get());
    file.ov = {};
    file.ov.hEvent = file.event.get();
    file.ov.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFull);
    file.ov.OffsetHigh = static_cast<DWORD>(offset >> 32u);
}

DWORD beginRead(FileCopy& file) {
    file.stage = Stage::Read;
    file.blockSize = 0; file.blockWritten = 0;
    const DWORD count = static_cast<DWORD>(std::min<std::uint64_t>(BLOCK_SIZE, file.spec.size - file.committed));
    initializeOverlapped(file, file.committed);
    if (!ReadFile(file.source.get(), file.buffer.data(), count, nullptr, &file.ov)) {
        const DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING) return error;
    }
    file.pending = true;
    return ERROR_SUCCESS;
}

DWORD beginWrite(FileCopy& file) {
    file.stage = Stage::Write;
    initializeOverlapped(file, file.committed);
    if (!WriteFile(file.destination.get(), file.buffer.data() + file.blockWritten,
                   file.blockSize - file.blockWritten, nullptr, &file.ov)) {
        const DWORD error = GetLastError();
        if (error != ERROR_IO_PENDING) return error;
    }
    file.pending = true;
    return ERROR_SUCCESS;
}

// Called only after the file's last overlapped operation is fully observed.
// A failed/short/aborted write cannot leave an unverified tail in the file.
void finishFile(FileCopy& file, Progress& progress, bool failed, std::wstring reason = {}) {
    LARGE_INTEGER end{}; end.QuadPart = static_cast<LONGLONG>(file.committed);
    if (!SetFilePointerEx(file.destination.get(), end, nullptr, FILE_BEGIN) || !SetEndOfFile(file.destination.get())) {
        failed = true; reason = errorText(L"truncate to confirmed prefix", GetLastError());
    }
    if (!FlushFileBuffers(file.destination.get())) {
        failed = true; reason = errorText(L"FlushFileBuffers", GetLastError());
    }
    file.destination.reset(); file.source.reset();
    progress.update([&](Statistics& stat) {
        if (failed) ++stat.failed;
        else if (file.committed == file.spec.size) ++stat.completed;
        else ++stat.partial;
        --stat.active; stat.activeFiles.clear();
        const std::wstring status = failed ? L"ERROR" : file.committed == file.spec.size ? L"DONE" : L"PARTIAL";
        stat.lines.push_back(status + L"  " + file.spec.name + L"  " + std::to_wstring(file.committed) +
            L" / " + std::to_wstring(file.spec.size) + L" bytes" + (reason.empty() ? L"" : L"  " + reason));
    });
}

std::unique_ptr<FileCopy> openFile(const Options& options, const FileSpec& spec, Progress& progress) {
    auto file = std::make_unique<FileCopy>(spec);
    auto fail = [&](const std::wstring& reason) {
        progress.update([&](Statistics& stat) { ++stat.failed; stat.lines.push_back(L"ERROR  " + spec.name + L"  " + reason); });
    };
    file->source = Handle(CreateFileW((options.source / spec.name).c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file->source.valid()) { fail(errorText(L"open source", GetLastError())); return nullptr; }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file->source.get(), &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        fail(L"source is not a regular file"); return nullptr;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file->source.get(), &size) || size.QuadPart < 0 || static_cast<std::uint64_t>(size.QuadPart) != spec.size) {
        fail(L"source size changed or unavailable"); return nullptr;
    }
    file->event = Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!file->event.valid()) { fail(errorText(L"CreateEvent", GetLastError())); return nullptr; }
    // CREATE_NEW is atomic: even a concurrent creator cannot be overwritten.
    file->destination = Handle(CreateFileW((options.destination / spec.name).c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file->destination.valid()) { fail(errorText(L"create destination (existing files are preserved)", GetLastError())); return nullptr; }
    progress.update([&](Statistics& stat) {
        ++stat.started; ++stat.active; stat.activeFiles.clear(); stat.peak = std::max(stat.peak, stat.active);
        stat.lines.push_back(L"START " + spec.name + L"  " + std::to_wstring(spec.size) + L" bytes; active=" + std::to_wstring(stat.active));
    });
    return file;
}

void scheduler(const Options& options, const std::vector<FileSpec>& files, Progress& progress) {
    std::vector<std::unique_ptr<FileCopy>> active;
    std::size_t next = 0;
    bool stopping = false;
    auto noticeStop = [&]() {
        if (stopping || !stopped()) return;
        stopping = true;
        progress.update([](Statistics& stat) { stat.stopped = true; stat.lines.push_back(L"STOP  Ctrl+C / Ctrl+Break: stop scheduling; drain writes, cancel reads."); });
        for (auto& f : active) if (f->pending && f->stage == Stage::Read) {
            f->cancelRead = true;
            // ERROR_NOT_FOUND means it already completed; the event still
            // provides its result. Do not start a write after stopping.
            (void)CancelIoEx(f->source.get(), &f->ov);
        }
    };
    auto finishAt = [&](std::size_t index, bool failed, const std::wstring& why = {}) {
        finishFile(*active[index], progress, failed, why);
        active.erase(active.begin() + static_cast<std::ptrdiff_t>(index));
    };
    auto showActive = [&]() {
        std::wstring names;
        for (const auto& f : active) {
            if (!names.empty()) names += L"; ";
            names += f->spec.name + L":" + std::to_wstring(f->committed / 1024u) + L"KiB";
        }
        progress.update([&](Statistics& stat) { stat.activeFiles = names; });
    };
    try {
        while (true) {
            noticeStop();
            while (!stopping && next < files.size() && active.size() < options.workers) {
                noticeStop(); if (stopping) break;
                progress.update([](Statistics& stat) { ++stat.attempted; });
                auto f = openFile(options, files[next++], progress);
                if (!f) continue;
                if (f->spec.size == 0) { finishFile(*f, progress, false); continue; }
                const DWORD err = beginRead(*f);
                if (err != ERROR_SUCCESS) { finishFile(*f, progress, true, errorText(L"ReadFile", err)); continue; }
                active.push_back(std::move(f));
            }
            for (std::size_t i = 0; i < active.size();) {
                auto& f = *active[i];
                if (f.stage == Stage::Delay && !f.pending) {
                    if (stopping) { finishAt(i, false); continue; }
                    if (Clock::now() >= f.due) {
                        const DWORD err = beginRead(f);
                        if (err != ERROR_SUCCESS) { finishAt(i, true, errorText(L"ReadFile", err)); continue; }
                    }
                }
                ++i;
            }
            showActive();
            if (active.empty()) { if (stopping || next == files.size()) break; else continue; }
            // Wait on all overlapped events at once, not on any individual file.
            std::vector<HANDLE> events; std::vector<std::size_t> indices;
            if (!stopping) events.push_back(stopEvent.load());
            DWORD timeout = INFINITE;
            for (std::size_t i = 0; i < active.size(); ++i) {
                auto& f = *active[i];
                if (f.pending) { events.push_back(f.event.get()); indices.push_back(i); }
                else if (f.stage == Stage::Delay) {
                    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(f.due - Clock::now()).count();
                    const DWORD wait = ms <= 0 ? 0u : static_cast<DWORD>(ms + 1);
                    timeout = std::min(timeout, wait);
                }
            }
            const bool hadStop = !stopping;
            DWORD result = WaitForMultipleObjects(static_cast<DWORD>(events.size()), events.data(), FALSE, timeout);
            if (result == WAIT_TIMEOUT) continue;
            if (result == WAIT_FAILED) throw std::runtime_error("WaitForMultipleObjects failed");
            if (hadStop && result == WAIT_OBJECT_0) { noticeStop(); continue; }
            const std::size_t slot = static_cast<std::size_t>(result - WAIT_OBJECT_0) - (hadStop ? 1u : 0u);
            if (slot >= indices.size()) throw std::runtime_error("invalid event index");
            const std::size_t index = indices[slot]; auto& f = *active[index];
            HANDLE h = f.stage == Stage::Read ? f.source.get() : f.destination.get();
            DWORD count = 0;
            const BOOL ok = GetOverlappedResult(h, &f.ov, &count, FALSE);
            const DWORD err = ok ? ERROR_SUCCESS : GetLastError();
            if (err == ERROR_IO_INCOMPLETE) continue;
            f.pending = false;
            noticeStop();
            if (!ok) {
                if (stopping && f.stage == Stage::Read && f.cancelRead && err == ERROR_OPERATION_ABORTED) finishAt(index, false);
                else finishAt(index, true, errorText(L"GetOverlappedResult", err));
                continue;
            }
            if (f.stage == Stage::Read) {
                if (stopping) { finishAt(index, false); continue; }
                if (!count || count > BLOCK_SIZE || count > f.spec.size - f.committed) { finishAt(index, true, L"unexpected source read length"); continue; }
                f.blockSize = count; f.blockWritten = 0;
                const DWORD e = beginWrite(f);
                if (e != ERROR_SUCCESS) finishAt(index, true, errorText(L"WriteFile", e));
            } else {
                if (!count || count > f.blockSize - f.blockWritten) { finishAt(index, true, L"unexpected destination write length"); continue; }
                f.committed += count; f.blockWritten += count;
                progress.update([&](Statistics& stat) { stat.copied += count; stat.activeFiles.clear(); });
                if (f.committed == f.spec.size || stopping) { finishAt(index, false); continue; }
                if (f.blockWritten < f.blockSize) {
                    // A successful short write is continued at its exact byte offset.
                    const DWORD e = beginWrite(f);
                    if (e != ERROR_SUCCESS) finishAt(index, true, errorText(L"WriteFile", e));
                } else if (options.delayMs != 0) {
                    f.stage = Stage::Delay; f.due = Clock::now() + std::chrono::milliseconds(options.delayMs);
                } else {
                    const DWORD e = beginRead(f);
                    if (e != ERROR_SUCCESS) finishAt(index, true, errorText(L"ReadFile", e));
                }
            }
        }
    } catch (const std::exception&) {
        // The defensive destructor drains outstanding I/O before releasing its
        // data; never report an incomplete run as success.
        active.clear();
        progress.update([](Statistics& stat) { ++stat.failed; stat.active = 0; stat.lines.push_back(L"ERROR scheduler aborted; retained confirmed prefixes."); });
    }
    progress.update([](Statistics& stat) { stat.activeFiles.clear(); stat.done = true; });
}

std::wstring progressLine(const Statistics& stat) {
    const double ratio = stat.total ? static_cast<double>(stat.copied) / static_cast<double>(stat.total) : (stat.done && !stat.failed ? 1.0 : 0.0);
    const std::size_t filled = static_cast<std::size_t>(std::min(1.0, ratio) * 30.0);
    std::wostringstream line;
    line << L"PROGRESS [" << std::wstring(filled, L'#') << std::wstring(30 - filled, L'-') << L"] "
         << std::fixed << std::setprecision(1) << ratio * 100.0 << L"%  " << stat.copied << L"/" << stat.total
         << L" B  active=" << stat.active << L" done=" << stat.completed << L"/" << stat.files;
    if (!stat.activeFiles.empty()) line << L"  " << stat.activeFiles;
    return line.str();
}

bool parseOptions(int argc, wchar_t* argv[], Options& options) {
    if (argc < 3) return false;
    options.source = argv[1]; options.destination = argv[2];
    for (int i = 3; i < argc; ++i) {
        const std::wstring flag = argv[i];
        if ((flag != L"--workers" && flag != L"--delay-ms") || i + 1 >= argc) return false;
        const std::wstring value = argv[++i];
        if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
        unsigned long parsed = 0;
        try { parsed = std::stoul(value); } catch (const std::exception&) { return false; }
        if (flag == L"--workers") { if (parsed < 3 || parsed > 5) return false; options.workers = parsed; }
        else { if (parsed > 1000) return false; options.delayMs = parsed; }
    }
    return true;
}

bool collect(const Options& options, std::vector<FileSpec>& files, std::uint64_t& total) {
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((options.source / L"*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) return true;
        output(L"ERROR " + errorText(L"enumerate source", error) + L"\n"); return false;
    }
    bool valid = true;
    do {
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const std::uint64_t size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32u) | data.nFileSizeLow;
        if (size > std::numeric_limits<std::uint64_t>::max() - total || size > static_cast<std::uint64_t>(std::numeric_limits<LONGLONG>::max())) { valid = false; break; }
        total += size; files.push_back({data.cFileName, size});
    } while (FindNextFileW(find, &data));
    const DWORD end = GetLastError(); FindClose(find);
    if (!valid || end != ERROR_NO_MORE_FILES) { output(L"ERROR source enumeration incomplete.\n"); return false; }
    std::sort(files.begin(), files.end(), [](const FileSpec& a, const FileSpec& b) { return a.name < b.name; });
    return true;
}

int wmain(int argc, wchar_t* argv[]) {
    Options options;
    if (!parseOptions(argc, argv, options)) {
        output(L"Usage: Lab-09-async.exe <source-dir> <destination-dir> [--workers 3..5] [--delay-ms 0..1000]\n"); return 1;
    }
    std::error_code ec;
    if (!fs::is_directory(options.source, ec) || ec) { output(L"ERROR source directory does not exist or is unreadable.\n"); return 1; }
    if (!fs::exists(options.destination, ec) && !ec) (void)fs::create_directories(options.destination, ec);
    if (ec || !fs::is_directory(options.destination, ec) || ec) { output(L"ERROR cannot create/open destination directory.\n"); return 1; }
    if (fs::equivalent(options.source, options.destination, ec) || ec) { output(L"ERROR source and destination must be different accessible directories.\n"); return 1; }
    std::vector<FileSpec> files; std::uint64_t total = 0;
    if (!collect(options, files, total)) return 1;
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr)); Progress progress;
    if (!stop.valid() || !progress.event.valid()) { output(L"ERROR event creation failed.\n"); return 1; }
    stopEvent.store(stop.get());
    if (!SetConsoleCtrlHandler(controlHandler, TRUE)) { output(L"ERROR console handler registration failed.\n"); stopEvent.store(nullptr); return 1; }
    // A parent may have disabled Ctrl+C for its children. Register before enabling it.
    if (!SetConsoleCtrlHandler(nullptr, FALSE)) {
        SetConsoleCtrlHandler(controlHandler, FALSE);
        stopEvent.store(nullptr);
        output(L"ERROR cannot enable Ctrl+C.\n");
        return 1;
    }
    progress.stats.files = files.size(); progress.stats.total = total;
    output(L"Overlapped I/O | 64 KiB blocks | workers=" + std::to_wstring(options.workers) + L" | files=" + std::to_wstring(files.size()) +
           L" | Ctrl+C saves confirmed prefixes\n");
    std::thread worker(scheduler, std::cref(options), std::cref(files), std::ref(progress));
    auto last = Clock::now() - std::chrono::milliseconds(100);
    Statistics stat;
    do {
        (void)WaitForSingleObject(progress.event.get(), 100);
        stat = progress.take();
        for (const auto& line : stat.lines) output(line + L"\n");
        if (stat.done || Clock::now() - last >= std::chrono::milliseconds(100)) { output(progressLine(stat) + L"\n"); last = Clock::now(); }
    } while (!stat.done);
    worker.join();
    (void)SetConsoleCtrlHandler(controlHandler, FALSE); stopEvent.store(nullptr);
    output(L"SUMMARY completed=" + std::to_wstring(stat.completed) + L" partial=" + std::to_wstring(stat.partial) +
        L" failed=" + std::to_wstring(stat.failed) + L" not_started=" + std::to_wstring(stat.files - stat.attempted) +
        L" peak_concurrency=" + std::to_wstring(stat.peak) + L" bytes=" + std::to_wstring(stat.copied) + L"\n");
    return stat.stopped ? 130 : stat.failed ? 2 : 0;
}
