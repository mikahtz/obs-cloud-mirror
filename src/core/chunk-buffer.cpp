#include "chunk-buffer.hpp"

#include <algorithm>
#include <cstring>

namespace CloudMirror {

size_t align_chunk_size(size_t requested_bytes, CloudProviderType provider) {
    size_t alignment = 256 * 1024;
    size_t min_size = 256 * 1024;
    size_t max_size = 16 * 1024 * 1024;

    switch (provider) {
    case CloudProviderType::GoogleDrive:
        alignment = 256 * 1024; // 256 KiB required by Google Drive v3 resumable uploads
        min_size = 256 * 1024;
        max_size = 64 * 1024 * 1024;
        break;
    case CloudProviderType::Dropbox:
        alignment = 1024 * 1024; // 1 MiB alignment; Dropbox accepts up to 150 MiB per call
        min_size = 1024 * 1024;
        max_size = 150 * 1024 * 1024;
        break;
    }

    size_t clamped = std::max(min_size, std::min(requested_bytes, max_size));
    size_t remainder = clamped % alignment;
    if (remainder != 0) {
        clamped += (alignment - remainder);
        if (clamped > max_size) {
            clamped -= alignment;
        }
    }
    return std::max(min_size, clamped);
}

ChunkBuffer::ChunkBuffer(size_t chunk_size, size_t max_buffered_bytes)
    : chunk_size_(std::max<size_t>(1, chunk_size)),
      max_buffered_bytes_(std::max(chunk_size_, max_buffered_bytes)) {
    staging_.reserve(chunk_size_);
}

bool ChunkBuffer::push(const uint8_t *data, size_t len) {
    if (!data || len == 0) {
        return true;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (finished_ || aborted_) {
        return false;
    }

    // Never stall OBS's encoder output thread; if the upload falls far behind the
    // RAM cap, record dropped bytes cleanly so live streaming stays uninterrupted.
    if (current_buffered_ + len > max_buffered_bytes_) {
        dropped_bytes_ += len;
        return false;
    }

    staging_.insert(staging_.end(), data, data + len);
    current_buffered_ += len;
    total_pushed_ += len;

    flush_ready_chunks_locked(false);
    return true;
}

void ChunkBuffer::finish() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (finished_ || aborted_) {
        return;
    }
    finished_ = true;
    flush_ready_chunks_locked(true);
    cv_not_empty_.notify_all();
}

bool ChunkBuffer::pop(UploadChunk &out_chunk) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_not_empty_.wait(lock, [this]() {
        return !ready_queue_.empty() || aborted_ || finished_;
    });

    if (aborted_) {
        return false;
    }

    if (!ready_queue_.empty()) {
        out_chunk = std::move(ready_queue_.front());
        ready_queue_.pop_front();
        current_buffered_ -= out_chunk.data.size();
        total_popped_ += out_chunk.data.size();
        return true;
    }

    // Queue empty and finished_ is true -> all bytes drained.
    return false;
}

void ChunkBuffer::abort() {
    std::lock_guard<std::mutex> lock(mutex_);
    aborted_ = true;
    staging_.clear();
    ready_queue_.clear();
    current_buffered_ = 0;
    cv_not_empty_.notify_all();
}

void ChunkBuffer::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    staging_.clear();
    ready_queue_.clear();
    next_offset_ = 0;
    total_pushed_ = 0;
    total_popped_ = 0;
    dropped_bytes_ = 0;
    current_buffered_ = 0;
    finished_ = false;
    aborted_ = false;
}

size_t ChunkBuffer::buffered_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_buffered_;
}

uint64_t ChunkBuffer::total_pushed_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return total_pushed_;
}

uint64_t ChunkBuffer::total_popped_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return total_popped_;
}

uint64_t ChunkBuffer::dropped_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dropped_bytes_;
}

void ChunkBuffer::flush_ready_chunks_locked(bool force_final) {
    size_t consumed = 0;
    while (staging_.size() - consumed >= chunk_size_) {
        UploadChunk chunk;
        chunk.offset = next_offset_;
        chunk.data.assign(
            staging_.begin() + static_cast<std::ptrdiff_t>(consumed),
            staging_.begin() + static_cast<std::ptrdiff_t>(consumed + chunk_size_));
        chunk.is_final = force_final && (staging_.size() - consumed == chunk_size_);
        next_offset_ += chunk.data.size();
        consumed += chunk_size_;
        ready_queue_.push_back(std::move(chunk));
    }

    if (consumed > 0) {
        staging_.erase(staging_.begin(),
                       staging_.begin() + static_cast<std::ptrdiff_t>(consumed));
    }

    if (force_final) {
        if (!staging_.empty()) {
            UploadChunk tail;
            tail.offset = next_offset_;
            tail.data = std::move(staging_);
            tail.is_final = true;
            next_offset_ += tail.data.size();
            staging_.clear();
            ready_queue_.push_back(std::move(tail));
        } else if (ready_queue_.empty()) {
            // Empty stream: push zero-byte final sentinel so uploader commits cleanly
            UploadChunk sentinel;
            sentinel.offset = next_offset_;
            sentinel.is_final = true;
            ready_queue_.push_back(std::move(sentinel));
        } else if (!ready_queue_.back().is_final) {
            ready_queue_.back().is_final = true;
        }
    }

    if (!ready_queue_.empty()) {
        cv_not_empty_.notify_one();
    }
}

} // namespace CloudMirror
