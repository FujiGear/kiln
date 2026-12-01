// SPDX-License-Identifier: MIT
// Linux shim: the BCrypt SHA-256 calls ShroudForge's image reader makes, on OpenSSL's EVP.
#pragma once
#include "windows.h"
#include <openssl/evp.h>
#include <cstring>
typedef EVP_MD_CTX* BCRYPT_HASH_HANDLE;
typedef int BCRYPT_ALG_HANDLE;
#define BCRYPT_SHA256_ALGORITHM L"SHA256"
#define BCRYPT_OBJECT_LENGTH L"ObjectLength"
#define BCRYPT_HASH_LENGTH L"HashDigestLength"
inline NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE* a, LPCWSTR, LPCWSTR, ULONG) { *a = 1; return 0; }
inline NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE, ULONG) { return 0; }
inline NTSTATUS BCryptGetProperty(BCRYPT_ALG_HANDLE, LPCWSTR name, PUCHAR out, ULONG, ULONG* got, ULONG) {
    DWORD v = std::wcscmp(name, BCRYPT_HASH_LENGTH) == 0 ? 32u : 16u;
    std::memcpy(out, &v, 4); *got = 4; return 0;
}
inline NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE, BCRYPT_HASH_HANDLE* h, PUCHAR, ULONG, PUCHAR, ULONG, ULONG) {
    *h = EVP_MD_CTX_new(); return *h && EVP_DigestInit_ex(*h, EVP_sha256(), nullptr) == 1 ? 0 : -1;
}
inline NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR p, ULONG n, ULONG) { return EVP_DigestUpdate(h, p, n) == 1 ? 0 : -1; }
inline NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG, ULONG) { unsigned n = 0; return EVP_DigestFinal_ex(h, out, &n) == 1 ? 0 : -1; }
inline NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h) { EVP_MD_CTX_free(h); return 0; }
