// An ordinary C++ program, to see that ordinary C++ programs work: memory,
// decimals, exceptions, threads, files, and the clock.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <condition_variable>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>
static thread_local int mine = 7;
#define CHECK(what, ok) do { printf("  %s %s\n", (ok) ? "ok  " : "BAD ", what); if (!(ok)) bad++; } while (0)
int main(int argc, char **argv) {
    int bad = 0;
    printf("Hello from C++, %s with %d arguments\n", argv[0], argc - 1);
    CHECK("arguments", argc < 2 || !strcmp(argv[1], "one"));
    char s[64]; snprintf(s, sizeof s, "%.6f %.3e", std::sqrt(2.0), std::exp(20.0));
    CHECK("decimals", !strcmp(s, "1.414214 4.852e+08"));
    std::map<std::string, int> words; for (auto w : { "left", "right", "left" }) words[w]++;
    CHECK("containers", words["left"] == 2 && words.size() == 2);
    bool caught = false; try { std::vector<int> v; v.at(3); } catch (const std::out_of_range &) { caught = true; }
    CHECK("exceptions", caught);
    std::mutex m; std::condition_variable cv; long sum = 0; int waiting = 4; bool own = true;
    std::vector<std::thread> t;
    for (int i = 0; i < 4; i++) t.emplace_back([&, i] {
        mine += i; double x = i;
        for (int k = 0; k < 20000; k++) { x = x * 0.5 + 1; std::lock_guard<std::mutex> l(m); sum++; }
        std::lock_guard<std::mutex> l(m);
        if (mine != 7 + i || std::fabs(x - 2) > 1e-9) own = false;
        if (!--waiting) cv.notify_all();
    });
    { std::unique_lock<std::mutex> l(m); cv.wait(l, [&] { return !waiting; }); }
    for (auto &x : t) x.join();
    CHECK("4 threads add up", sum == 80000);
    CHECK("each with its own numbers", own && mine == 7);
    auto a = std::chrono::steady_clock::now(); usleep(50000);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - a).count();
    CHECK("the clock", ms >= 45 && ms < 500);
    FILE *f = fopen("/tour.txt", "w"); for (int i = 0; i < 10000; i++) fprintf(f, "line %d\n", i); fclose(f);
    f = fopen("tour.txt", "r"); int n = 0, last = -1; while (f && fscanf(f, "line %d\n", &last) == 1) n++; if (f) fclose(f);
    CHECK("a 100 KB file, written and read", n == 10000 && last == 9999);
    char *p = (char *)mmap(0, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p[5000] = 1; munmap(p, 1 << 20);
    CHECK("maps", p != MAP_FAILED);
    unlink("tour.txt");
    printf(bad ? "%d things are wrong\n" : "Everything works\n", bad);
    return bad;
}
