#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Pool de threads persistente: as threads sao criadas uma vez e ficam dormindo entre os quadros
// (antes eram criadas e destruidas a cada quadro renderizado).
class ThreadPool {
public:
    // numWorkers = threads extras; a thread que chama parallelFor tambem trabalha.
    explicit ThreadPool(int numWorkers);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Executa job(i) para todo i em [0, count), distribuindo os indices dinamicamente entre
    // os workers e a thread chamadora. Retorna so quando todos terminaram.
    void parallelFor(int count, const std::function<void(int)>& job);

    int threadCount() const { return static_cast<int>(workers.size()) + 1; }

private:
    void workerLoop();
    void runJobs();

    std::vector<std::thread> workers;
    std::mutex mutex;
    std::condition_variable cvStart; // acorda os workers para um novo lote
    std::condition_variable cvDone;  // avisa a thread chamadora que os workers terminaram

    const std::function<void(int)>* job = nullptr;
    int jobCount = 0;
    std::atomic<int> nextIndex{ 0 };
    int activeWorkers = 0;
    std::uint64_t generation = 0; // incrementa a cada lote
    bool stop = false;
};
