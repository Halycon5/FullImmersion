#include "jobs.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace rz {

namespace {
// one call's pieces: the next to take, and how many are still to finish (each call its own, so a worker waking late
// from the last one only finds nothing left of it)
struct Job {
    const std::function<void(int)>* f = nullptr;
    int n = 0;
    std::atomic<int> next{0}, left{0};
};

struct Pool {
    std::mutex mu;
    std::condition_variable wake, done;
    std::vector<std::thread> threads;
    std::shared_ptr<Job> job;
    unsigned long long gen = 0;
    bool quit = false;

    static void run(Job& j, Pool& p) {
        for (;;) {
            const int i = j.next.fetch_add(1);
            if (i >= j.n) return;
            (*j.f)(i);
            if (j.left.fetch_sub(1) == 1) {
                std::lock_guard<std::mutex> g(p.mu);
                p.done.notify_all();
            }
        }
    }
    void worker() {
        unsigned long long seen = 0;
        for (;;) {
            std::shared_ptr<Job> j;
            {
                std::unique_lock<std::mutex> lk(mu);
                wake.wait(lk, [&] { return quit || gen != seen; });
                if (quit) return;
                seen = gen;
                j = job;
            }
            if (j) run(*j, *this);
        }
    }
    void start(int n) {
        stop();
        quit = false;
        for (int k = 0; k < n; k++) threads.emplace_back([this] { worker(); });
    }
    void stop() {
        {
            std::lock_guard<std::mutex> g(mu);
            quit = true;
        }
        wake.notify_all();
        for (std::thread& t : threads) t.join();
        threads.clear();
        job.reset();
    }
    ~Pool() { stop(); }
};

Pool& pool() {
    static Pool p;
    static bool started = false;
    if (!started) {
        started = true;
        const int cores = (int)std::thread::hardware_concurrency();
        p.start(std::clamp(cores - 1, 0, 15));
    }
    return p;
}
}  // namespace

void parallel_for(int n, const std::function<void(int)>& f) {
    if (n <= 0) return;
    Pool& p = pool();
    if (p.threads.empty() || n == 1) {
        for (int i = 0; i < n; i++) f(i);
        return;
    }
    auto j = std::make_shared<Job>();
    j->f = &f, j->n = n, j->left = n;
    {
        std::lock_guard<std::mutex> g(p.mu);
        p.job = j;
        p.gen++;
    }
    p.wake.notify_all();
    Pool::run(*j, p);  // (the calling thread takes pieces too)
    std::unique_lock<std::mutex> lk(p.mu);
    p.done.wait(lk, [&] { return j->left.load() == 0; });
    p.job.reset();
}

int job_workers() { return (int)pool().threads.size(); }

void set_workers(int n) {
    Pool& p = pool();
    if (n < 0) n = std::clamp((int)std::thread::hardware_concurrency() - 1, 0, 15);
    p.start(std::min(n, 15));
}

}  // namespace rz
