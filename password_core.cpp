#include "password_core.h"

#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

using namespace std;

namespace {

constexpr size_t kEntropyChunkSize = 64;
constexpr size_t kMinimumPhysicalCaptureBytes = 4096;
constexpr size_t kMinimumDistinctSamples = 32;

bool openssl_secure_random_fill(unsigned char* output, size_t size) {
    return size == 0 || RAND_priv_bytes(output, static_cast<int>(size)) == 1;
}

SecureRandomFillFn g_secure_random_fill = openssl_secure_random_fill;

string build_charset(const PasswordOptions& options, vector<string>& subsets) {
    string charset;

    if (options.lower) {
        subsets.emplace_back("abcdefghijklmnopqrstuvwxyz");
        charset += subsets.back();
    }
    if (options.upper) {
        subsets.emplace_back("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        charset += subsets.back();
    }
    if (options.digits) {
        subsets.emplace_back("0123456789");
        charset += subsets.back();
    }
    if (options.symbols) {
        subsets.emplace_back("!@#$%^&*()-_=+[]{};:,.?/");
        charset += subsets.back();
    }

    return charset;
}

vector<unsigned char> sha256_digest(const unsigned char* data, size_t size) {
    vector<unsigned char> hash(SHA256_DIGEST_LENGTH);
    SHA256(data, size, hash.data());
    return hash;
}

void secure_cleanse(vector<unsigned char>& data) noexcept {
    OPENSSL_cleanse(data.data(), data.size());
    data.clear();
}

vector<unsigned char> system_random_bytes(size_t size) {
    vector<unsigned char> output(size);
    if (!g_secure_random_fill(output.data(), output.size())) {
        secure_cleanse(output);
        throw runtime_error("Unable to obtain secure system entropy. / Impossible d'obtenir l'entropie securisee du systeme.");
    }
    return output;
}

int16_t read_sample(const vector<unsigned char>& data, size_t sample_index) {
    const size_t byte_index = sample_index * 2;
    const uint16_t low = data[byte_index];
    const uint16_t high = static_cast<uint16_t>(data[byte_index + 1]) << 8;
    return static_cast<int16_t>(low | high);
}

void validate_physical_capture(const vector<unsigned char>& data) {
    // Smaller inputs are used for byte conditioning, not as physical captures.
    if (data.size() < kMinimumPhysicalCaptureBytes) {
        return;
    }
    if (data.size() % 2 != 0) {
        throw runtime_error("Microphone capture is too short or malformed. / La capture du microphone est trop courte ou invalide.");
    }

    const size_t sample_count = data.size() / 2;
    unordered_set<int16_t> distinct_samples;
    distinct_samples.reserve(kMinimumDistinctSamples * 2);

    int16_t previous = read_sample(data, 0);
    distinct_samples.insert(previous);

    size_t transitions = 0;
    size_t current_run = 1;
    size_t longest_run = 1;

    for (size_t i = 1; i < sample_count; ++i) {
        const int16_t sample = read_sample(data, i);
        distinct_samples.insert(sample);

        if (sample == previous) {
            ++current_run;
            longest_run = max(longest_run, current_run);
        } else {
            ++transitions;
            current_run = 1;
            previous = sample;
        }
    }

    const size_t minimum_transitions = max<size_t>(32, sample_count / 100);
    if (distinct_samples.size() < kMinimumDistinctSamples
        || transitions < minimum_transitions
        || longest_run > sample_count / 4) {
        throw runtime_error("Microphone signal has insufficient physical variation. / Le signal du microphone manque de variation physique.");
    }
}

class EntropyReader {
public:
    explicit EntropyReader(const vector<unsigned char>& entropy)
        : entropy_(entropy) {
    }

    unsigned char next_byte() {
        if (index_ >= entropy_.size()) {
            throw runtime_error("Not enough secure entropy. / Pas assez d'entropie securisee.");
        }
        return entropy_[index_++];
    }

    uint16_t next_u16() {
        const uint16_t high = next_byte();
        const uint16_t low = next_byte();
        return static_cast<uint16_t>((high << 8) | low);
    }

private:
    const vector<unsigned char>& entropy_;
    size_t index_ = 0;
};

char draw_without_bias(const string& charset, EntropyReader& entropy) {
    const unsigned int charset_size = static_cast<unsigned int>(charset.size());
    const unsigned int limit = 256 - (256 % charset_size);

    while (true) {
        const unsigned char value = entropy.next_byte();
        if (value < limit) {
            return charset[value % charset_size];
        }
    }
}

size_t draw_index_without_bias(size_t bound, EntropyReader& entropy) {
    const uint32_t range = 1u << 16;
    const uint32_t limit = range - (range % static_cast<uint32_t>(bound));

    while (true) {
        const uint16_t value = entropy.next_u16();
        if (value < limit) {
            return value % bound;
        }
    }
}

void shuffle_password(string& password, EntropyReader& entropy) {
    if (password.size() < 2) {
        return;
    }

    for (size_t i = password.size() - 1; i > 0; --i) {
        swap(password[i], password[draw_index_without_bias(i + 1, entropy)]);
    }
}

}  // namespace

void set_secure_random_fill_for_tests(SecureRandomFillFn fill_fn) {
    g_secure_random_fill = fill_fn != nullptr ? fill_fn : openssl_secure_random_fill;
}

void reset_secure_random_fill_for_tests() {
    g_secure_random_fill = openssl_secure_random_fill;
}

vector<unsigned char> sha256_bytes(const vector<unsigned char>& data) {
    if (data.size() <= kEntropyChunkSize) {
        return sha256_digest(data.data(), data.size());
    }

    validate_physical_capture(data);

    vector<unsigned char> conditioned_entropy;
    const size_t chunk_count = (data.size() + kEntropyChunkSize - 1) / kEntropyChunkSize;
    conditioned_entropy.reserve(chunk_count * SHA256_DIGEST_LENGTH);

    for (size_t offset = 0; offset < data.size(); offset += kEntropyChunkSize) {
        const size_t chunk_size = min(kEntropyChunkSize, data.size() - offset);
        vector<unsigned char> digest = sha256_digest(data.data() + offset, chunk_size);
        conditioned_entropy.insert(conditioned_entropy.end(), digest.begin(), digest.end());
        secure_cleanse(digest);
    }

    vector<unsigned char> system_entropy = system_random_bytes(conditioned_entropy.size());
    for (size_t i = 0; i < conditioned_entropy.size(); ++i) {
        conditioned_entropy[i] ^= system_entropy[i];
    }
    secure_cleanse(system_entropy);

    return conditioned_entropy;
}

string generate_password_from_seed(
    int length,
    const PasswordOptions& options,
    const vector<unsigned char>& secure_entropy
) {
    vector<string> subsets;
    const string charset = build_charset(options, subsets);

    if (charset.empty()) {
        throw runtime_error("Select at least one character type. / Choisis au moins un type de caractere.");
    }

    if (length <= 0) {
        throw runtime_error("Password length must be positive. / La longueur doit etre positive.");
    }

    if (length < static_cast<int>(subsets.size())) {
        throw runtime_error("Length must cover every selected character type. / La longueur doit couvrir chaque type de caractere choisi.");
    }

    EntropyReader entropy(secure_entropy);
    string password;
    password.reserve(length);

    for (const string& subset : subsets) {
        password += draw_without_bias(subset, entropy);
    }

    while (static_cast<int>(password.size()) < length) {
        password += draw_without_bias(charset, entropy);
    }

    shuffle_password(password, entropy);
    return password;
}
