#include "operations/ThreadPool.h"

ThreadPool::ThreadPool(int numWorkers) {
    if (numWorkers < 0) numWorkers = 0;
    workers.reserve(numWorkers);
    for (int i = 0; i < numWorkers; ++i) {
        workers.emplace_back([this]() { workerLoop(); });
    }
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        stop = true;
    }
    cvStart.notify_all();
    for (auto& w : workers) w.join();
}

void ThreadPool::runJobs() {
    // job e jobCount foram escritos sob o mutex antes de acordar os workers,
    // e cada worker passou pelo mutex depois disso: a leitura aqui e segura.
    while (true) {
        int i = nextIndex.fetch_add(1);
        if (i >= jobCount) break;
        (*job)(i);
    }
}

void ThreadPool::workerLoop() {
    std::uint64_t seenGeneration = 0;
    while (true) {
        {
            std::unique_lock<std::mutex> lock(mutex);
            cvStart.wait(lock, [&]() { return stop || generation != seenGeneration; });
            if (stop) return;
            seenGeneration = generation;
        }

        runJobs();

        {
            std::lock_guard<std::mutex> lock(mutex);
            if (--activeWorkers == 0) cvDone.notify_one();
        }
    }
}

void ThreadPool::parallelFor(int count, const std::function<void(int)>& fn) {
    if (count <= 0) return;

    {
        std::lock_guard<std::mutex> lock(mutex);
        job = &fn;
        jobCount = count;
        nextIndex.store(0);
        activeWorkers = static_cast<int>(workers.size());
        ++generation;
    }
    cvStart.notify_all();

    runJobs(); // a thread chamadora tambem renderiza

    std::unique_lock<std::mutex> lock(mutex);
    cvDone.wait(lock, [&]() { return activeWorkers == 0; });
    job = nullptr;
}
