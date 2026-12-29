#define _GNU_SOURCE 1
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <iostream>

const char* FileType(unsigned mode) {
    if (S_ISREG(mode)) return "regular file";
    if (S_ISDIR(mode)) return "directory";
    if (S_ISLNK(mode)) return "symbolic link";
    if (S_ISFIFO(mode)) return "FIFO";
    if (S_ISSOCK(mode)) return "socket";
    if (S_ISBLK(mode)) return "block device";
    if (S_ISCHR(mode)) return "character device";
    return "unknown";
}
void PrintTime(const char* label, const statx_timestamp& stamp, bool available) {
    std::cout << label << ": ";
    if (!available) { std::cout << "not available\n"; return; }
    time_t sec = static_cast<time_t>(stamp.tv_sec);
    tm date{};
    char text[64];
    if (localtime_r(&sec, &date) && strftime(text, sizeof text, "%F %T %z", &date))
        std::cout << text << "\n";
    else std::cout << "not representable\n";
}
bool PrintInfo(const char* fileName) {
    if (!fileName || !*fileName) { std::cerr << "Empty path\n"; return false; }
    struct statx info{};
    if (statx(AT_FDCWD, fileName, AT_SYMLINK_NOFOLLOW,
              STATX_BASIC_STATS | STATX_BTIME, &info) == -1) {
        perror("statx"); return false;
    }
    const double size = static_cast<double>(info.stx_size);
    std::cout << "Name: " << fileName << '\n'
              << "Size: " << info.stx_size << " B; "
              << size / 1024 << " KiB; " << size / (1024*1024) << " MiB; "
              << size / 1000 << " KB; " << size / 1000000 << " MB\n"
              << "Type: " << FileType(info.stx_mode) << '\n';
    PrintTime("Created", info.stx_btime, info.stx_mask & STATX_BTIME);
    PrintTime("Accessed", info.stx_atime, info.stx_mask & STATX_ATIME);
    PrintTime("Modified", info.stx_mtime, info.stx_mask & STATX_MTIME);
    return true;
}
// Validate UTF-8 / printable text without printing partial binary data.
int IsText(FILE* stream) {
    mbstate_t state{};
    int ch;
    while ((ch = fgetc(stream)) != EOF) {
        char byte = static_cast<char>(ch);
        wchar_t wc{};
        auto result = mbrtowc(&wc, &byte, 1, &state);
        if (result == static_cast<size_t>(-1) || result == 0) return 0;
        if (result == static_cast<size_t>(-2)) continue;
        if (iswcntrl(wc) && wc != L'\n' && wc != L'\r' &&
            wc != L'\t' && wc != L'\f' && wc != L'\v') return 0;
    }
    if (ferror(stream)) return -1;
    return mbsinit(&state) ? 1 : 0;
}
bool PrintText(const char* fileName) {
    if (!fileName || !*fileName) return false;
    int fd = open(fileName, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd == -1) { perror("open"); return false; }
    struct stat info{};
    if (fstat(fd, &info) == -1) { perror("fstat"); close(fd); return false; }
    if (!S_ISREG(info.st_mode)) {
        std::cerr << "Not a regular file; text output skipped.\n";
        close(fd); return false;
    }
    FILE* stream = fdopen(fd, "rb");
    if (!stream) { perror("fdopen"); close(fd); return false; }
    int result = IsText(stream);
    bool ok = true;
    if (result < 0) { perror("read"); ok = false; }
    else if (!result) std::cout << "Not a UTF-8 text file; output skipped.\n";
    else if (fseek(stream, 0, SEEK_SET) != 0) { perror("fseek"); ok = false; }
    else {
        std::cout << "Text:\n" << std::flush;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, stream)) != 0) {
            if (fwrite(buf, 1, n, stdout) != n) { perror("write"); ok = false; break; }
        }
        if (ferror(stream)) { perror("read"); ok = false; }
        if (fflush(stdout) != 0) { perror("fflush"); ok = false; }
    }
    if (fclose(stream) != 0) { perror("fclose"); ok = false; }
    return ok;
}
int main(int argc, char** argv) {
    if (argc != 2 || !*argv[1]) {
        std::cerr << "Usage: " << argv[0] << " FILE\n"; return 2;
    }
    if (!setlocale(LC_CTYPE, "C.UTF-8")) {
        std::cerr << "C.UTF-8 locale unavailable\n"; return 1;
    }
    return PrintInfo(argv[1]) && PrintText(argv[1]) ? 0 : 1;
}
