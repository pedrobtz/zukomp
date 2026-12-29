/* libzukomp.a's function table: zukomp_static_api(), declared in zukomp.h.
 *
 * The table zukomp_api.c registers for the shared object, slot for slot, but
 * over the archive's own compilation of the core: a registry that is const
 * and complete (zu_registry.c under ZU_INT_ARCHIVE), so there is no
 * registration step and nothing to call first. No R here, and nothing in the
 * archive is writable (#173, design decision 36). */
#include "zu_archive.h"
#include "../zu_internal.h"

static const zukomp_api_v1 zu_int_static_api_v1 = {
    (uint32_t) ZUKOMP_ABI_VERSION,
    (uint32_t) sizeof(zukomp_api_v1),

    zu_codec_lookup,
    zu_codec_from_content_encoding,
    zu_codec_available,
    zu_codec_get_info,
    zu_codec_list,
    zu_sniff,

    zu_encoder_new,
    zu_encoder_process,
    zu_encoder_reset,
    zu_encoder_free,

    zu_decoder_new,
    zu_decoder_process,
    zu_decoder_reset,
    zu_decoder_free,

    zu_compress_bound,
    zu_compress_one,
    zu_decompress_one,

    zu_status_string,
    zu_abi_version,
    zu_register_codec
};

const zukomp_api_v1 *zukomp_static_api(void)
{
    return &zu_int_static_api_v1;
}

/* The archive layer's codecs (src/zuar/zuar_codec.c, #208): in libzukomp.a,
   this const table, so zuarchive's readers decode with no R in the process.
   zukomp.so defines it in zukomp_api.c instead. */
const zukomp_api_v1 *zuar_int_codec_api(void)
{
    return &zu_int_static_api_v1;
}
