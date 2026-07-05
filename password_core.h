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

std::vector<unsigned char> sha256_bytes(const std::vector<unsigned char>& data);

// Legacy function name kept for UI compatibility. The supplied bytes are
// consumed as conditioned physical entropy and are never expanded by a PRNG.
std::string generate_password_from_seed(
    int length,
    const PasswordOptions& options,
    const std::vector<unsigned char>& physical_entropy
);

#endif
