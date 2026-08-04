#ifndef PASSWORD_CORE_H
#define PASSWORD_CORE_H

#include <string>
#include <vector>

struct PasswordOptions {
    bool lower;
    bool upper;
    bool digits;
    bool symbols;
};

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
