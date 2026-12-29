#pragma once
#include <stdio.h>
#include "plugin_record.h"

// Official plugins are signed when https://github.com/WantClue/bitplug
// publishes them: ECDSA P-256 with SHA-256 over the text below, as r and s in
// hex. scripts/build-index.mjs over there builds the same text.
#define PLUGIN_SIGNATURE_BYTES 64

// Fields can't contain line breaks, so only one plugin gives a certain text.
// Free the result. NULL if out of memory.
static inline char *plugin_signed_text(const plugin_record_t *record, const cJSON *permissions,
                                       size_t source_len, size_t *len)
{
    const plugin_manifest_t *m = &record->manifest;
    const size_t size = 1024 + source_len; // the header needs less than 700
    char *text = PLUGIN_MALLOC(size);
    if (!text) return NULL;
    size_t n = snprintf(text, size, "forge-os plugin 1\n%s\n%s\n%s\n%s\n%s\n",
                        record->id, m->name, m->version, m->author, m->description);
    const cJSON *item;
    cJSON_ArrayForEach(item, permissions)
        n += snprintf(text + n, size - n, "%s%s", item == permissions->child ? "" : ",", item->valuestring);
    text[n++] = '\n';
    memcpy(text + n, record->source, source_len);
    *len = n + source_len;
    return text;
}

static inline bool plugin_parse_signature(const char *hex, uint8_t out[PLUGIN_SIGNATURE_BYTES])
{
    if (strlen(hex) != 2 * PLUGIN_SIGNATURE_BYTES) return false;
    memset(out, 0, PLUGIN_SIGNATURE_BYTES);
    for (size_t i = 0; i < 2 * PLUGIN_SIGNATURE_BYTES; ++i) {
        char c = hex[i];
        int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return false;
        out[i / 2] = out[i / 2] << 4 | digit;
    }
    return true;
}

#ifdef ESP_PLATFORM
#include "psa/crypto.h"

// The public key in signing-key.pub.pem of bitplug, as an uncompressed point.
static const uint8_t plugin_signing_key[65] = {
    0x04,
    0x8f, 0xb3, 0xbc, 0x9c, 0x85, 0xf4, 0x9b, 0xe7, 0x9f, 0x03, 0x09, 0xd6, 0x2b, 0xca, 0x1b, 0xec,
    0xeb, 0x99, 0x52, 0xe1, 0x91, 0x9b, 0x7c, 0x3f, 0xe8, 0x96, 0x46, 0x53, 0xed, 0x5b, 0x54, 0xd7,
    0x5d, 0x86, 0x99, 0x7d, 0xc6, 0xed, 0x94, 0x51, 0xe4, 0x70, 0xe5, 0x3c, 0x14, 0x44, 0x89, 0x2e,
    0xd6, 0xd2, 0x7f, 0x35, 0x64, 0x6d, 0x48, 0x02, 0x03, 0x1a, 0xf4, 0x1f, 0x38, 0xbc, 0x32, 0xec,
};

static inline bool plugin_verify(const char *text, size_t len, const uint8_t signature[PLUGIN_SIGNATURE_BYTES])
{
    const psa_algorithm_t alg = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_MESSAGE);
    psa_set_key_algorithm(&attributes, alg);
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_key_id_t key = 0;
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_import_key(&attributes, plugin_signing_key, sizeof(plugin_signing_key), &key) != PSA_SUCCESS) return false;
    psa_status_t status = psa_verify_message(key, alg, (const uint8_t *)text, len, signature, PLUGIN_SIGNATURE_BYTES);
    psa_destroy_key(key);
    return status == PSA_SUCCESS;
}
#endif
