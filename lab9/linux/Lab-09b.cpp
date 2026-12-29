#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

// The process owns the file descriptor and dynamically allocated data buffers.
int g_file = -1;
std::vector<std::string> g_rows;
std::string g_buffer;
std::vector<char> g_io;

bool Valid(int fd) { return g_file >= 0 && fd == g_file; }
bool Error(const char* message) {
    std::cerr << "ERROR: " << message << '\n'; return false;
}
bool ReadAll(int fd, std::string& data) {
    data.clear();
    for (;;) {
        ssize_t n = read(fd, g_io.data(), g_io.size());
        if (n > 0) data.append(g_io.data(), static_cast<size_t>(n));
        else if (n == 0) return true;
        else if (errno != EINTR) { perror("read"); return false; }
    }
}
std::vector<std::string> SplitRows(const std::string& data) {
    std::vector<std::string> rows;
    size_t start = 0;
    while (start < data.size()) {
        auto end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        auto row = data.substr(start, end - start);
        if (!row.empty() && row.back() == '\r') row.pop_back();
        rows.push_back(std::move(row));
        start = end + 1;
    }
    return rows;
}
bool WriteAll(int fd, const std::string& data) {
    if (lseek(fd, 0, SEEK_SET) == -1) { perror("lseek"); return false; }
    size_t done = 0;
    while (done < data.size()) {
        ssize_t n = write(fd, data.data()+done, data.size()-done);
        if (n > 0) done += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else { if (!n) errno = EIO; perror("write"); return false; }
    }
    if (ftruncate(fd, static_cast<off_t>(data.size())) == -1) {
        perror("ftruncate"); return false;
    }
    if (fsync(fd) == -1) { perror("fsync"); return false; }
    return true;
}
bool Persist(int fd, std::vector<std::string> rows) {
    std::string data;
    for (const auto& row : rows) { data += row; data += '\n'; }
    if (!WriteAll(fd, data)) {
        if (!WriteAll(fd, g_buffer)) {
            Error("Restoration failed; file may be incomplete");
            close(g_file); g_file = -1;
            std::vector<std::string>().swap(g_rows);
            std::string().swap(g_buffer); std::vector<char>().swap(g_io);
        }
        return false;
    }
    g_rows.swap(rows);
    g_buffer.swap(data);
    return true;
}
bool OpenFile(const char* path) {
    if (g_file >= 0) return Error("Close the current file first");
    if (!path || !*path) return Error("Empty path");
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) { perror("open"); return false; }
    struct stat st{};
    if (fstat(fd, &st) == -1) { perror("fstat"); close(fd); return false; }
    if (!S_ISREG(st.st_mode)) { close(fd); return Error("Not a regular file"); }
    // Allocate and populate global buffers before exposing the descriptor.
    try {
        g_buffer.reserve(4096);
        g_io.resize(4096);
        if (!ReadAll(fd, g_buffer)) {
            close(fd); std::string().swap(g_buffer); std::vector<char>().swap(g_io); return false;
        }
        if (g_buffer.find('\0') != std::string::npos) {
            close(fd); std::string().swap(g_buffer); std::vector<char>().swap(g_io); return Error("Not a text file");
        }
        g_rows = SplitRows(g_buffer);
        g_file = fd;
    } catch (...) {
        close(fd); std::vector<std::string>().swap(g_rows);
        std::string().swap(g_buffer); std::vector<char>().swap(g_io); return Error("Cannot allocate buffers");
    }
    std::cout << "Opened: fd=" << g_file << ", rows=" << g_rows.size() << '\n';
    return true;
}
// pos=0 is the beginning, pos=-1 is the end; positive values are one-based.
bool Index(int pos, bool insert, size_t& index) {
    size_t n = g_rows.size();
    if (!insert && n == 0) return Error("File contains no rows");
    if (pos == 0) index = 0;
    else if (pos == -1) index = insert ? n : n-1;
    else if (pos > 0) index = static_cast<size_t>(pos - 1);
    else return Error("Invalid position");
    if (insert ? index > n : index >= n) return Error("Position out of range");
    return true;
}
bool AddRow(int fd, const char* row, int pos) {
    if (!Valid(fd)) return Error("No valid open file");
    if (!row || strchr(row,'\n') || strchr(row,'\r')) return Error("Invalid row");
    size_t i;
    if (!Index(pos, true, i)) return false;
    auto rows = g_rows;
    rows.insert(rows.begin()+i, row);
    if (!Persist(fd, std::move(rows))) return false;
    std::cout << "Added row " << i+1 << '\n'; return true;
}
bool RemRow(int fd, int pos) {
    if (!Valid(fd)) return Error("No valid open file");
    size_t i;
    if (!Index(pos, false, i)) return false;
    auto rows = g_rows;
    rows.erase(rows.begin()+i);
    if (!Persist(fd, std::move(rows))) return false;
    std::cout << "Removed row " << i+1 << '\n'; return true;
}
bool PrintRow(int fd, int pos) {
    if (!Valid(fd)) return Error("No valid open file");
    size_t i;
    if (!Index(pos, false, i)) return false;
    std::cout << i+1 << ": " << g_rows[i] << '\n'; return true;
}
bool PrintRows(int fd) {
    if (!Valid(fd)) return Error("No valid open file");
    if (g_rows.empty()) std::cout << "(empty)\n";
    for (size_t i=0; i<g_rows.size(); ++i)
        std::cout << i+1 << ": " << g_rows[i] << '\n';
    return true;
}
bool CloseFile(int fd) {
    if (!Valid(fd)) return Error("No valid open file");
    int rc = close(g_file);
    g_file = -1;
    std::vector<std::string>().swap(g_rows);
    std::string().swap(g_buffer); std::vector<char>().swap(g_io);
    if (rc == -1) { perror("close"); return false; }
    std::cout << "Closed: fd=-1, buffers released\n"; return true;
}
bool ReadInt(const char* prompt, int& number) {
    std::cout << prompt << std::flush;
    std::string s;
    if (!std::getline(std::cin,s)) return false;
    auto r=std::from_chars(s.data(),s.data()+s.size(),number);
    if (r.ec!=std::errc{} || r.ptr!=s.data()+s.size()) return Error("Enter an integer");
    return true;
}
int main() {
    std::cout << "PID=" << getpid() << '\n';
    for (;;) {
        std::cout << "\n1 Open  2 Add  3 Remove  4 Print row  5 Print all  6 Close  0 Exit\n";
        int choice, pos;
        if (!ReadInt("Choice: ", choice)) { if (!std::cin) break; continue; }
        if (choice==0) break;
        try {
            switch(choice) {
            case 1: {
                std::cout << "File path: " << std::flush;
                std::string path;
                if (std::getline(std::cin,path)) OpenFile(path.c_str());
                break;
            }
            case 2: {
                if (!ReadInt("Position: ",pos)) break;
                std::cout << "Student: " << std::flush;
                std::string row;
                if (std::getline(std::cin,row)) AddRow(g_file,row.c_str(),pos);
                break;
            }
            case 3: if (ReadInt("Position: ",pos)) RemRow(g_file,pos); break;
            case 4: if (ReadInt("Position: ",pos)) PrintRow(g_file,pos); break;
            case 5: PrintRows(g_file); break;
            case 6: CloseFile(g_file); break;
            default: Error("Unknown choice"); break;
            }
        } catch (const std::bad_alloc&) { Error("Cannot allocate buffers"); }
        catch (const std::exception& e) { Error(e.what()); }
    }
    if (g_file>=0) CloseFile(g_file);
    return 0;
}
