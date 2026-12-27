#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr int ThreadCount = 10;
constexpr int VirtualSize = 1024;
constexpr int RamSize = 1024;
constexpr int SwapSize = 2048;
constexpr int PageSize = 32;
constexpr int Pages = VirtualSize / PageSize;
constexpr int Frames = RamSize / PageSize;
constexpr int Slots = SwapSize / PageSize;
// This fixed seed exercises eviction and later reads back a modified page.
constexpr unsigned Seed = 5925;

int draw(std::mt19937& rng, int low, int high) {
    return std::uniform_int_distribution<int>(low, high)(rng);
}

// A nonzero pattern lets the first read check a page, even straight from swap.
int initial_value(int id, int address) { return 1 + id * VirtualSize + address; }
int page_count(int size) { return (size + PageSize - 1) / PageSize; }

struct Entry {
    int index = -1;
    bool swapped = false;
};

struct Stats {
    int turns = 0, misses = 0, swapIn = 0, swapOut = 0, swapMs = 0;
    int checked = 0, restored = 0;
};

struct Process {
    std::array<Entry, Pages> table{};
    std::map<int, int> written;  // Oracle for touched addresses, not part of simulated memory.
    Stats stats;
    int size = 0;
    bool done = false;
};

struct Access {
    int previous;
    bool miss;
};

struct Memory {
    std::array<int, RamSize> ram{};
    std::array<int, SwapSize> swap{};
    std::array<Process, ThreadCount> threads{}; // Separate page tables, as allowed by the handout.
    std::array<int, Frames> frameOwner{};
    std::array<int, Slots> slotOwner{};
    std::array<int, Frames> lastUse{};
    int stamp = 0;
    std::mt19937 delayRng{Seed + 1};

    Memory() {
        frameOwner.fill(-1);
        slotOwner.fill(-1);
    }

    bool resize(int id, int size) {
        if (size < 0 || size > VirtualSize) return false;
        Process& p = threads[id];
        const int oldPages = page_count(p.size);
        const int newPages = page_count(size);
        const int freeFrames = std::count(frameOwner.begin(), frameOwner.end(), -1);
        const int freeSlots = std::count(slotOwner.begin(), slotOwner.end(), -1);
        if (newPages - oldPages > freeFrames + freeSlots) return false;

        for (int page = newPages; page < oldPages; ++page) {
            Entry& entry = p.table[page];
            if (entry.swapped) {
                slotOwner[entry.index] = -1;
                std::fill_n(swap.data() + entry.index * PageSize, PageSize, 0);
            } else {
                frameOwner[entry.index] = -1;
                std::fill_n(ram.data() + entry.index * PageSize, PageSize, 0);
            }
            entry = {};
        }
        // If a shrink keeps the last page, its padding still belongs to the same page.
        p.written.erase(p.written.lower_bound(newPages * PageSize), p.written.end());

        for (int page = oldPages; page < newPages; ++page) {
            const int owner = id * Pages + page;
            const auto frame = std::find(frameOwner.begin(), frameOwner.end(), -1);
            int* data;
            if (frame != frameOwner.end()) {
                const int index = frame - frameOwner.begin();
                *frame = owner;
                lastUse[index] = ++stamp;
                p.table[page] = {index, false};
                data = ram.data() + index * PageSize;
            } else {
                // Fresh backing, not an exchange with RAM; no old data to copy.
                const auto slot = std::find(slotOwner.begin(), slotOwner.end(), -1);
                const int index = slot - slotOwner.begin();
                *slot = owner;
                p.table[page] = {index, true};
                data = swap.data() + index * PageSize;
            }
            for (int offset = 0; offset < PageSize; ++offset) {
                data[offset] = initial_value(id, page * PageSize + offset);
            }
        }
        p.size = size;
        return true;
    }

    void transfer_delay(Stats& stats) {
        const int ms = draw(delayRng, 300, 400);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        stats.swapMs += ms;
    }

    void page_in(int id, int page) {
        Process& p = threads[id];
        Entry& entry = p.table[page];
        const int slot = entry.index;
        int* backing = swap.data() + slot * PageSize;
        std::array<int, PageSize> incoming;
        ++p.stats.misses;
        ++p.stats.swapIn;
        transfer_delay(p.stats);
        std::copy_n(backing, PageSize, incoming.begin());

        const auto free = std::find(frameOwner.begin(), frameOwner.end(), -1);
        int frame;
        if (free != frameOwner.end()) {
            frame = free - frameOwner.begin();
            slotOwner[slot] = -1;
            std::fill_n(backing, PageSize, 0);
        } else {
            frame = std::min_element(lastUse.begin(), lastUse.end()) - lastUse.begin();
            const int victim = frameOwner[frame];
            // Reuse the slot of the incoming page, even when both arrays were full.
            ++p.stats.swapOut;
            transfer_delay(p.stats);
            std::copy_n(ram.data() + frame * PageSize, PageSize, backing);
            threads[victim / Pages].table[victim % Pages] = {slot, true};
            slotOwner[slot] = victim;
        }
        std::copy(incoming.begin(), incoming.end(), ram.data() + frame * PageSize);
        frameOwner[frame] = id * Pages + page;
        entry = {frame, false};
    }

    Access access(int id, int address, int value) {
        Process& p = threads[id];
        if (address < 0 || address >= p.size) throw std::out_of_range("virtual address");
        const int page = address / PageSize;
        Entry& entry = p.table[page];
        const bool miss = entry.swapped;
        if (miss) page_in(id, page);
        lastUse[entry.index] = ++stamp;
        const int physical = entry.index * PageSize + address % PageSize;
        std::this_thread::sleep_for(std::chrono::milliseconds(draw(delayRng, 30, 40)));
        const int previous = ram[physical];
        ram[physical] = value; // One read-modify-write to the translated element.
        return {previous, miss};
    }

    void verify() const {
        std::array<int, Frames> seenFrames;
        std::array<int, Slots> seenSlots;
        seenFrames.fill(-1);
        seenSlots.fill(-1);
        for (int id = 0; id < ThreadCount; ++id) {
            const Process& p = threads[id];
            if (p.size < 0 || p.size > VirtualSize || (p.done && p.size != 0)) {
                throw std::logic_error("invalid allocation size");
            }
            for (int page = 0; page < Pages; ++page) {
                const Entry& entry = p.table[page];
                if (page >= page_count(p.size)) {
                    if (entry.index != -1) throw std::logic_error("released page still mapped");
                    continue;
                }
                int* owners = entry.swapped ? seenSlots.data() : seenFrames.data();
                const int limit = entry.swapped ? Slots : Frames;
                if (entry.index < 0 || entry.index >= limit || owners[entry.index] != -1) {
                    throw std::logic_error("invalid or duplicate page mapping");
                }
                owners[entry.index] = id * Pages + page;
            }
        }
        if (seenFrames != frameOwner || seenSlots != slotOwner) {
            throw std::logic_error("inconsistent page ownership");
        }
    }

    bool empty() const {
        return std::count(frameOwner.begin(), frameOwner.end(), -1) == Frames &&
               std::count(slotOwner.begin(), slotOwner.end(), -1) == Slots &&
               std::all_of(ram.begin(), ram.end(), [](int value) { return value == 0; }) &&
               std::all_of(swap.begin(), swap.end(), [](int value) { return value == 0; });
    }
};

struct Simulation {
    Memory memory;
    std::mt19937 rng{Seed};
    std::array<std::thread, ThreadCount> workers;
    std::mutex gate;
    std::condition_variable dispatch, completed;
    int active = -1;
    bool stop = false;
    std::exception_ptr failure;
    Clock::time_point start;
    int cycles = 0, allocated = 0, freed = 0, exited = 0, denied = 0;

    void turn(int id) {
        Process& p = memory.threads[id];
        ++p.stats.turns;
        const int action = draw(rng, 0, 99);
        if (action < 40) {
            const int requested = draw(rng, 64, 128);
            if (memory.resize(id, p.size + requested)) ++allocated;
            else ++denied;
        } else if (action < 80) {
            if (p.size >= 32 && memory.resize(id, p.size - draw(rng, 32, std::min(64, p.size)))) {
                ++freed;
            } else {
                ++denied;
            }
        } else {
            memory.resize(id, 0);
            p.done = true;
            ++exited;
        }
        if (p.size == 0) return;

        int address = draw(rng, 0, p.size - 1);
        const auto end = p.written.lower_bound(p.size);
        if (p.written.begin() != end && draw(rng, 0, 1) == 0) {
            const int count = std::distance(p.written.begin(), end);
            address = std::next(p.written.begin(), draw(rng, 0, count - 1))->first;
        }
        const auto old = p.written.find(address);
        const bool known = old != p.written.end();
        const int wanted = known ? old->second : initial_value(id, address);
        const int value = -(id + 1) * 1024 - p.stats.turns;
        const Access result = memory.access(id, address, value);
        if (result.previous != wanted) throw std::logic_error("page data mismatch");
        p.written[address] = value;
        ++p.stats.checked;
        if (known && result.miss) ++p.stats.restored;
    }

    void worker(int id) {
        std::unique_lock<std::mutex> lock(gate);
        while (true) {
            dispatch.wait(lock, [this, id] { return stop || active == id; });
            if (stop) return;
            const auto end = Clock::now() + std::chrono::seconds(1);
            lock.unlock();
            std::exception_ptr error;
            try {
                turn(id);
                std::this_thread::sleep_until(end);
            } catch (...) {
                error = std::current_exception();
            }
            lock.lock();
            failure = error;
            active = -1;
            completed.notify_one();
            if (error || memory.threads[id].done) return;
        }
    }

    ~Simulation() {
        {
            std::lock_guard<std::mutex> lock(gate);
            stop = true;
        }
        dispatch.notify_all();
        for (std::thread& t : workers) if (t.joinable()) t.join();
    }

    static void row(const char* label, const char* state, int used, int ram, int swap,
                    const Stats& stats) {
        std::printf("%-6s %-5s %5d %9d %10d %7d %7d %8.3f\n", label, state,
                    used, ram, swap, stats.misses, stats.turns, stats.swapMs / 1000.0);
    }

    void report(const char* label) const {
        memory.verify();
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        std::printf("\n%s %ds | elapsed=%.1fs | cycles=%d\n", label, static_cast<int>(elapsed), elapsed, cycles);
        std::puts("Thread State  Used  RAM/1024  Swap/2048  Faults  Run(s)  Swap(s)");
        Stats total;
        int usedTotal = 0, ramTotal = 0, swapTotal = 0;
        for (int id = 0; id < ThreadCount; ++id) {
            const Process& p = memory.threads[id];
            int ram = 0, swap = 0;
            for (const Entry& entry : p.table) {
                if (entry.index == -1) continue;
                if (entry.swapped) swap += PageSize;
                else ram += PageSize;
            }
            const char name[] = {'T', static_cast<char>('0' + id), '\0'};
            row(name, p.done ? "done" : "live", p.size, ram, swap, p.stats);
            usedTotal += p.size;
            ramTotal += ram;
            swapTotal += swap;
            total.turns += p.stats.turns;
            total.misses += p.stats.misses;
            total.swapIn += p.stats.swapIn;
            total.swapOut += p.stats.swapOut;
            total.swapMs += p.stats.swapMs;
            total.checked += p.stats.checked;
            total.restored += p.stats.restored;
        }
        row("TOTAL", "-", usedTotal, ramTotal, swapTotal, total);
        std::printf("Transfers: in=%d out=%d | Checks: data=%d restored=%d | Map: OK\n",
                    total.swapIn, total.swapOut, total.checked, total.restored);
        std::printf("Actions: alloc=%d free=%d exit=%d denied=%d\n", allocated, freed, exited, denied);
        std::fflush(stdout);
    }

    void run() {
        std::array<int, ThreadCount> live{};
        int count = ThreadCount;
        for (int id = 0; id < ThreadCount; ++id) {
            if (!memory.resize(id, 144 + 17 * id)) throw std::logic_error("initial allocation failed");
            live[id] = id;
            workers[id] = std::thread(&Simulation::worker, this, id);
        }
        std::printf("Lab-08d | seed=%u | threads=%d | page=%d elements | virtual/thread=%d\n",
                    Seed, ThreadCount, PageSize, VirtualSize);
        start = Clock::now();
        auto nextReport = start + std::chrono::seconds(10);
        report("AT");
        while (count != 0) {
            const int selected = draw(rng, 0, count - 1);
            const int id = live[selected];
            {
                std::unique_lock<std::mutex> lock(gate);
                // Publish one turn. No other thread touches Memory or the RNG until it completes.
                active = id;
                dispatch.notify_all();
                completed.wait(lock, [this] { return active == -1; });
                if (failure) std::rethrow_exception(failure);
            }
            if (memory.threads[id].done) {
                std::move(live.begin() + selected + 1, live.begin() + count, live.begin() + selected);
                --count;
            }
            ++cycles;
            // Read memory only between turns. Skip missed ticks after suspension.
            const auto now = Clock::now();
            if (now >= nextReport) {
                report("AT");
                do { nextReport += std::chrono::seconds(10); } while (nextReport <= now);
            }
        }
        for (std::thread& t : workers) t.join();
        if (!memory.empty()) throw std::logic_error("memory not released");
        report("FINAL");
    }
};
} // namespace

int main() {
    try {
        Simulation simulation;
        simulation.run();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Lab-08d: %s\n", e.what());
        return 1;
    }
    return 0;
}
