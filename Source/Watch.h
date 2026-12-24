#pragma once
// macOS counterpart of the Windows supervisor. The program starts a small watcher joined to it by a pipe.
// A normal exit writes one byte first; if the pipe closes without it, the program died and the watcher opens it again.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

struct Watch
{
    static int& fd() { static int f = -1; return f; }

    static void start (const std::string& exe, const std::string& crashFile)
    {
        int p[2]; if (pipe (p) != 0) return;
        fcntl (p[1], F_SETFD, FD_CLOEXEC);
        const std::string n = std::to_string (p[0]);
        const char* argv[] = { exe.c_str(), "--watch", n.c_str(), exe.c_str(), crashFile.c_str(), nullptr };
        const pid_t pid = fork();
        if (pid == 0) { setsid(); execv (exe.c_str(), (char* const*) argv); _exit (1); }
        close (p[0]);
        if (pid < 0) close (p[1]); else fd() = p[1];
    }
    static void cleanExit() { if (fd() >= 0) { const char q = 'q'; (void) ! write (fd(), &q, 1); } }

    static int run (int in, const std::string& exe, const std::string& crashFile)
    {
        for (int f = 3; f < 1024; ++f) if (f != in) close (f);
        char c = 0; ssize_t r; do r = read (in, &c, 1); while (r < 0 && errno == EINTR);
        if (r == 1) return 0;

        const long now = (long) time (nullptr); int recent = 1;
        if (FILE* f = fopen (crashFile.c_str(), "r")) { long t; char rest[200]; while (fscanf (f, "%ld%199[^\n]", &t, rest) >= 1) if (now - t < 60) ++recent; fclose (f); }
        if (FILE* f = fopen (crashFile.c_str(), "a")) { fprintf (f, "%ld cierre inesperado\n", now); fclose (f); }
        usleep (300000);
        std::vector<std::string> a;
       #if __APPLE__
        const auto cut = exe.find (".app/Contents/MacOS/");
        if (cut != std::string::npos) a = { "/usr/bin/open", "-n", "-a", exe.substr (0, cut + 4), "--args", "--recover" };
        else
       #endif
            a = { exe, "--recover" };
        if (recent >= 3) a.push_back ("--safe");
        std::vector<char*> v; for (auto& s : a) v.push_back (&s[0]); v.push_back (nullptr);
        execv (v[0], v.data()); return 1;
    }
};
