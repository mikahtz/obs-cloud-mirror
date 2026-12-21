#pragma once

#include "types.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace CloudMirror {

struct UploadChunk {
    std::vector<uint8_t> data;
    uint64_t offset = 0;
    bool is_final = false;
};

/**
 * Computes a chunk size aligned to the cloud provider's resumable upload requirement.
 * - Google Drive: multiple of 256 KiB (262,144 bytes)
 * - OneDrive:     multiple of 320 KiB (327,680 bytes)
 * - Dropbox:      multiple of 1 MiB (max 150 MiB per append call)
 */
size_t align_chunk_size(size_t requested_bytes, CloudProviderType provider);

/**
 * Thread-safe bounded byte buffer that accumulates muxed stream bytes from the
 * FFmpeg AVIOContext callback and yields provider-aligned UploadChunks to the
 * background uploader thread. Zero disk I/O required.
 */
class ChunkBuffer {
public:
    ChunkBuffer(size_t chunk_size, size_t max_buffered_bytes);

    // Producer (muxer thread): appends bytes. Returns false if closed or overflow dropped.
    bool push(const uint8_t *data, size_t len);

    // Signals end-of-stream so the remaining tail bytes are flushed as a final chunk.
    void finish();

    // Consumer (uploader thread): blocks until a full chunk (or final tail) is ready.
    // Returns false when finished and completely drained (or aborted).
    bool pop(UploadChunk &out_chunk);

    // Immediately unblocks waiters and discards remaining data.
    void abort();

    // Resets state for a new recording/upload session.
    void reset();

    size_t buffered_bytes() const;
    uint64_t total_pushed_bytes() const;
    uint64_t total_popped_bytes() const;
    uint64_t dropped_bytes() const;
    size_t chunk_size() const { return chunk_size_; }

private:
    void flush_ready_chunks_locked(bool force_final);

    const size_t chunk_size_;
    const size_t max_buffered_bytes_;

    mutable std::mutex mutex_;
    std::condition_variable cv_not_empty_;

    std::vector<uint8_t> staging_;
    std::deque<UploadChunk> ready_queue_;

    uint64_t next_offset_ = 0;
    uint64_t total_pushed_ = 0;
    uint64_t total_popped_ = 0;
    uint64_t dropped_bytes_ = 0;
    size_t current_buffered_ = 0;

    bool finished_ = false;
    bool aborted_ = false;
};

} // namespace CloudMirror
