// Writer thread (daemon.md "Data flow and threads"): commits queued writes in
// batches (every 100 ms or 1 000 items, whichever first). The queue is
// bounded; push() waits when it is full, so user space never drops events.
// Waiters are woken after each commit, so readers only see committed data.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>

#include "store/store.h"

namespace agenttrace::store {

class Writer {
 public:
  explicit Writer(Store& store, std::size_t capacity = 65536);
  Writer(const Writer&) = delete;
  Writer& operator=(const Writer&) = delete;
  ~Writer();  // stop()

  void push(WriteItem item);

  // Waits until everything pushed before the call is committed. Returns false
  // if a commit failed (the failure is logged) or the writer stopped.
  bool flush();

  // Commit counter: increases after every commit. Wait for a change with
  // wait_for_commit().
  [[nodiscard]] std::uint64_t commits() const;
  void wait_for_commit(std::uint64_t seen, std::chrono::milliseconds timeout) const;

  // Commits what is queued, then ends the thread.
  void stop();

 private:
  void run();

  Store& store_;
  const std::size_t capacity_;
  mutable std::mutex mutex_;
  std::condition_variable queue_changed_;
  mutable std::condition_variable committed_;
  std::deque<WriteItem> queue_;
  std::uint64_t pushed_ = 0;
  std::uint64_t written_ = 0;
  std::uint64_t commits_ = 0;
  bool failed_ = false;
  bool stopping_ = false;
  bool stopped_ = false;
  bool flush_requested_ = false;
  std::thread thread_;
};

}  // namespace agenttrace::store
