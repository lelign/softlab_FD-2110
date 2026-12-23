#include <immintrin.h>
#include <cstdint>
#include <cstring>

static inline void pcie_memcpy(void* dst, const void* src, size_t bytes) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    while (bytes >= 32 && ((uintptr_t)s & 31)) {
        *d++ = *s++;
        bytes--;
    }
    while (bytes >= 128) {
        __m256i v0 = _mm256_stream_load_si256((const __m256i*)(s + 0));
        __m256i v1 = _mm256_stream_load_si256((const __m256i*)(s + 32));
        __m256i v2 = _mm256_stream_load_si256((const __m256i*)(s + 64));
        __m256i v3 = _mm256_stream_load_si256((const __m256i*)(s + 96));
        _mm256_storeu_si256((__m256i*)(d + 0), v0);
        _mm256_storeu_si256((__m256i*)(d + 32), v1);
        _mm256_storeu_si256((__m256i*)(d + 64), v2);
        _mm256_storeu_si256((__m256i*)(d + 96), v3);
        s += 128; d += 128; bytes -= 128;
    }
    if (bytes) memcpy(d, s, bytes);
}
