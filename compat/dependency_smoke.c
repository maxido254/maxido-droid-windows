#include <string.h>
#include <zlib.h>
#include "lz4.h"

int main(void) {
    const char input[] = "ART Windows dependency smoke test";
    unsigned char z_out[256];
    unsigned char z_roundtrip[256];
    char lz4_out[256];
    char lz4_roundtrip[256];
    uLongf z_size = (uLongf)sizeof(z_out);
    uLongf z_plain_size = (uLongf)sizeof(z_roundtrip);
    int lz4_size;
    int lz4_plain_size;

    if (compress2(z_out, &z_size, (const Bytef *)input,
                  (uLong)sizeof(input), Z_BEST_SPEED) != Z_OK) {
        return 1;
    }
    if (uncompress(z_roundtrip, &z_plain_size, z_out, z_size) != Z_OK ||
        z_plain_size != sizeof(input) || memcmp(z_roundtrip, input, sizeof(input)) != 0) {
        return 2;
    }

    lz4_size = LZ4_compress_default(input, lz4_out, (int)sizeof(input),
                                    (int)sizeof(lz4_out));
    if (lz4_size <= 0) {
        return 3;
    }
    lz4_plain_size = LZ4_decompress_safe(lz4_out, lz4_roundtrip,
                                         lz4_size, (int)sizeof(lz4_roundtrip));
    if (lz4_plain_size != (int)sizeof(input) ||
        memcmp(lz4_roundtrip, input, sizeof(input)) != 0) {
        return 4;
    }
    return 0;
}
