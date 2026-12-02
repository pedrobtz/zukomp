/* Decodes arbitrary bytes as snappy-frame (#173).
 *
 * The oracle is zu_fuzz_whole_stream_oracle() in fuzz_oracle.h, against the
 * reference decoder in fuzz_snappy_ref.h, written from Google's format
 * description: both FINISH orders agree, the reference agrees on the verdict
 * and every byte, a refusal delivers only a valid prefix, and accepted
 * output round-trips. */
#include "fuzz_oracle.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    zu_fuzz_whole_stream_oracle(ZU_CODEC_SNAPPY_FRAME, data, size);
    return 0;
}
