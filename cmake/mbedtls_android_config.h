// Falcon's Mbed TLS configuration for Android (MBEDTLS_USER_CONFIG_FILE).
// Provides TLS 1.2 + Mozilla CA verification, SHA-1, SHA-256, AES-128-CFB8, and RSA PKCS#1 v1.5
// using standard POSIX / Android bionic entropy without needing external OpenSSL.
#undef MBEDTLS_SSL_PROTO_TLS1_3
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#define MBEDTLS_CIPHER_MODE_CFB
#define MBEDTLS_AES_C
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_RSA_C
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_OID_C
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ENTROPY_HARDWARE_ALT
