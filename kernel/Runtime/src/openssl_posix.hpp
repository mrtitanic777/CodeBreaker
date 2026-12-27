// openssl_posix.hpp -- the OpenSSL of the computer, found when the program runs: a program linked to libssl.so.3 does not start where the system
// has gone on to OpenSSL 4 (Fedora 45, Arch). The headers give the types; every function used is named here, and each is looked up at its first call.
// Included after OpenSSL's own headers, by crypto_cipher_posix.cpp and http_posix.cpp only.
#pragma once

namespace cb::openssl {

enum class Library { Crypto, Ssl };

// The function `name`. NotFoundError, saying what to install, when the computer has neither OpenSSL 3 nor 4.
void* function(Library library, const char* name);

}  // namespace cb::openssl

#define CB_OPENSSL(library, name)                                                                                        \
    (*[] {                                                                                                               \
        static const auto found = reinterpret_cast<decltype(&::name)>(::cb::openssl::function(::cb::openssl::Library::library, #name)); \
        return found;                                                                                                    \
    }())

#undef BN_CTX_free
#define BN_CTX_free CB_OPENSSL(Crypto, BN_CTX_free)
#undef BN_CTX_new
#define BN_CTX_new CB_OPENSSL(Crypto, BN_CTX_new)
#undef BN_bin2bn
#define BN_bin2bn CB_OPENSSL(Crypto, BN_bin2bn)
#undef BN_bn2bin
#define BN_bn2bin CB_OPENSSL(Crypto, BN_bn2bin)
#undef BN_bn2binpad
#define BN_bn2binpad CB_OPENSSL(Crypto, BN_bn2binpad)
#undef BN_div
#define BN_div CB_OPENSSL(Crypto, BN_div)
#undef BN_dup
#define BN_dup CB_OPENSSL(Crypto, BN_dup)
#undef BN_free
#define BN_free CB_OPENSSL(Crypto, BN_free)
#undef BN_mod_inverse
#define BN_mod_inverse CB_OPENSSL(Crypto, BN_mod_inverse)
#undef BN_mul
#define BN_mul CB_OPENSSL(Crypto, BN_mul)
#undef BN_new
#define BN_new CB_OPENSSL(Crypto, BN_new)
#undef BN_num_bits
#define BN_num_bits CB_OPENSSL(Crypto, BN_num_bits)
#undef BN_sub_word
#define BN_sub_word CB_OPENSSL(Crypto, BN_sub_word)
#undef ERR_clear_error
#define ERR_clear_error CB_OPENSSL(Crypto, ERR_clear_error)
#undef ERR_error_string_n
#define ERR_error_string_n CB_OPENSSL(Crypto, ERR_error_string_n)
#undef ERR_get_error
#define ERR_get_error CB_OPENSSL(Crypto, ERR_get_error)
#undef EVP_CIPHER_CTX_free
#define EVP_CIPHER_CTX_free CB_OPENSSL(Crypto, EVP_CIPHER_CTX_free)
#undef EVP_CIPHER_CTX_new
#define EVP_CIPHER_CTX_new CB_OPENSSL(Crypto, EVP_CIPHER_CTX_new)
#undef EVP_CIPHER_CTX_set_padding
#define EVP_CIPHER_CTX_set_padding CB_OPENSSL(Crypto, EVP_CIPHER_CTX_set_padding)
#undef EVP_CipherInit_ex
#define EVP_CipherInit_ex CB_OPENSSL(Crypto, EVP_CipherInit_ex)
#undef EVP_CipherUpdate
#define EVP_CipherUpdate CB_OPENSSL(Crypto, EVP_CipherUpdate)
#undef EVP_PKEY_CTX_free
#define EVP_PKEY_CTX_free CB_OPENSSL(Crypto, EVP_PKEY_CTX_free)
#undef EVP_PKEY_CTX_new
#define EVP_PKEY_CTX_new CB_OPENSSL(Crypto, EVP_PKEY_CTX_new)
#undef EVP_PKEY_CTX_new_from_name
#define EVP_PKEY_CTX_new_from_name CB_OPENSSL(Crypto, EVP_PKEY_CTX_new_from_name)
#undef EVP_PKEY_CTX_new_id
#define EVP_PKEY_CTX_new_id CB_OPENSSL(Crypto, EVP_PKEY_CTX_new_id)
#undef EVP_PKEY_CTX_set_rsa_keygen_bits
#define EVP_PKEY_CTX_set_rsa_keygen_bits CB_OPENSSL(Crypto, EVP_PKEY_CTX_set_rsa_keygen_bits)
#undef EVP_PKEY_CTX_set_rsa_padding
#define EVP_PKEY_CTX_set_rsa_padding CB_OPENSSL(Crypto, EVP_PKEY_CTX_set_rsa_padding)
#undef EVP_PKEY_CTX_set_signature_md
#define EVP_PKEY_CTX_set_signature_md CB_OPENSSL(Crypto, EVP_PKEY_CTX_set_signature_md)
#undef EVP_PKEY_free
#define EVP_PKEY_free CB_OPENSSL(Crypto, EVP_PKEY_free)
#undef EVP_PKEY_fromdata
#define EVP_PKEY_fromdata CB_OPENSSL(Crypto, EVP_PKEY_fromdata)
#undef EVP_PKEY_fromdata_init
#define EVP_PKEY_fromdata_init CB_OPENSSL(Crypto, EVP_PKEY_fromdata_init)
#undef EVP_PKEY_get_bn_param
#define EVP_PKEY_get_bn_param CB_OPENSSL(Crypto, EVP_PKEY_get_bn_param)
#undef EVP_PKEY_keygen
#define EVP_PKEY_keygen CB_OPENSSL(Crypto, EVP_PKEY_keygen)
#undef EVP_PKEY_keygen_init
#define EVP_PKEY_keygen_init CB_OPENSSL(Crypto, EVP_PKEY_keygen_init)
#undef EVP_PKEY_sign
#define EVP_PKEY_sign CB_OPENSSL(Crypto, EVP_PKEY_sign)
#undef EVP_PKEY_sign_init
#define EVP_PKEY_sign_init CB_OPENSSL(Crypto, EVP_PKEY_sign_init)
#undef EVP_PKEY_verify
#define EVP_PKEY_verify CB_OPENSSL(Crypto, EVP_PKEY_verify)
#undef EVP_PKEY_verify_init
#define EVP_PKEY_verify_init CB_OPENSSL(Crypto, EVP_PKEY_verify_init)
#undef EVP_aes_128_cbc
#define EVP_aes_128_cbc CB_OPENSSL(Crypto, EVP_aes_128_cbc)
#undef EVP_aes_128_ecb
#define EVP_aes_128_ecb CB_OPENSSL(Crypto, EVP_aes_128_ecb)
#undef EVP_aes_256_cbc
#define EVP_aes_256_cbc CB_OPENSSL(Crypto, EVP_aes_256_cbc)
#undef EVP_aes_256_ecb
#define EVP_aes_256_ecb CB_OPENSSL(Crypto, EVP_aes_256_ecb)
#undef EVP_des_ede3_cbc
#define EVP_des_ede3_cbc CB_OPENSSL(Crypto, EVP_des_ede3_cbc)
#undef EVP_des_ede3_ecb
#define EVP_des_ede3_ecb CB_OPENSSL(Crypto, EVP_des_ede3_ecb)
#undef EVP_sha1
#define EVP_sha1 CB_OPENSSL(Crypto, EVP_sha1)
#undef OSSL_PARAM_BLD_free
#define OSSL_PARAM_BLD_free CB_OPENSSL(Crypto, OSSL_PARAM_BLD_free)
#undef OSSL_PARAM_BLD_new
#define OSSL_PARAM_BLD_new CB_OPENSSL(Crypto, OSSL_PARAM_BLD_new)
#undef OSSL_PARAM_BLD_push_BN
#define OSSL_PARAM_BLD_push_BN CB_OPENSSL(Crypto, OSSL_PARAM_BLD_push_BN)
#undef OSSL_PARAM_BLD_to_param
#define OSSL_PARAM_BLD_to_param CB_OPENSSL(Crypto, OSSL_PARAM_BLD_to_param)
#undef OSSL_PARAM_free
#define OSSL_PARAM_free CB_OPENSSL(Crypto, OSSL_PARAM_free)
#undef RAND_bytes
#define RAND_bytes CB_OPENSSL(Crypto, RAND_bytes)
#undef X509_verify_cert_error_string
#define X509_verify_cert_error_string CB_OPENSSL(Crypto, X509_verify_cert_error_string)

#undef SSL_CTX_ctrl
#define SSL_CTX_ctrl CB_OPENSSL(Ssl, SSL_CTX_ctrl)
#undef SSL_CTX_free
#define SSL_CTX_free CB_OPENSSL(Ssl, SSL_CTX_free)
#undef SSL_CTX_new
#define SSL_CTX_new CB_OPENSSL(Ssl, SSL_CTX_new)
#undef SSL_CTX_set_default_verify_paths
#define SSL_CTX_set_default_verify_paths CB_OPENSSL(Ssl, SSL_CTX_set_default_verify_paths)
#undef SSL_CTX_set_verify
#define SSL_CTX_set_verify CB_OPENSSL(Ssl, SSL_CTX_set_verify)
#undef SSL_connect
#define SSL_connect CB_OPENSSL(Ssl, SSL_connect)
#undef SSL_ctrl
#define SSL_ctrl CB_OPENSSL(Ssl, SSL_ctrl)
#undef SSL_free
#define SSL_free CB_OPENSSL(Ssl, SSL_free)
#undef SSL_get_error
#define SSL_get_error CB_OPENSSL(Ssl, SSL_get_error)
#undef SSL_get_verify_result
#define SSL_get_verify_result CB_OPENSSL(Ssl, SSL_get_verify_result)
#undef SSL_new
#define SSL_new CB_OPENSSL(Ssl, SSL_new)
#undef SSL_read
#define SSL_read CB_OPENSSL(Ssl, SSL_read)
#undef SSL_set1_host
#define SSL_set1_host CB_OPENSSL(Ssl, SSL_set1_host)
#undef SSL_set_fd
#define SSL_set_fd CB_OPENSSL(Ssl, SSL_set_fd)
#undef SSL_write
#define SSL_write CB_OPENSSL(Ssl, SSL_write)
#undef TLS_client_method
#define TLS_client_method CB_OPENSSL(Ssl, TLS_client_method)
