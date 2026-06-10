#pragma once
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace prism {

class WorkerPool {
public:
  explicit WorkerPool(std::string name = "workers", unsigned workers = 0);
  ~WorkerPool();
  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  static WorkerPool& global();

  unsigned worker_count() const { return worker_count_; }
  uint64_t submitted() const { return submitted_.load(std::memory_order_relaxed); }
  uint64_t completed() const { return completed_.load(std::memory_order_relaxed); }
  uint64_t failed() const { return failed_.load(std::memory_order_relaxed); }
  uint64_t inline_jobs() const { return inline_jobs_.load(std::memory_order_relaxed); }
  uint64_t waits() const { return waits_.load(std::memory_order_relaxed); }
  std::size_t queued() const;
  std::string status() const;

  void submit(std::function<void()> job);
  void wait_idle();

  template<class Fn>
  void parallel_for_ranges(const std::vector<std::pair<std::size_t, std::size_t>>& ranges, Fn&& fn) {
    if (ranges.empty()) return;
    if (worker_count_ <= 1 || ranges.size() <= 1) {
      for (const auto& range : ranges) fn(range.first, range.second);
      inline_jobs_.fetch_add(static_cast<uint64_t>(ranges.size()), std::memory_order_relaxed);
      return;
    }

    std::atomic<std::size_t> remaining{ranges.size()};
    std::mutex done_mutex;
    std::condition_variable done_cv;
    std::exception_ptr first_error;
    std::mutex error_mutex;

    for (const auto& range : ranges) {
      submit([&, begin = range.first, end = range.second] {
        try {
          fn(begin, end);
        } catch (...) {
          std::lock_guard<std::mutex> guard(error_mutex);
          if (!first_error) first_error = std::current_exception();
        }
        if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
          std::lock_guard<std::mutex> guard(done_mutex);
          done_cv.notify_one();
        }
      });
    }

    std::unique_lock<std::mutex> lock(done_mutex);
    done_cv.wait(lock, [&] { return remaining.load(std::memory_order_acquire) == 0; });
    waits_.fetch_add(1, std::memory_order_relaxed);
    if (first_error) std::rethrow_exception(first_error);
  }

private:
  void run();
  void stop();
  std::string name_;
  unsigned worker_count_ = 1;
  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> jobs_;
  std::vector<std::thread> threads_;
  bool stopping_ = false;
  std::atomic<uint64_t> submitted_{0};
  std::atomic<uint64_t> completed_{0};
  std::atomic<uint64_t> failed_{0};
  std::atomic<uint64_t> inline_jobs_{0};
  std::atomic<uint64_t> waits_{0};
};

class BackgroundWorkers {
public:
  void schedule(const std::string& name, std::function<void()> job);
  std::string status() const;
private:
  std::atomic<uint64_t> scheduled_{0};
  std::atomic<uint64_t> completed_{0};
  std::atomic<uint64_t> failed_{0};
};
}
