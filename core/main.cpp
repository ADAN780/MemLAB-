// MemLab core: reads ONE JSON request from stdin, prints ONE JSON answer on stdout.
// Messages for humans go to stderr only.
#include <nlohmann/json.hpp>
#include <sys/mman.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using json = nlohmann::json;

// ---------- small helpers ----------

// Round a number to 2 decimals
double round2(double x) { return std::round(x * 100.0) / 100.0; }

// Throw an error that main() turns into {"ok":false,"error":...}
[[noreturn]] void fail(const std::string& msg) { throw std::runtime_error(msg); }

// Read a whole number from JSON. Returns false if it is not a whole number.
bool getWhole(const json& j, long long& out) {
    if (j.is_number_unsigned()) {
        unsigned long long u = j.get<unsigned long long>();
        if (u > 9000000000000000000ULL) return false;  // too big
        out = (long long)u;
        return true;
    }
    if (j.is_number_integer()) {
        out = j.get<long long>();
        return true;
    }
    return false;
}

// Read a list of whole numbers with checks on the list length and each value
std::vector<long long> getList(const json& req, const std::string& key, size_t minCount,
                               size_t maxCount, long long lo, long long hi, bool anyValue = false) {
    if (!req.contains(key) || !req[key].is_array()) fail("'" + key + "' must be a list of numbers");
    const json& arr = req[key];
    if (arr.size() < minCount || arr.size() > maxCount)
        fail("'" + key + "' must have " + std::to_string(minCount) + " to " +
             std::to_string(maxCount) + " items");
    std::vector<long long> out;
    for (const auto& item : arr) {
        long long v = 0;
        if (!getWhole(item, v)) fail("'" + key + "' must contain whole numbers only");
        if (!anyValue && (v < lo || v > hi))
            fail("'" + key + "' values must be between " + std::to_string(lo) + " and " +
                 std::to_string(hi));
        out.push_back(v);
    }
    return out;
}

// Read one whole number field with a range
long long getNumber(const json& req, const std::string& key, long long lo, long long hi) {
    long long v = 0;
    if (!req.contains(key) || !getWhole(req[key], v)) fail("'" + key + "' must be a whole number");
    if (v < lo || v > hi)
        fail("'" + key + "' must be between " + std::to_string(lo) + " and " + std::to_string(hi));
    return v;
}

// Read the algorithm name and check it is in the allowed list
std::string getAlgorithm(const json& req, const std::vector<std::string>& allowed) {
    if (!req.contains("algorithm") || !req["algorithm"].is_string())
        fail("'algorithm' must be a text value");
    std::string a = req["algorithm"].get<std::string>();
    for (const auto& x : allowed)
        if (x == a) return a;
    fail("Unknown algorithm");
}

// ---------- mmap region (RAII: always released) ----------
class MmapRegion {
public:
    explicit MmapRegion(size_t bytes) : size_(bytes), ptr_(MAP_FAILED) {
        ptr_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (ptr_ == MAP_FAILED) fail("mmap failed: the system could not reserve memory");
        std::cerr << "mmap reserved " << size_ << " bytes" << std::endl;
    }
    ~MmapRegion() {
        if (ptr_ != MAP_FAILED) munmap(ptr_, size_);
    }
    MmapRegion(const MmapRegion&) = delete;
    MmapRegion& operator=(const MmapRegion&) = delete;
    size_t bytes() const { return size_; }

private:
    size_t size_;
    void* ptr_;
};

// ---------- ALLOCATION ----------
json runAllocation(const json& req) {
    std::string algo = getAlgorithm(req, {"first_fit", "best_fit", "worst_fit", "next_fit"});
    std::vector<long long> blocks = getList(req, "blocks", 1, 100, 1, 100000);
    std::vector<long long> procs = getList(req, "processes", 1, 100, 1, 100000);
    long long totalMemory = 0;
    for (long long b : blocks) totalMemory += b;
    if (totalMemory > 200000) fail("Sum of block sizes must be at most 200000");

    // Reserve one real memory region from Linux (released automatically at the end)
    MmapRegion region((size_t)totalMemory * 1024);

    size_t n = blocks.size();
    std::vector<long long> freeSpace = blocks;  // free space left in each block
    std::vector<long long> used(n, 0);
    int lastBlock = 0;  // for next_fit
    long long totalAllocated = 0;
    json steps = json::array();
    json unallocated = json::array();

    for (size_t p = 0; p < procs.size(); p++) {
        long long size = procs[p];
        int chosen = -1;

        if (algo == "first_fit") {
            for (size_t i = 0; i < n; i++)
                if (freeSpace[i] >= size) { chosen = (int)i; break; }
        } else if (algo == "best_fit") {
            for (size_t i = 0; i < n; i++)
                if (freeSpace[i] >= size && (chosen == -1 || freeSpace[i] < freeSpace[chosen]))
                    chosen = (int)i;  // strict < keeps the lowest index on ties
        } else if (algo == "worst_fit") {
            for (size_t i = 0; i < n; i++)
                if (freeSpace[i] >= size && (chosen == -1 || freeSpace[i] > freeSpace[chosen]))
                    chosen = (int)i;
        } else {  // next_fit
            for (size_t k = 0; k < n; k++) {
                size_t i = ((size_t)lastBlock + k) % n;
                if (freeSpace[i] >= size) { chosen = (int)i; break; }
            }
            if (chosen != -1) lastBlock = chosen;
        }

        if (chosen != -1) {
            freeSpace[chosen] -= size;
            used[chosen] += size;
            totalAllocated += size;
        } else {
            unallocated.push_back((int)p);
        }

        json memMap = json::array();
        for (size_t i = 0; i < n; i++)
            memMap.push_back({{"size", blocks[i]}, {"used", used[i]}, {"free", freeSpace[i]}});
        steps.push_back({{"step", (int)p + 1},
                         {"process_index", (int)p},
                         {"process_size", size},
                         {"block_index", chosen},
                         {"memory_map", memMap}});
    }

    long long totalFree = totalMemory - totalAllocated;
    long long largestHole = 0;
    int holeCount = 0;
    for (size_t i = 0; i < n; i++) {
        if (freeSpace[i] > 0) {
            holeCount++;
            largestHole = std::max(largestHole, freeSpace[i]);
        }
    }
    long long extKb = totalFree - largestHole;
    double extPct = totalFree == 0 ? 0.0 : round2((double)extKb / (double)totalFree * 100.0);
    double util = round2((double)totalAllocated / (double)totalMemory * 100.0);

    json summary = {{"total_memory", totalMemory},
                    {"total_allocated", totalAllocated},
                    {"total_free", totalFree},
                    {"largest_hole", largestHole},
                    {"hole_count", holeCount},
                    {"external_fragmentation_kb", extKb},
                    {"external_fragmentation_percent", extPct},
                    {"memory_utilization_percent", util},
                    {"unallocated_processes", unallocated}};

    return {{"ok", true},
            {"mode", "allocation"},
            {"algorithm", algo},
            {"result", {{"steps", steps}, {"summary", summary}, {"mmap_bytes_reserved", region.bytes()}}}};
}

// ---------- PAGING + TLB ----------
json runPaging(const json& req) {
    long long pageSize = getNumber(req, "page_size", 1, 1000000);
    std::vector<long long> table = getList(req, "page_table", 1, 1000, -1, 100000);
    std::vector<long long> addrs = getList(req, "logical_addresses", 1, 1000, 0, 0, true);
    long long tlbSize = 0;
    if (req.contains("tlb_size")) tlbSize = getNumber(req, "tlb_size", 0, 16);

    std::vector<std::pair<long long, long long>> tlb;  // (page, frame), oldest first
    int validCount = 0, invalidCount = 0, hits = 0, misses = 0;
    json translations = json::array();

    for (long long addr : addrs) {
        json t = {{"logical_address", addr}, {"valid", false}, {"page_number", -1}, {"offset", -1},
                  {"frame_number", -1}, {"physical_address", -1}, {"tlb_hit", false},
                  {"message", ""}};
        if (addr < 0) {
            t["message"] = "Invalid: negative address";
            invalidCount++;
        } else {
            long long page = addr / pageSize;
            long long offset = addr % pageSize;
            t["page_number"] = page;
            t["offset"] = offset;
            if (page >= (long long)table.size()) {
                t["message"] = "Invalid: page is outside the page table";
                invalidCount++;
            } else if (table[page] == -1) {
                t["message"] = "Invalid: page is not in memory";
                invalidCount++;
            } else {
                long long frame = table[page];
                bool hit = false;
                for (const auto& e : tlb)
                    if (e.first == page) { hit = true; break; }
                if (hit) {
                    hits++;
                } else {
                    misses++;
                    if (tlbSize > 0) {
                        if ((long long)tlb.size() >= tlbSize) tlb.erase(tlb.begin());  // FIFO
                        tlb.push_back({page, frame});
                    }
                }
                validCount++;
                t["valid"] = true;
                t["frame_number"] = frame;
                t["physical_address"] = frame * pageSize + offset;
                t["tlb_hit"] = hit;
                t["message"] = "ok";
            }
        }
        translations.push_back(t);
    }

    json summary = {{"total_addresses", (int)addrs.size()}, {"valid_count", validCount},
                    {"invalid_count", invalidCount}, {"tlb_hits", hits}, {"tlb_misses", misses}};
    return {{"ok", true},
            {"mode", "paging"},
            {"result", {{"page_size", pageSize}, {"tlb_size", tlbSize},
                        {"translations", translations}, {"summary", summary}}}};
}

// ---------- PAGE REPLACEMENT ----------
json runReplacement(const json& req) {
    std::string algo = getAlgorithm(req, {"fifo", "lru", "optimal", "clock"});
    int nf = (int)getNumber(req, "frames", 1, 20);
    std::vector<long long> refs = getList(req, "reference_string", 1, 1000, 0, 9999);

    std::vector<long long> frames(nf, -1);
    std::vector<int> loadTime(nf, 0);   // when the page was loaded (fifo)
    std::vector<int> lastUsed(nf, 0);   // when the page was last used (lru)
    std::vector<int> bits(nf, 0);       // reference bits (clock)
    int hand = 0;                       // clock hand
    int hits = 0, faults = 0;
    json steps = json::array();

    for (size_t i = 0; i < refs.size(); i++) {
        long long page = refs[i];
        int pos = -1;  // frame holding the page, if any
        for (int f = 0; f < nf; f++)
            if (frames[f] == page) { pos = f; break; }

        bool hit = pos != -1;
        long long victim = -1;
        int now = (int)i + 1;

        if (hit) {
            hits++;
            lastUsed[pos] = now;
            if (algo == "clock") bits[pos] = 1;  // hand does not move
        } else {
            faults++;
            int empty = -1;
            for (int f = 0; f < nf; f++)
                if (frames[f] == -1) { empty = f; break; }

            int target = -1;
            if (empty != -1) {
                target = empty;
                if (algo == "clock") hand = (target + 1) % nf;
            } else if (algo == "fifo") {
                target = 0;
                for (int f = 1; f < nf; f++)
                    if (loadTime[f] < loadTime[target]) target = f;
            } else if (algo == "lru") {
                target = 0;
                for (int f = 1; f < nf; f++)
                    if (lastUsed[f] < lastUsed[target]) target = f;
            } else if (algo == "optimal") {
                long long bestDist = -1;
                for (int f = 0; f < nf; f++) {
                    long long dist = (long long)refs.size() + 1;  // never used again = farthest
                    for (size_t k = i + 1; k < refs.size(); k++)
                        if (refs[k] == frames[f]) { dist = (long long)(k - i); break; }
                    if (dist > bestDist) { bestDist = dist; target = f; }  // ties: lowest frame
                }
            } else {  // clock
                while (true) {
                    if (bits[hand] == 0) {
                        target = hand;
                        hand = (hand + 1) % nf;
                        break;
                    }
                    bits[hand] = 0;
                    hand = (hand + 1) % nf;
                }
            }

            victim = frames[target];  // -1 if the frame was empty
            frames[target] = page;
            loadTime[target] = now;
            lastUsed[target] = now;
            if (algo == "clock") bits[target] = 1;
        }

        json step = {{"step", (int)i + 1}, {"page", page}, {"hit", hit}, {"victim", victim},
                     {"frames", frames}};
        if (algo == "clock") {
            step["reference_bits"] = bits;
            step["clock_hand"] = hand;
        }
        steps.push_back(step);
    }

    double ratio = std::round((double)faults / (double)refs.size() * 10000.0) / 10000.0;
    json summary = {{"total_references", (int)refs.size()}, {"hits", hits}, {"faults", faults},
                    {"fault_ratio", ratio}};
    return {{"ok", true},
            {"mode", "replacement"},
            {"algorithm", algo},
            {"result", {{"steps", steps}, {"summary", summary}}}};
}

// ---------- main ----------
int main() {
    json answer;
    try {
        std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        json req = json::parse(input, nullptr, true);  // throws if the JSON is broken
        if (!req.is_object()) fail("Request must be a JSON object");
        if (!req.contains("mode") || !req["mode"].is_string()) fail("Missing 'mode'");
        std::string mode = req["mode"].get<std::string>();
        if (mode == "allocation") answer = runAllocation(req);
        else if (mode == "paging") answer = runPaging(req);
        else if (mode == "replacement") answer = runReplacement(req);
        else fail("Unknown mode");
    } catch (const json::parse_error&) {
        answer = {{"ok", false}, {"error", "Request is not valid JSON"}};
    } catch (const std::exception& e) {
        answer = {{"ok", false}, {"error", std::string(e.what())}};
    } catch (...) {
        answer = {{"ok", false}, {"error", "Unknown error in core"}};
    }
    std::cout << answer.dump(-1, ' ', false, json::error_handler_t::replace) << std::endl;
    return 0;
}
