#include "store/writer.h"

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/log.h"

namespace agenttrace::store {
namespace {

constexpr std::size_t kBatchSize = 1000;
constexpr std::chrono::milliseconds kBatchDelay(100);

// Keeps every event, and for each session only its last state (in the
// position of that last state, so it is written after the events before it).
std::vector<WriteItem> coalesce(std::vector<WriteItem>& batch) {
  std::unordered_map<std::string, std::size_t> last_state;
  for (std::size_t i = 0; i < batch.size(); ++i) {
    if (const auto* session = std::get_if<v1::Session>(&batch[i])) {
      last_state[session->id()] = i;
    }
  }
  std::vector<WriteItem> out;
  out.reserve(batch.size());
  for (std::size_t i = 0; i < batch.size(); ++i) {
    if (const auto* session = std::get_if<v1::Session>(&batch[i]);
        session != nullptr && last_state[session->id()] != i) {
      continue;
    }
    out.push_back(std::move(batch[i]));
  }
  return out;
}

}  // namespace

Writer::Writer(Store& store, std::size_t capacity)
    : store_(store), capacity_(capacity), thread_([this] { run(); }) {}

Writer::~Writer() { stop(); }

void Writer::push(WriteItem item) {
  std::unique_lock lock(mutex_);
  queue_changed_.wait(lock, [this] { return queue_.size() < capacity_ || stopping_; });
  if (stopping_) {
    return;
  }
  queue_.push_back(std::move(item));
  ++pushed_;
  if (queue_.size() >= kBatchSize) {
    queue_changed_.notify_all();
  }
}

bool Writer::flush() {
  std::unique_lock lock(mutex_);
  const std::uint64_t target = pushed_;
  flush_requested_ = true;
  queue_changed_.notify_all();
  committed_.wait(lock, [&] { return written_ >= target || failed_ || stopped_; });
  return written_ >= target && !failed_;
}

std::uint64_t Writer::commits() const {
  const std::scoped_lock lock(mutex_);
  return commits_;
}

void Writer::wait_for_commit(std::uint64_t seen, std::chrono::milliseconds timeout) const {
  std::unique_lock lock(mutex_);
  committed_.wait_for(lock, timeout, [&] { return commits_ != seen || stopping_; });
}

void Writer::stop() {
  {
    const std::scoped_lock lock(mutex_);
    if (stopping_) {
      return;
    }
    stopping_ = true;
  }
  queue_changed_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
  committed_.notify_all();
}

void Writer::run() {
  std::unique_lock lock(mutex_);
  while (true) {
    queue_changed_.wait_for(lock, kBatchDelay, [this] {
      return queue_.size() >= kBatchSize || flush_requested_ || stopping_;
    });
    flush_requested_ = false;
    if (queue_.empty()) {
      if (stopping_) {
        stopped_ = true;
        committed_.notify_all();
        return;
      }
      continue;
    }
    std::vector<WriteItem> batch;
    const std::size_t count = queue_.size() < kBatchSize ? queue_.size() : kBatchSize;
    batch.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
      batch.push_back(std::move(queue_.front()));
      queue_.pop_front();
    }
    queue_changed_.notify_all();  // room for waiting pushers
    lock.unlock();
    std::vector<WriteItem> writes = coalesce(batch);
    auto result = store_.commit(writes);
    if (!result) {
      log_error("database write failed: " + result.error().to_string());
    }
    lock.lock();
    if (!result) {
      failed_ = true;
    }
    written_ += count;
    ++commits_;
    committed_.notify_all();
  }
}

}  // namespace agenttrace::store
