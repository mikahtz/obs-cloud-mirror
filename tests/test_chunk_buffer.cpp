#include "core/chunk-buffer.hpp"
#include "core/helpers.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

using namespace CloudMirror;

static void test_provider_chunk_alignment() {
    // Google Drive requires multiples of 256 KiB
    size_t gd = align_chunk_size(500 * 1024, CloudProviderType::GoogleDrive);
    assert(gd % (256 * 1024) == 0);
    assert(gd == 512 * 1024);

    // Default 5 MiB aligns cleanly with both providers simultaneously
    size_t five_mb = 5 * 1024 * 1024;
    assert(align_chunk_size(five_mb, CloudProviderType::GoogleDrive) == five_mb);
    assert(align_chunk_size(five_mb, CloudProviderType::Dropbox) == five_mb);

    std::cout << "[PASS] test_provider_chunk_alignment\n";
}

static void test_chunk_splitting_and_final_tail() {
    ChunkBuffer buf(1024, 16 * 1024);
    std::vector<uint8_t> data(2500, 0xAB);
    assert(buf.push(data.data(), data.size()));
    buf.finish();

    UploadChunk c1, c2, c3, c4;
    assert(buf.pop(c1));
    assert(c1.offset == 0 && c1.data.size() == 1024 && !c1.is_final);

    assert(buf.pop(c2));
    assert(c2.offset == 1024 && c2.data.size() == 1024 && !c2.is_final);

    assert(buf.pop(c3));
    assert(c3.offset == 2048 && c3.data.size() == 452 && c3.is_final);

    assert(!buf.pop(c4)); // drained
    assert(buf.total_pushed_bytes() == 2500);
    assert(buf.total_popped_bytes() == 2500);
    assert(buf.dropped_bytes() == 0);

    std::cout << "[PASS] test_chunk_splitting_and_final_tail\n";
}

static void test_exact_multiple_marks_last_chunk_final() {
    ChunkBuffer buf(512, 4096);
    std::vector<uint8_t> data(1024, 0xCD);
    assert(buf.push(data.data(), data.size()));
    buf.finish();

    UploadChunk c1, c2;
    assert(buf.pop(c1));
    assert(c1.offset == 0 && c1.data.size() == 512 && !c1.is_final);
    assert(buf.pop(c2));
    assert(c2.offset == 512 && c2.data.size() == 512 && c2.is_final);

    std::cout << "[PASS] test_exact_multiple_marks_last_chunk_final\n";
}

static void test_backpressure_never_blocks_obs() {
    ChunkBuffer buf(1024, 2048);
    std::vector<uint8_t> big(1500, 0x01);
    assert(buf.push(big.data(), big.size()));   // 1500 / 2048 OK
    assert(!buf.push(big.data(), big.size()));  // Would exceed 2048 -> dropped cleanly
    assert(buf.dropped_bytes() == 1500);
    std::cout << "[PASS] test_backpressure_never_blocks_obs\n";
}

static void test_concurrent_producer_consumer() {
    ChunkBuffer buf(256, 8192);
    const size_t total_expected = 20000;
    size_t total_received = 0;
    bool saw_final = false;

    std::thread consumer([&]() {
        UploadChunk chunk;
        while (buf.pop(chunk)) {
            assert(chunk.offset == total_received);
            total_received += chunk.data.size();
            if (chunk.is_final) saw_final = true;
        }
    });

    std::vector<uint8_t> piece(137, 0x55);
    size_t sent = 0;
    while (sent < total_expected) {
        size_t n = std::min(piece.size(), total_expected - sent);
        if (buf.push(piece.data(), n)) {
            sent += n;
        } else {
            std::this_thread::yield();
        }
    }
    buf.finish();
    consumer.join();

    assert(total_received == total_expected);
    assert(saw_final);
    std::cout << "[PASS] test_concurrent_producer_consumer\n";
}

static void test_gdrive_folder_id_and_filename_helpers() {
    assert(extract_gdrive_folder_id("1AbCdEfGhIjKlMnOp") == "1AbCdEfGhIjKlMnOp");
    assert(extract_gdrive_folder_id("  https://drive.google.com/drive/folders/1XyZ123_abc?usp=sharing  ") ==
           "1XyZ123_abc");
    assert(extract_gdrive_folder_id("https://drive.google.com/drive/u/0/folders/987654321/") ==
           "987654321");
    assert(extract_gdrive_folder_id("") == "");

    std::string h_mp4 = format_filename_template(
        "stream_{kind}_{date}_{time}", StreamKind::Horizontal,
        ContainerFormat::FragmentedMP4, "2026-12-21", "15-30-00");
    assert(h_mp4 == "stream_horizontal_2026-12-21_15-30-00.mp4");

    std::string v_mkv = format_filename_template(
        "VOD_{date}_{kind}", StreamKind::Vertical,
        ContainerFormat::Matroska, "2026-12-21", "15-30-00");
    assert(v_mkv == "VOD_2026-12-21_vertical.mkv");

    assert(format_both_vod_folder_name("2026-12-23") == "VOD 2026-12-23");
    assert(format_both_vod_filename(StreamKind::Horizontal, ContainerFormat::FragmentedMP4, "2026-12-25") ==
           "VOD horizontal 2026-12-25.mp4");
    assert(format_both_vod_filename(StreamKind::Vertical, ContainerFormat::FragmentedMP4, "2026-12-25") ==
           "VOD vertical 2026-12-25.mp4");

    std::cout << "[PASS] test_gdrive_folder_id_and_filename_helpers\n";
}

int main() {
    test_provider_chunk_alignment();
    test_chunk_splitting_and_final_tail();
    test_exact_multiple_marks_last_chunk_final();
    test_backpressure_never_blocks_obs();
    test_concurrent_producer_consumer();
    test_gdrive_folder_id_and_filename_helpers();
    std::cout << "ALL OBS CLOUD MIRROR CORE TESTS PASSED!\n";
    return 0;
}
