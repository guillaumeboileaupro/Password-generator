#include "password_core.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;

namespace {

unsigned char g_fill_value = 0;

void fail(const string& message) {
    cerr << "TEST FAILURE: " << message << '\n';
    exit(1);
}

void expect(bool condition, const string& message) {
    if (!condition) {
        fail(message);
    }
}

void expect_equal(const string& actual, const string& expected, const string& message) {
    if (actual != expected) {
        fail(message + " | actual=" + actual + " expected=" + expected);
    }
}

template <typename Function>
void expect_runtime_error(Function function, const string& message) {
    try {
        function();
        fail(message);
    } catch (const runtime_error&) {
    }
}

bool deterministic_random_fill(unsigned char* output, size_t size) {
    fill(output, output + size, g_fill_value);
    return true;
}

bool failing_random_fill(unsigned char*, size_t) {
    return false;
}

string to_hex(const vector<unsigned char>& data) {
    static const char* hex = "0123456789abcdef";
    string output;
    output.reserve(data.size() * 2);

    for (unsigned char value : data) {
        output.push_back(hex[value >> 4]);
        output.push_back(hex[value & 0x0F]);
    }

    return output;
}

bool contains_any(const string& value, const string& charset) {
    for (char ch : value) {
        if (charset.find(ch) != string::npos) {
            return true;
        }
    }
    return false;
}

vector<unsigned char> samples_to_bytes(const vector<int16_t>& samples) {
    vector<unsigned char> bytes;
    bytes.reserve(samples.size() * 2);
    for (int16_t sample : samples) {
        const uint16_t value = static_cast<uint16_t>(sample);
        bytes.push_back(static_cast<unsigned char>(value & 0xFF));
        bytes.push_back(static_cast<unsigned char>(value >> 8));
    }
    return bytes;
}

vector<unsigned char> fixture_entropy(size_t size = 4096) {
    vector<unsigned char> entropy(size);
    for (size_t i = 0; i < size; ++i) {
        entropy[i] = static_cast<unsigned char>((i * 73 + i / 3 + 19) & 0xFF);
    }
    return entropy;
}

void test_sha256_bytes() {
    const vector<unsigned char> input = {'a', 'b', 'c'};
    expect_equal(
        to_hex(sha256_bytes(input)),
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256 digest mismatch"
    );
}

void test_partial_chunk_is_conditioned() {
    set_secure_random_fill_for_tests(deterministic_random_fill);
    g_fill_value = 0;

    const vector<unsigned char> input(65, 7);
    const vector<unsigned char> conditioned = sha256_bytes(input);
    expect(conditioned.size() == 64, "65 bytes must produce two SHA-256 blocks");
}

void test_large_capture_is_conditioned_and_mixed() {
    set_secure_random_fill_for_tests(deterministic_random_fill);
    const vector<unsigned char> input = fixture_entropy();

    g_fill_value = 0;
    const vector<unsigned char> first = sha256_bytes(input);
    g_fill_value = 0xA5;
    const vector<unsigned char> second = sha256_bytes(input);

    expect(first.size() == 2048, "each 64-byte capture chunk must produce one digest block");
    expect(first != second, "different CSPRNG bytes must change conditioned entropy");
}

void test_secure_random_failure_is_reported() {
    set_secure_random_fill_for_tests(failing_random_fill);
    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(vector<unsigned char>(65, 1))); },
        "CSPRNG failure must abort entropy conditioning"
    );
    set_secure_random_fill_for_tests(nullptr);
}

void test_capture_shape_is_validated() {
    set_secure_random_fill_for_tests(deterministic_random_fill);

    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(vector<unsigned char>(4097, 1))); },
        "odd microphone capture must be rejected"
    );

    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(vector<unsigned char>(4096, 0))); },
        "constant microphone capture must be rejected"
    );

    vector<int16_t> low_transition_samples;
    for (int value = 0; value < 32; ++value) {
        low_transition_samples.insert(low_transition_samples.end(), 64, static_cast<int16_t>(value));
    }
    expect_runtime_error(
        [&] { static_cast<void>(sha256_bytes(samples_to_bytes(low_transition_samples))); },
        "capture with too few transitions must be rejected"
    );

    vector<int16_t> long_run_samples(600, 0);
    for (int value = 1; value <= 1448; ++value) {
        long_run_samples.push_back(static_cast<int16_t>(value));
    }
    expect_runtime_error(
        [&] { static_cast<void>(sha256_bytes(samples_to_bytes(long_run_samples))); },
        "capture with an excessive constant run must be rejected"
    );
}

void test_all_character_groups_and_each_individual_group() {
    set_secure_random_fill_for_tests(deterministic_random_fill);
    g_fill_value = 0x5A;
    const vector<unsigned char> entropy = sha256_bytes(fixture_entropy());

    const PasswordOptions all{true, true, true, true};
    const string password = generate_password_from_seed(24, all, entropy);
    expect(password.size() == 24, "password length mismatch");
    expect(contains_any(password, "abcdefghijklmnopqrstuvwxyz"), "missing lowercase");
    expect(contains_any(password, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "missing uppercase");
    expect(contains_any(password, "0123456789"), "missing digit");
    expect(contains_any(password, "!@#$%^&*()-_=+[]{};:,.?/"), "missing symbol");

    const vector<pair<PasswordOptions, string>> individual_groups = {
        {{true, false, false, false}, "abcdefghijklmnopqrstuvwxyz"},
        {{false, true, false, false}, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"},
        {{false, false, true, false}, "0123456789"},
        {{false, false, false, true}, "!@#$%^&*()-_=+[]{};:,.?/"}
    };

    for (const auto& group : individual_groups) {
        const string generated = generate_password_from_seed(1, group.first, {42});
        expect(generated.find_first_not_of(group.second) == string::npos, "single group generated an invalid character");
    }
}

void test_character_and_shuffle_rejection_sampling() {
    const PasswordOptions digits{false, false, true, false};
    const string digit = generate_password_from_seed(1, digits, {255, 3});
    expect_equal(digit, "3", "character rejection sampling must skip out-of-range bytes");

    const PasswordOptions lower{true, false, false, false};
    const vector<unsigned char> entropy = {0, 1, 2, 255, 255, 0, 0, 0, 0};
    const string password = generate_password_from_seed(3, lower, entropy);
    expect(password.size() == 3, "shuffle rejection path must still complete");
}

void test_generation_errors() {
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(32, {true, true, true, true}, {1, 2, 3, 4})); },
        "generation must not expand exhausted entropy"
    );
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(10, {false, false, false, false}, {1})); },
        "generation without a charset must fail"
    );
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(2, {true, true, true, false}, {1, 2, 3})); },
        "length shorter than selected groups must fail"
    );
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(0, {true, false, false, false}, {1})); },
        "non-positive length must fail"
    );
}

}  // namespace

int main() {
    test_sha256_bytes();
    test_partial_chunk_is_conditioned();
    test_large_capture_is_conditioned_and_mixed();
    test_secure_random_failure_is_reported();
    test_capture_shape_is_validated();
    test_all_character_groups_and_each_individual_group();
    test_character_and_shuffle_rejection_sampling();
    test_generation_errors();

    reset_secure_random_fill_for_tests();
    cout << "All password core tests passed." << '\n';
    return 0;
}
