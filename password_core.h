#ifndef PASSWORD_CORE_H
#define PASSWORD_CORE_H

#include <cstddef>
#include <string>
#include <vector>

struct PasswordOptions {
    bool lower;
    bool upper;
    bool digits;
    bool symbols;
};

using SecureRandomFillFn = bool (*)(unsigned char* output, std::size_t size);

// Test hook. Production uses OpenSSL RAND_priv_bytes() unless explicitly
// replaced by a test, and reset restores the production implementation.
void set_secure_random_fill_for_tests(SecureRandomFillFn fill_fn);
void reset_secure_random_fill_for_tests();

// Small inputs are hashed deterministically for utility/tests. Real microphone
// captures are validated, conditioned with SHA-256, then mixed with OpenSSL's
// RAND_priv_bytes() output so physical audio is never the sole entropy source.
std::vector<unsigned char> sha256_bytes(const std::vector<unsigned char>& data);

// Legacy function name kept for UI compatibility. The supplied bytes are
// consumed directly as secure entropy and are never expanded by a custom PRNG.
std::string generate_password_from_seed(
    int length,
    const PasswordOptions& options,
    const std::vector<unsigned char>& secure_entropy
);

#endif
