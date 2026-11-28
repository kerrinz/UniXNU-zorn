/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "verified_root.h"

#include <mbedtls/rsa.h>
#include <mbedtls/sha256.h>
#include <string.h>

#ifndef KERNEL
#include <stdlib.h>

void *
zornVrCalloc26(size_t count, size_t size)
{
    return calloc(count, size);
}

void
zornVrFree26(void *address)
{
    free(address);
}
#endif

static int
hash(const void *data, size_t size, uint8_t digest[32])
{
    return mbedtls_sha256(data, size, digest, 0) == 0;
}

static int
verify(const uint8_t key[VR_KEY_BYTES], const uint8_t digest[32],
    const uint8_t signature[VR_SIGNATURE_BYTES])
{
    _Static_assert(VR_KEY_BYTES == 8 + VR_SIGNATURE_BYTES + 3, "VerifiedRoot key layout changed");
    mbedtls_rsa_context rsa;
    mbedtls_rsa_init(&rsa);
    const int ok =
        mbedtls_rsa_import_raw(&rsa, key + 8, VR_SIGNATURE_BYTES, NULL, 0, NULL, 0, NULL, 0,
            key + 8 + VR_SIGNATURE_BYTES, 3) == 0 &&
        mbedtls_rsa_complete(&rsa) == 0 &&
        mbedtls_rsa_check_pubkey(&rsa) == 0 &&
        mbedtls_rsa_get_len(&rsa) == VR_SIGNATURE_BYTES &&
        mbedtls_rsa_set_padding(&rsa, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_SHA256) == 0 &&
        mbedtls_rsa_pkcs1_verify(&rsa, MBEDTLS_MD_SHA256, 32, digest, signature) == 0;
    mbedtls_rsa_free(&rsa);
    return ok;
}

// VerifiedRoot signs the SHA-256 of the table as the manifest's image digest.
// The UFS owner checks the actual immutable table with that digest before bind.
int
zornVerifyRootReadPolicy26(const uint8_t *manifest, size_t manifestBytes,
    const uint8_t key[VR_KEY_BYTES], uint64_t minimumGeneration, const uint8_t uuid[16],
    size_t tableBytes, const uint8_t tableDigest[32])
{
    static const struct vr_crypto crypto = {hash, verify};
    struct vr_view view;
    return vr_open(manifest, manifestBytes, key, minimumGeneration, &crypto, &view) == VR_OK &&
        view.image_bytes == tableBytes && !memcmp(view.image_sha256, tableDigest, 32) &&
        !memcmp(view.volume_uuid, uuid, 16);
}
