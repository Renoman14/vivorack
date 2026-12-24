// macOS (and Linux tests): the same protection that Guard.c gives on Windows. A crash inside a guarded
// plugin call comes back as an error code; any other crash keeps its normal behaviour.
#ifndef _WIN32
#include <csetjmp>
#include <csignal>
#include <cstring>
#include <pthread.h>

static thread_local sigjmp_buf* activeJump = nullptr;
static const int kSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
static struct sigaction previous[32];

static void onSignal (int sig, siginfo_t*, void*)
{
    if (auto* j = activeJump) { activeJump = nullptr; siglongjmp (*j, sig); }
    sigaction (sig, &previous[sig], nullptr);      // not ours: the fault repeats and is handled as usual
    if (sig == SIGABRT) raise (sig);
}

// Called again every few seconds, because some plugins install handlers of their own.
extern "C" void vr_install_guard()
{
    for (int s : kSignals)
    {
        struct sigaction now; sigaction (s, nullptr, &now);
        if ((now.sa_flags & SA_SIGINFO) != 0 && now.sa_sigaction == onSignal) continue;
        previous[s] = now;
        struct sigaction a; std::memset (&a, 0, sizeof (a)); a.sa_sigaction = onSignal; a.sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK; sigemptyset (&a.sa_mask);
        sigaction (s, &a, nullptr);
    }
}

extern "C" unsigned vr_guarded_call (void (*fn) (void*), void* ctx)
{
    sigjmp_buf here; sigjmp_buf* const outer = activeJump;
    const int sig = sigsetjmp (here, 0);
    if (sig != 0) { activeJump = outer; return 0x51600000u | (unsigned) sig; }
    activeJump = &here;
    try { fn (ctx); }
    catch (...) { activeJump = outer; return 0xe0000001u; }
    activeJump = outer;
    return 0;
}
#endif
