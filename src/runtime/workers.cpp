#include "runtime/workers.hpp"
#include "runtime/tuner.hpp"
#include "runtime/env.hpp"
#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace prism {
namespace {
static unsigned configured_workers() {
  const auto fallback = std::max(1u, std::thread::hardware_concurrency());
  if (auto v = getenv_string("PRISMDB_WORKER_POOL_THREADS")) {
    try { return std::max(1u, static_cast<unsigned>(std::stoul(*v))); } catch (...) { return fallback; }
  }
  return RuntimeTuner::workers(fallback);
}
}

WorkerPool::WorkerPool(std::string name, unsigned workers) : name_(std::move(name)) {
  worker_count_ = std::max(1u, workers ? workers : configured_workers());
  threads_.reserve(worker_count_);
  for (unsigned i = 0; i < worker_count_; ++i) threads_.emplace_back([this] { run(); });
}

WorkerPool::~WorkerPool() { stop(); }

WorkerPool& WorkerPool::global() {
  static WorkerPool pool("global", configured_workers());
  return pool;
}

void WorkerPool::stop() {
  {
    std::lock_guard<std::mutex> guard(mutex_);
    if (stopping_) return;
    stopping_ = true;
  }
  cv_.notify_all();
  for (auto& thread : threads_) if (thread.joinable()) thread.join();
}

void WorkerPool::run() {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [&] { return stopping_ || !jobs_.empty(); });
      if (stopping_ && jobs_.empty()) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    try { job(); completed_.fetch_add(1, std::memory_order_relaxed); }
    catch (...) { failed_.fetch_add(1, std::memory_order_relaxed); }
  }
}

void WorkerPool::submit(std::function<void()> job) {
  submitted_.fetch_add(1, std::memory_order_relaxed);
  {
    std::lock_guard<std::mutex> guard(mutex_);
    jobs_.push_back(std::move(job));
  }
  cv_.notify_one();
}

void WorkerPool::wait_idle() {
  waits_.fetch_add(1, std::memory_order_relaxed);
  for (;;) {
    {
      std::lock_guard<std::mutex> guard(mutex_);
      if (jobs_.empty() && submitted_.load(std::memory_order_relaxed) == completed_.load(std::memory_order_relaxed) + failed_.load(std::memory_order_relaxed)) return;
    }
    std::this_thread::yield();
  }
}

std::size_t WorkerPool::queued() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return jobs_.size();
}

std::string WorkerPool::status() const {
  std::ostringstream ss;
  ss << "pool=" << name_
     << " workers=" << worker_count_
     << " queued=" << queued()
     << " submitted=" << submitted_.load(std::memory_order_relaxed)
     << " completed=" << completed_.load(std::memory_order_relaxed)
     << " failed=" << failed_.load(std::memory_order_relaxed)
     << " inline_jobs=" << inline_jobs_.load(std::memory_order_relaxed)
     << " waits=" << waits_.load(std::memory_order_relaxed);
  return ss.str();
}

void BackgroundWorkers::schedule(const std::string&, std::function<void()> job) {
  scheduled_.fetch_add(1, std::memory_order_relaxed);
  WorkerPool::global().submit([this, task = std::move(job)]() mutable {
    try { task(); completed_.fetch_add(1, std::memory_order_relaxed); }
    catch (...) { failed_.fetch_add(1, std::memory_order_relaxed); throw; }
  });
}

std::string BackgroundWorkers::status() const {
  std::ostringstream ss;
  ss << "workers scheduled=" << scheduled_.load(std::memory_order_relaxed)
     << " completed=" << completed_.load(std::memory_order_relaxed)
     << " failed=" << failed_.load(std::memory_order_relaxed)
     << " " << WorkerPool::global().status();
  return ss.str();
}
}
