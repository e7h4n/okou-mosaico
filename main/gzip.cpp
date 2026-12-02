// SPDX-License-Identifier: MIT
#include "gzip.hpp"
#include <stdexcept>
#include <zlib.h>

namespace okou {

std::string gunzip(std::string_view compressed, std::size_t limit) {
    z_stream stream{};
    // 16 + MAX_WBITS accepts only the gzip wrapper, so a bare zlib or deflate stream is rejected.
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK)
        throw std::runtime_error("gzip decoder unavailable");
    struct End {
        z_stream &stream;
        ~End() { inflateEnd(&stream); }
    } end{stream};
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.data()));
    stream.avail_in = static_cast<uInt>(compressed.size());

    std::string out;
    char chunk[4096];
    int result = Z_OK;
    while (result != Z_STREAM_END) {
        stream.next_out = reinterpret_cast<Bytef *>(chunk);
        stream.avail_out = sizeof(chunk);
        // Truncated input ends in Z_BUF_ERROR once no further progress is possible.
        result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END)
            throw std::runtime_error("Corrupt or truncated gzip data");
        const std::size_t produced = sizeof(chunk) - stream.avail_out;
        if (produced > limit - out.size())
            throw std::runtime_error("gzip data exceeds size limit");
        out.append(chunk, produced);
    }
    if (stream.avail_in != 0)
        throw std::runtime_error("Unexpected data after gzip stream");
    return out;
}

} // namespace okou
