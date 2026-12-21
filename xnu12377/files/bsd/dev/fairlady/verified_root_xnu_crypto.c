/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "verified_root.h"
#include <libkern/crypto/sha2.h>

/*
 * v45: the early-boot minicrypto table registers RNG/digest/AES slots but
 * leaves the libkern/crypto RSA dispatch slots NULL.  VerifiedRoot must work
 * before any CoreCrypto-capable kext is available, so verify the owner's
 * RSA-3072 PKCS#1 v1.5 SHA-256 signature with a self-contained modular
 * exponentiation instead of calling rsa_make_pub/rsa_verify_pkcs1v15.
 */
__attribute__((used)) static const char v45_self_contained_rsa_marker[] =
    "FAIRLADY XNU V45 RSA_SELF_CONTAINED";

#define VR_RSA_LIMBS 96u          /* 96 * 32 = 3072 bits */
#define VR_RSA_BYTES 384u
#define VR_RSA_PROD_BITS (VR_RSA_LIMBS * 64u)   /* 192 limbs */

static void be_to_limbs(const uint8_t *in, uint32_t out[VR_RSA_LIMBS]) {
    for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) {
        size_t p = VR_RSA_BYTES - 4u * i - 4u;
        out[i] = ((uint32_t)in[p] << 24) | ((uint32_t)in[p + 1] << 16) |
                 ((uint32_t)in[p + 2] << 8) | (uint32_t)in[p + 3];
    }
}

static int limbs_ge(const uint32_t a[VR_RSA_LIMBS], const uint32_t b[VR_RSA_LIMBS]) {
    for (int i = (int)VR_RSA_LIMBS - 1; i >= 0; --i) {
        if (a[i] > b[i]) return 1;
        if (a[i] < b[i]) return 0;
    }
    return 1;
}

/* out = (a * b) mod n, with n a 3072-bit modulus (top bit set). */
static void modmul(const uint32_t a[VR_RSA_LIMBS], const uint32_t b[VR_RSA_LIMBS],
                   const uint32_t n[VR_RSA_LIMBS], uint32_t out[VR_RSA_LIMBS]) {
    uint32_t prod[VR_RSA_LIMBS * 2u];
    uint32_t rem[VR_RSA_LIMBS + 1u];

    for (uint32_t i = 0; i < VR_RSA_LIMBS * 2u; ++i) prod[i] = 0;
    for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) {
        uint64_t carry = 0;
        uint32_t ai = a[i];
        for (uint32_t j = 0; j < VR_RSA_LIMBS; ++j) {
            uint64_t cur = (uint64_t)ai * b[j] + prod[i + j] + carry;
            prod[i + j] = (uint32_t)cur;
            carry = cur >> 32;
        }
        uint32_t k = i + VR_RSA_LIMBS;
        while (carry && k < VR_RSA_LIMBS * 2u) {
            uint64_t cur = (uint64_t)prod[k] + carry;
            prod[k] = (uint32_t)cur;
            carry = cur >> 32;
            ++k;
        }
    }

    for (uint32_t i = 0; i < VR_RSA_LIMBS + 1u; ++i) rem[i] = 0;
    for (int bit = (int)VR_RSA_PROD_BITS - 1; bit >= 0; --bit) {
        uint32_t carry = (prod[(uint32_t)bit >> 5] >> ((uint32_t)bit & 31u)) & 1u;
        for (uint32_t i = 0; i < VR_RSA_LIMBS + 1u; ++i) {
            uint32_t next = rem[i] >> 31;
            rem[i] = (rem[i] << 1) | carry;
            carry = next;
        }
        int ge = rem[VR_RSA_LIMBS] != 0;
        if (!ge) {
            ge = 1;
            for (int i = (int)VR_RSA_LIMBS - 1; i >= 0; --i) {
                if (rem[i] > n[i]) { ge = 1; break; }
                if (rem[i] < n[i]) { ge = 0; break; }
            }
        }
        if (ge) {
            uint64_t borrow = 0;
            for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) {
                uint64_t ni = (uint64_t)n[i] + borrow;
                uint64_t ri = rem[i];
                rem[i] = (uint32_t)(ri - ni);
                borrow = (ri < ni) ? 1u : 0u;
            }
            rem[VR_RSA_LIMBS] = (uint32_t)(rem[VR_RSA_LIMBS] - (uint32_t)borrow);
        }
    }
    for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) out[i] = rem[i];
}

static int hash(const void *data, size_t n, uint8_t out[32]) {
    SHA256_CTX context;
    SHA256_Init(&context);
    SHA256_Update(&context, data, n);
    SHA256_Final(out, &context);
    return 1;
}

static int verify(const uint8_t key[VR_KEY_BYTES], const uint8_t digest[32],
                  const uint8_t signature[VR_SIGNATURE_BYTES]) {
    static const uint8_t digest_info_sha256[19] = {
        0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
        0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
    };
    uint32_t n[VR_RSA_LIMBS];
    uint32_t base[VR_RSA_LIMBS];
    uint32_t result[VR_RSA_LIMBS];
    uint8_t em[VR_RSA_BYTES];
    uint8_t diff = 0;
    size_t sep;
    uint32_t e;

    /* Canonical owner key: modulus big-endian at key+8, exponent 65537 at key+392. */
    e = ((uint32_t)key[392] << 16) | ((uint32_t)key[393] << 8) | (uint32_t)key[394];
    if (e != 65537u) return 0;
    be_to_limbs(key + 8, n);
    be_to_limbs(signature, base);
    if (limbs_ge(base, n)) return 0;

    /* Left-to-right square-and-multiply for e = 65537 (bit 16 is implicit). */
    for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) result[i] = base[i];
    for (int bit = 15; bit >= 0; --bit) {
        modmul(result, result, n, result);
        if ((e >> (uint32_t)bit) & 1u) modmul(result, base, n, result);
    }

    for (uint32_t i = 0; i < VR_RSA_LIMBS; ++i) {
        size_t p = VR_RSA_BYTES - 4u * i - 4u;
        uint32_t v = result[i];
        em[p] = (uint8_t)(v >> 24);
        em[p + 1] = (uint8_t)(v >> 16);
        em[p + 2] = (uint8_t)(v >> 8);
        em[p + 3] = (uint8_t)v;
    }

    /* PKCS#1 v1.5 block type 1: 00 01 FF...FF 00 DigestInfo(SHA-256). */
    if (em[0] != 0x00 || em[1] != 0x01) return 0;
    sep = 2;
    while (sep < sizeof(em) && em[sep] == 0xff) ++sep;
    if (sep < 10 || sep >= sizeof(em) || em[sep] != 0x00) return 0;
    if ((sizeof(em) - (sep + 1u)) != sizeof(digest_info_sha256) + 32u) return 0;
    for (size_t i = 0; i < sizeof(digest_info_sha256); ++i) {
        if (em[sep + 1u + i] != digest_info_sha256[i]) return 0;
    }
    for (size_t i = 0; i < 32u; ++i) {
        diff |= (uint8_t)(em[sep + 1u + sizeof(digest_info_sha256) + i] ^ digest[i]);
    }
    return diff == 0;
}

const struct vr_crypto vr_xnu_crypto = {hash, verify};