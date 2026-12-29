#include <sys/inotify.h>
#include <sys/stat.h>
#include <poll.h>
#include <dirent.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

volatile sig_atomic_t stopped = 0;
void Stop(int) { stopped = 1; }

bool ListDirectory(const char* path) {
    DIR* dir = opendir(path);
    if (!dir) { perror("opendir"); return false; }
    std::vector<std::string> entries;
    errno = 0;
    while (dirent* e = readdir(dir)) {
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            entries.emplace_back(e->d_name);
        errno = 0;
    }
    int error = errno;
    if (closedir(dir) != 0 && !error) error = errno;
    if (error) { errno=error; perror("readdir/closedir"); return false; }
    std::sort(entries.begin(),entries.end());
    std::cout << "Directory: " << path << "\n";
    for (const auto& entry : entries) std::cout << "  " << std::quoted(entry) << '\n';
    return true;
}
void PrintEvent(const inotify_event& e) {
    struct Flag { uint32_t mask; const char* name; };
    static const Flag flags[] = {
        {IN_ACCESS,"IN_ACCESS"}, {IN_MODIFY,"IN_MODIFY"}, {IN_ATTRIB,"IN_ATTRIB"},
        {IN_CLOSE_WRITE,"IN_CLOSE_WRITE"}, {IN_CLOSE_NOWRITE,"IN_CLOSE_NOWRITE"},
        {IN_OPEN,"IN_OPEN"}, {IN_MOVED_FROM,"IN_MOVED_FROM"}, {IN_MOVED_TO,"IN_MOVED_TO"},
        {IN_CREATE,"IN_CREATE"}, {IN_DELETE,"IN_DELETE"}, {IN_DELETE_SELF,"IN_DELETE_SELF"},
        {IN_MOVE_SELF,"IN_MOVE_SELF"}, {IN_UNMOUNT,"IN_UNMOUNT"},
        {IN_Q_OVERFLOW,"IN_Q_OVERFLOW"}, {IN_IGNORED,"IN_IGNORED"}
    };
    bool first = true;
    std::cout << "Event:";
    for (auto f : flags) if (e.mask & f.mask) {
        std::cout << (first ? " " : "|") << f.name; first = false;
    }
    if (first) std::cout << " unknown mask=0x" << std::hex << e.mask << std::dec;
    if (e.mask & IN_ISDIR) std::cout << " [directory]";
    if (e.cookie) std::cout << " cookie=" << e.cookie;
    if (e.len && e.name[0]) std::cout << " name=" << std::quoted(e.name);
    std::cout << std::endl;
}
int main(int argc, char** argv) {
    if (argc != 2 || !*argv[1]) {
        std::cerr << "Usage: " << argv[0] << " DIRECTORY\n"; return 2;
    }
    struct sigaction action{};
    action.sa_handler = Stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT,&action,nullptr) == -1 || sigaction(SIGTERM,&action,nullptr)==-1) {
        perror("sigaction"); return 1;
    }
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd < 0) { perror("inotify_init1"); return 1; }
    int wd = inotify_add_watch(fd,argv[1],IN_ALL_EVENTS | IN_ONLYDIR);
    if (wd < 0) { perror("inotify_add_watch"); close(fd); return 1; }
    // Register the watch before listing so a concurrent change is not lost.
    if (!ListDirectory(argv[1])) {
        inotify_rm_watch(fd,wd); close(fd); return 1;
    }
    std::cout << "Watching first level; Ctrl+C to stop.\n" << std::flush;
    alignas(inotify_event) char buffer[64*1024];
    pollfd pfd{fd,POLLIN,0};
    bool ok = true, watchAlive = true;
    while (!stopped && watchAlive) {
        int n = poll(&pfd,1,1000);
        if (n == 0) continue;
        if (n < 0) { if (errno == EINTR) continue; perror("poll"); ok=false; break; }
        if (pfd.revents & (POLLERR|POLLHUP|POLLNVAL)) { std::cerr<<"inotify poll error\n"; ok=false; break; }
        ssize_t bytes = read(fd,buffer,sizeof buffer);
        if (bytes < 0) {
            if (errno==EINTR || errno==EAGAIN) continue;
            perror("read"); ok=false; break;
        }
        if (!bytes) break;
        for (size_t off=0; off<static_cast<size_t>(bytes);) {
            if (static_cast<size_t>(bytes)-off < sizeof(inotify_event)) {
                std::cerr<<"Truncated event\n"; ok=false; watchAlive=false; break;
            }
            const auto& e=*reinterpret_cast<const inotify_event*>(buffer+off);
            size_t length=sizeof(inotify_event)+e.len;
            if (length>static_cast<size_t>(bytes)-off) {
                std::cerr<<"Truncated event name\n"; ok=false; watchAlive=false; break;
            }
            PrintEvent(e);
            if (e.mask & IN_Q_OVERFLOW)
                std::cerr << "Warning: events lost; rescan needed.\n";
            if (e.mask & (IN_IGNORED|IN_UNMOUNT)) watchAlive=false;
            off+=length;
        }
    }
    if (watchAlive && inotify_rm_watch(fd,wd)==-1 && errno!=EINVAL) {
        perror("inotify_rm_watch"); ok=false;
    }
    if (close(fd)==-1) { perror("close"); ok=false; }
    std::cout<<"Watcher closed.\n";
    return ok ? 0 : 1;
}
