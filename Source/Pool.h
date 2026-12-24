#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#if JUCE_WINDOWS
 #include <windows.h>
#elif JUCE_MAC
 #include <juce_audio_basics/juce_audio_basics.h>
 #include <dispatch/dispatch.h>
 #include <mach/mach.h>
 #include <mach/mach_time.h>
 #include <mach/thread_policy.h>
 #include <pthread.h>
 #include <sys/sysctl.h>
#endif

// Which cores the audio may use. On processors with fast and efficient cores, audio stays on the fast ones.
struct CpuLayout
{
    int threads = 1, fastCores = 1, totalCores = 1;
    std::vector<unsigned long> sets; std::vector<int> logical;      // one entry per usable core
    bool restrictToFast = false;

    CpuLayout()
    {
        const int hw = juce::jmax (1, (int) std::thread::hardware_concurrency());
        fastCores = totalCores = juce::jmax (1, hw > 4 ? hw / 2 : hw);
       #if JUCE_WINDOWS
        struct Info { DWORD size, type, id; WORD group; BYTE logicalIndex, coreIndex, cache, numa, efficiency, flags; DWORD reserved; ULONG64 tag; };
        using Fn = BOOL (WINAPI*) (void*, ULONG, PULONG, HANDLE, ULONG);
        if (auto f = (Fn) (void*) GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "GetSystemCpuSetInformation"))
        {
            ULONG bytes = 0; f (nullptr, 0, &bytes, GetCurrentProcess(), 0);
            std::vector<char> mem (bytes + 64);
            if (bytes > 0 && f (mem.data(), bytes, &bytes, GetCurrentProcess(), 0))
            {
                std::vector<Info> all;
                for (ULONG at = 0; at + sizeof (Info) <= bytes;)
                {
                    auto* i = (const Info*) (mem.data() + at); if (i->size == 0) break;
                    const bool seen = std::any_of (all.begin(), all.end(), [i] (auto& o) { return o.group == i->group && o.coreIndex == i->coreIndex; });
                    if (i->type == 0 && ! seen) all.push_back (*i);
                    at += i->size;
                }
                if (! all.empty())
                {
                    int best = 0; for (auto& i : all) best = juce::jmax (best, (int) i.efficiency);
                    totalCores = (int) all.size(); fastCores = (int) std::count_if (all.begin(), all.end(), [best] (auto& i) { return i.efficiency == best; });
                    restrictToFast = fastCores >= 4 && fastCores < totalCores;
                    std::stable_sort (all.begin(), all.end(), [] (auto& a, auto& b) { return a.efficiency > b.efficiency; });
                    for (auto& i : all) if (! restrictToFast || i.efficiency == best) { sets.push_back (i.id); logical.push_back (i.logicalIndex); }
                }
            }
        }
       #elif JUCE_MAC
        auto read = [] (const char* name) { int v = 0; size_t size = sizeof (v); return sysctlbyname (name, &v, &size, nullptr, 0) == 0 ? v : 0; };
        totalCores = juce::jmax (1, read ("hw.physicalcpu"));
        const int fast = read ("hw.perflevel0.physicalcpu");             // Apple chips only; Intel Macs have one kind of core
        fastCores = fast > 0 ? fast : totalCores;
       #endif
        const int usable = fastCores >= 4 ? fastCores : totalCores;
        threads = juce::jlimit (1, 12, usable > 4 ? usable - 1 : usable);      // from 5 cores up, one is left for Windows and the plugin windows
        const int forced = juce::SystemStats::getEnvironmentVariable ("VIVORACK_THREADS", "0").getIntValue();
        if (forced > 0) threads = juce::jmin (forced, 16);
    }
    static const CpuLayout& get() { static const CpuLayout c; return c; }

    void place (int index) const
    {
       #if JUCE_WINDOWS
        if (logical.empty()) return;
        const auto k = (size_t) index % logical.size();
        using Fn = BOOL (WINAPI*) (HANDLE, const ULONG*, ULONG);
        if (restrictToFast) if (auto f = (Fn) (void*) GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "SetThreadSelectedCpuSets")) f (GetCurrentThread(), sets.data(), (ULONG) sets.size());
        SetThreadIdealProcessor (GetCurrentThread(), (DWORD) logical[k]);
        if (juce::SystemStats::getEnvironmentVariable ("VIVORACK_PIN", "0") == "1") SetThreadAffinityMask (GetCurrentThread(), (DWORD_PTR) 1 << logical[k]);
       #else
        (void) index;
       #endif
    }
};

// Spreads the chains over several cores inside each audio block. Each chain goes to the same core every time
// (its data is already in that core's cache); a core with nothing left to do helps the others.
class RealtimePool
{
public:
    using Fn = void (*) (void*, int);
    ~RealtimePool() { stop(); }

    void start()
    {
        if (! workers.empty()) return;
        quit = false;
        for (int i = 1; i < CpuLayout::get().threads; ++i) { workers.push_back (std::make_unique<Worker>()); auto* w = workers.back().get(); w->t = std::thread ([this, w, i] { prepareThread (i); loop (*w, i); }); }
    }
    void stop() { quit = true; for (auto& w : workers) w->signal(); for (auto& w : workers) w->t.join(); workers.clear(); }
    int numThreads() const { return (int) workers.size() + 1; }

    void run (Fn f, void* c, int count)      // audio thread
    {
        for (int first = 0; first < count; first += maxItems) runSome (f, c, first, juce::jmin (maxItems, count - first));
    }

    // Once per thread: "Pro Audio" scheduling class and its own core.
    static void prepareThread (int index)
    {
        thread_local bool tried = false; if (tried) return; tried = true;
       #if JUCE_WINDOWS
        if (index > 0) SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        static const auto f = (HANDLE (WINAPI*) (LPCWSTR, LPDWORD)) (void*) GetProcAddress (LoadLibraryW (L"avrt.dll"), "AvSetMmThreadCharacteristicsW");
        DWORD task = 0; if (f != nullptr) f (L"Pro Audio", &task);
       #endif
        CpuLayout::get().place (index);
    }

    // Tells the helpers how long a block lasts. On a Mac it also ties them to the interface's own audio threads.
   #if JUCE_MAC
    static void setBlock (double seconds, juce::AudioWorkgroup group)
    {
        { const std::lock_guard<std::mutex> l (macLock()); macSeconds() = seconds; macGroup() = std::move (group); }
        macVersion().fetch_add (1);
    }
    struct MacThread
    {
        int seen = 0; juce::WorkgroupToken token;
        void update()
        {
            const int v = macVersion().load(); if (v == seen) return; seen = v;
            double seconds; juce::AudioWorkgroup group;
            { const std::lock_guard<std::mutex> l (macLock()); seconds = macSeconds(); group = macGroup(); }
            mach_timebase_info_data_t tb; mach_timebase_info (&tb);
            const double ticks = seconds * 1.0e9 * tb.denom / tb.numer;
            thread_time_constraint_policy_data_t p;
            p.period = (uint32_t) ticks; p.computation = (uint32_t) (ticks * 0.5); p.constraint = (uint32_t) ticks; p.preemptible = 1;
            thread_policy_set (pthread_mach_thread_np (pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t) &p, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
            token.reset(); group.join (token);
        }
    };
    static std::mutex& macLock() { static std::mutex m; return m; }
    static double& macSeconds() { static double s = 0.003; return s; }
    static juce::AudioWorkgroup& macGroup() { static juce::AudioWorkgroup g; return g; }
    static std::atomic<int>& macVersion() { static std::atomic<int> v { 1 }; return v; }
   #else
    struct MacThread { void update() {} };
   #endif
    static void disablePowerSaving()         // keeps Windows from moving the process to efficiency mode
    {
       #if JUCE_WINDOWS
        struct { ULONG version, control, stateMask; } s { 1, 1, 0 };
        if (auto f = (BOOL (WINAPI*) (HANDLE, int, void*, DWORD)) (void*) GetProcAddress (GetModuleHandleW (L"kernel32.dll"), "SetProcessInformation"))
            f (GetCurrentProcess(), 4, &s, sizeof (s));
       #endif
    }
    static void relax (int spins)
    {
        if (spins > 4000) { std::this_thread::yield(); return; }
       #if defined(__x86_64__) || defined(_M_X64)
        __builtin_ia32_pause();
       #elif defined(__aarch64__)
        __asm__ __volatile__ ("yield");
       #endif
    }

    struct Event
    {
       #if JUCE_WINDOWS
        HANDLE ev = CreateEventW (nullptr, FALSE, FALSE, nullptr);
        ~Event() { CloseHandle (ev); } void signal() { SetEvent (ev); } void wait() { WaitForSingleObject (ev, INFINITE); }
       #elif JUCE_MAC
        dispatch_semaphore_t ev = dispatch_semaphore_create (0);         // never destroyed: lives as long as the program
        void signal() { dispatch_semaphore_signal (ev); } void wait() { dispatch_semaphore_wait (ev, DISPATCH_TIME_FOREVER); }
       #else
        juce::WaitableEvent ev; void signal() { ev.signal(); } void wait() { ev.wait(); }
       #endif
    };

private:
    static constexpr int maxItems = 40;
    struct Worker : Event { std::thread t; };
    std::vector<std::unique_ptr<Worker>> workers;
    std::atomic<bool> quit { false };
    std::atomic<uint64_t> state { 0 };       // generation (24 bits) | items still free (40 bits), claimed in one step: a late helper can never take a stale item
    std::atomic<int> done { 0 };
    uint64_t generation = 0; Fn fn = nullptr; void* ctx = nullptr; int base = 0, active = 1;

    void runSome (Fn f, void* c, int first, int count)
    {
        if (count == 1 || workers.empty()) { for (int i = 0; i < count; ++i) f (c, first + i); return; }
        fn = f; ctx = c; base = first; active = juce::jmin (count, numThreads()); done.store (0);
        ++generation;
        state.store ((generation << maxItems) | (((uint64_t) 1 << count) - 1));
        for (int i = 0; i < active - 1; ++i) workers[(size_t) i]->signal();
        help (0);
        for (int spins = 0; done.load() < count; ++spins) relax (spins);
    }
    void help (int me)
    {
        auto s = state.load();
        for (;;)
        {
            const uint64_t mine = s & (((uint64_t) 1 << maxItems) - 1);
            if (mine == 0) return;
            int pick = -1;
            for (int i = me; i < maxItems; i += numThreads()) if ((mine >> i) & 1) { pick = i; break; }
            if (pick < 0) pick = 63 - __builtin_clzll (mine);
            if (state.compare_exchange_weak (s, s & ~((uint64_t) 1 << pick))) { fn (ctx, base + pick); done.fetch_add (1); s = state.load(); }
        }
    }
    void loop (Worker& w, int me) { MacThread mac; for (;;) { w.wait(); if (quit) return; mac.update(); help (me); } }
};
