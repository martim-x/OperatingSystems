#include <aio.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
constexpr size_t BlockSize = 64 * 1024;
constexpr size_t Parallel = 4;
volatile sig_atomic_t stopping = 0;
void Stop(int) { stopping = 1; }

enum class Phase { Idle, Reading, Writing };
enum class Outcome { Complete, Partial, Failed };
struct Input { std::string name; uint64_t size; };

struct Job {
    int from = -1, to = -1;
    std::string name;
    uint64_t size = 0, copied = 0;
    size_t blockLen = 0, blockWritten = 0;
    Phase phase = Phase::Idle;
    aiocb cb{};
    std::array<char, BlockSize> buffer{};
};

struct Copier {
    int sourceFd, destFd, completionSignal;
    std::array<Job, Parallel> jobs{};
    std::vector<Input> files;
    size_t next = 0, active = 0, peak = 0;
    size_t completed = 0, partial = 0, failed = 0;
    uint64_t total = 0, written = 0;
    int lastPercent = -5;
    uint64_t lastWritten = UINT64_MAX;
    size_t lastActive = SIZE_MAX;

    Copier(int s, int d, int sig, std::vector<Input> entries)
        : sourceFd(s), destFd(d), completionSignal(sig), files(std::move(entries)) {
        for (const auto& f : files) total += f.size;
    }
    void Finish(Job& j, Outcome outcome) {
        // Only called after every queued operation for this slot is reaped.
        if (j.from >= 0 && close(j.from) == -1) outcome = Outcome::Failed;
        if (j.to >= 0 && close(j.to) == -1) outcome = Outcome::Failed;
        if (outcome == Outcome::Complete) ++completed;
        else if (outcome == Outcome::Partial) ++partial;
        else ++failed;
        std::cout << (outcome == Outcome::Complete ? "DONE " :
                      outcome == Outcome::Partial ? "PARTIAL " : "FAILED ")
                  << j.name << ": " << j.copied << "/" << j.size
                  << " bytes\n" << std::flush;
        j.from = j.to = -1;
        j.phase = Phase::Idle;
        --active;
    }
    bool Submit(Job& j, Phase phase) {
        // The control block and buffer stay at a fixed address until aio_return.
        j.cb = {};
        j.cb.aio_fildes = phase == Phase::Reading ? j.from : j.to;
        j.cb.aio_offset = static_cast<off_t>(j.copied);
        j.cb.aio_buf = j.buffer.data() +
                      (phase == Phase::Writing ? j.blockWritten : 0);
        j.cb.aio_nbytes = phase == Phase::Reading
            ? static_cast<size_t>(std::min<uint64_t>(BlockSize, j.size-j.copied))
            : j.blockLen-j.blockWritten;
        j.cb.aio_sigevent.sigev_notify = SIGEV_SIGNAL;
        j.cb.aio_sigevent.sigev_signo = completionSignal;
        j.cb.aio_sigevent.sigev_value.sival_ptr = &j;
        const int rc = phase == Phase::Reading ? aio_read(&j.cb) : aio_write(&j.cb);
        if (rc < 0) {
            std::cerr << j.name << ": cannot queue "
                      << (phase == Phase::Reading ? "read: " : "write: ")
                      << strerror(errno) << '\n';
            Finish(j, Outcome::Failed);
            return false;
        }
        j.phase = phase;
        return true;
    }
    void Start(Job& j, const Input& file) {
        j.name = file.name; j.size = file.size; j.copied = 0;
        j.blockLen = j.blockWritten = 0;
        // Never follow a symlink or silently replace an existing destination.
        j.from = openat(sourceFd, file.name.c_str(),
                        O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (j.from < 0) {
            std::cerr << file.name << ": source open: " << strerror(errno) << '\n';
            ++failed; return;
        }
        struct stat st{};
        if (fstat(j.from,&st) < 0 || !S_ISREG(st.st_mode) ||
            static_cast<uint64_t>(st.st_size) != file.size) {
            std::cerr << file.name << ": source changed or is not regular\n";
            close(j.from); j.from=-1; ++failed; return;
        }
        j.to = openat(destFd,file.name.c_str(),
                      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,0644);
        if (j.to < 0) {
            std::cerr << file.name << ": destination open: " << strerror(errno) << '\n';
            close(j.from); j.from=-1; ++failed; return;
        }
        ++active; peak=std::max(peak,active);
        std::cout << "START " << j.name << " size=" << j.size
                  << " active=" << active << '\n' << std::flush;
        if (j.size == 0) Finish(j,Outcome::Complete);
        else Submit(j,Phase::Reading);
    }
    bool Reap(Job& j) {
        if (j.phase == Phase::Idle) return false;
        const int status = aio_error(&j.cb);
        if (status == EINPROGRESS) return false;
        const Phase phase=j.phase;
        const ssize_t n=aio_return(&j.cb);
        if (status!=0 || n<0) {
            std::cerr<<j.name<<": asynchronous I/O: "
                     << strerror(status>0 ? status : EIO)<<'\n';
            Finish(j,Outcome::Failed);return true;
        }
        if (phase==Phase::Reading) {
            if (stopping) { Finish(j,Outcome::Partial);return true; }
            if (n==0) {
                std::cerr<<j.name<<": source ended before expected size\n";
                Finish(j,Outcome::Failed);return true;
            }
            j.blockLen=static_cast<size_t>(n);
            j.blockWritten=0;
            Submit(j,Phase::Writing);
        } else {
            if (n<=0) {
                std::cerr<<j.name<<": zero-length write\n";
                Finish(j,Outcome::Failed);return true;
            }
            j.copied+=static_cast<uint64_t>(n);
            j.blockWritten+=static_cast<size_t>(n);
            written+=static_cast<uint64_t>(n);
            if (j.copied==j.size) Finish(j,Outcome::Complete);
            else if(stopping) Finish(j,Outcome::Partial);
            else if(j.blockWritten<j.blockLen) Submit(j,Phase::Writing);
            else Submit(j,Phase::Reading);
        }
        return true;
    }
    void Progress(bool force=false) {
        const int pct=total ? static_cast<int>(100.0L*written/total) :
                     (active==0 && next==files.size()?100:0);
        if(!force && pct<lastPercent+5) return;
        if(force && pct==lastPercent && written==lastWritten && active==lastActive)return;
        lastPercent=pct; lastWritten=written; lastActive=active;
        const int count=std::clamp(pct/5,0,20);
        std::cout<<"Progress ["<<std::string(count,'#')
                 <<std::string(20-count,'-')<<"] "<<pct<<"% "
                 <<written<<"/"<<total<<" bytes, active="<<active
                 <<"\n"<<std::flush;
    }
    int Run(const sigset_t& events) {
        std::cout<<"POSIX AIO | block="<<BlockSize
                 <<" bytes | parallel limit="<<Parallel
                 <<" | files="<<files.size()<<"\n";
        while(active || (!stopping && next<files.size())) {
            if(!stopping) {
                for(auto& j:jobs) {
                    if(stopping || next==files.size())break;
                    if(j.phase==Phase::Idle)Start(j,files[next++]);
                }
            }
            bool changed=false;
            for(auto& j:jobs) changed=Reap(j)||changed;
            Progress();
            if(active) {
                // Completion notifications wake the event loop. This is not a
                // synchronous file read/write; the 50-ms timeout handles
                // signal queue limits and allows responsive Ctrl+C handling.
                const timespec wait{0,changed?0:50'000'000};
                sigtimedwait(&events,nullptr,&wait);
            }
        }
        Progress(true);
        std::cout<<"SUMMARY complete="<<completed<<" partial="<<partial
                 <<" failed="<<failed<<" not_started="<<files.size()-next
                 <<" peak_active="<<peak<<" bytes="<<written<<'\n';
        if(stopping) {
            std::cout<<"Interrupted: completed writes retained.\n";
            return 130;
        }
        return failed ? 1 : 0;
    }
};

int main(int argc,char** argv) {
    if(argc!=3) {
        std::cerr<<"Usage: "<<argv[0]<<" SOURCE DESTINATION\n";
        return 2;
    }
    const int sig=SIGRTMIN;
    sigset_t events;sigemptyset(&events);sigaddset(&events,sig);
    if(sigprocmask(SIG_BLOCK,&events,nullptr)<0) {perror("sigprocmask");return 1;}
    struct sigaction action{}; action.sa_handler=Stop;sigemptyset(&action.sa_mask);
    if(sigaction(SIGINT,&action,nullptr)<0 || sigaction(SIGTERM,&action,nullptr)<0) {
        perror("sigaction");return 1;
    }
    try {
        fs::path source=argv[1],dest=argv[2];
        if(!fs::is_directory(source)) {
            std::cerr<<"Source directory does not exist or is not a directory\n";return 1;
        }
        if(!fs::exists(dest)) fs::create_directories(dest);
        if(!fs::is_directory(dest) || fs::equivalent(source,dest)) {
            std::cerr<<"Destination must be a different directory\n";return 1;
        }
        std::vector<Input> files;
        for(const auto& entry:fs::directory_iterator(source)) {
            if(entry.symlink_status().type()==fs::file_type::regular)
                files.push_back({entry.path().filename().string(), entry.file_size()});
        }
        std::sort(files.begin(),files.end(),[](const Input& a,const Input& b){return a.name<b.name;});
        const int src=open(source.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(src<0){perror("open source directory");return 1;}
        const int dst=open(dest.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if(dst<0){perror("open destination directory");close(src);return 1;}
        Copier copy(src,dst,sig,std::move(files));
        const int rc=copy.Run(events);
        close(src);close(dst);
        return rc;
    } catch(const std::exception& e) {
        std::cerr<<"ERROR: "<<e.what()<<'\n';return 1;
    }
}
