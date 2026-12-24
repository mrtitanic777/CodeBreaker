// The 64-bit Windows implementation of cb::crypto::Hasher: CNG. (The 32-bit program runs on Windows XP, which has no CNG: crypto_posix.cpp.)
#ifdef _WIN64
#include "core/crypto.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <format>

#include "core/error.hpp"

namespace cb::crypto {

// ---- CNG hashes ---------------------------------------------------------------------------------------

struct Hasher::Impl {
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::size_t digest_size = 0;
    bool finished = false;

    ~Impl() {
        if (hash != nullptr) BCryptDestroyHash(hash);
    }
};

namespace {

void check(NTSTATUS status, const char* what) {
    if (status < 0) throw InternalError(std::format("CNG {} failed: 0x{:08x}", what, static_cast<unsigned>(status)));
}

const wchar_t* algorithm_name(Hasher::Algorithm a) {
    switch (a) {
        case Hasher::Algorithm::Md5: return BCRYPT_MD5_ALGORITHM;
        case Hasher::Algorithm::Sha1: return BCRYPT_SHA1_ALGORITHM;
        case Hasher::Algorithm::Sha256: return BCRYPT_SHA256_ALGORITHM;
        case Hasher::Algorithm::Sha384: return BCRYPT_SHA384_ALGORITHM;
        case Hasher::Algorithm::Sha512: return BCRYPT_SHA512_ALGORITHM;
    }
    return BCRYPT_SHA256_ALGORITHM;
}

// An algorithm's provider, opened at its first hash and kept: opening one costs more than hashing a small text.
struct Provider {
    explicit Provider(Hasher::Algorithm a) {
        check(BCryptOpenAlgorithmProvider(&alg, algorithm_name(a), nullptr, 0), "open provider");
        ULONG got = 0;
        check(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&digest_size), sizeof(digest_size), &got, 0),
              "hash length");
    }
    BCRYPT_ALG_HANDLE alg = nullptr;   // (never closed: hashes are made until the process ends, on any thread)
    ULONG digest_size = 0;
};

template <Hasher::Algorithm A>
const Provider& kept_provider() {
    static const Provider provider(A);
    return provider;
}

const Provider& provider_of(Hasher::Algorithm a) {
    switch (a) {
        case Hasher::Algorithm::Md5: return kept_provider<Hasher::Algorithm::Md5>();
        case Hasher::Algorithm::Sha1: return kept_provider<Hasher::Algorithm::Sha1>();
        case Hasher::Algorithm::Sha256: return kept_provider<Hasher::Algorithm::Sha256>();
        case Hasher::Algorithm::Sha384: return kept_provider<Hasher::Algorithm::Sha384>();
        case Hasher::Algorithm::Sha512: return kept_provider<Hasher::Algorithm::Sha512>();
    }
    return kept_provider<Hasher::Algorithm::Sha256>();
}

}  // namespace

Hasher::Hasher(Algorithm a) : impl_(std::make_unique<Impl>()) {
    const Provider& provider = provider_of(a);
    impl_->digest_size = provider.digest_size;
    check(BCryptCreateHash(provider.alg, &impl_->hash, nullptr, 0, nullptr, 0, 0), "create hash");
}

Hasher::Hasher(Hasher&&) noexcept = default;
Hasher& Hasher::operator=(Hasher&&) noexcept = default;
Hasher::~Hasher() = default;

void Hasher::update(ByteView data) {
    CB_ASSERT(!impl_->finished, "Hasher::update after finish");
    // CNG takes a 32-bit length: feed big inputs in pieces.
    while (!data.empty()) {
        const ULONG chunk = static_cast<ULONG>(std::min<std::size_t>(data.size(), 1u << 30));
        check(BCryptHashData(impl_->hash, const_cast<PUCHAR>(data.data()), chunk, 0), "hash data");
        data = data.subspan(chunk);
    }
}

Bytes Hasher::finish() {
    CB_ASSERT(!impl_->finished, "Hasher::finish twice");
    Bytes out(impl_->digest_size);
    check(BCryptFinishHash(impl_->hash, out.data(), static_cast<ULONG>(out.size()), 0), "finish hash");
    impl_->finished = true;
    return out;
}

}  // namespace cb::crypto

#endif  // _WIN64
