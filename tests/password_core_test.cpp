#include "password_core.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std;

// Inject one allocation failure at a time in this single-threaded test binary.
static thread_local int allocations_left = -1;

void* operator new(size_t size) {
    if (allocations_left == 0) {
        allocations_left = -1;
        throw bad_alloc();
    }
    if (allocations_left > 0) --allocations_left;
    if (void* p = malloc(size ? size : 1)) return p;
    throw bad_alloc();
}

void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

namespace {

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

vector<unsigned char> fixture_entropy(size_t size = 4096) {
    vector<unsigned char> entropy(size);
    for (size_t i = 0; i < size; ++i) {
        entropy[i] = static_cast<unsigned char>((i * 73 + i / 3 + 19) & 0xFF);
    }
    return entropy;
}

bool deterministic_random_fill(unsigned char* output, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        output[i] = static_cast<unsigned char>((i * 29 + 7) & 0xFF);
    }
    return true;
}

bool alternate_random_fill(unsigned char* output, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        output[i] = static_cast<unsigned char>((i * 31 + 11) & 0xFF);
    }
    return true;
}

bool failing_random_fill(unsigned char*, size_t) {
    return false;
}

void expect_runtime_error(const function<void()>& operation, const string& message) {
    try {
        operation();
        fail(message);
    } catch (const runtime_error&) {
    }
}

void test_sha256_bytes() {
    const vector<unsigned char> input = {'a', 'b', 'c'};
    const string digest = to_hex(sha256_bytes(input));
    expect_equal(
        digest,
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256 digest mismatch"
    );
}

void test_medium_input_is_conditioned() {
    set_secure_random_fill_for_tests(deterministic_random_fill);
    const vector<unsigned char> conditioned = sha256_bytes(vector<unsigned char>(128, 7));
    expect(conditioned.size() == 64, "two input chunks must produce two digest blocks");
    reset_secure_random_fill_for_tests();
}

void test_large_capture_is_conditioned_and_mixed() {
    set_secure_random_fill_for_tests(deterministic_random_fill);

    const vector<unsigned char> input = fixture_entropy();
    const vector<unsigned char> conditioned = sha256_bytes(input);

    expect(conditioned.size() == 2048, "each 64-byte capture chunk must produce one mixed digest block");
    reset_secure_random_fill_for_tests();
}

void test_different_system_entropy_changes_output() {
    const vector<unsigned char> input = fixture_entropy();

    set_secure_random_fill_for_tests(deterministic_random_fill);
    const vector<unsigned char> first = sha256_bytes(input);

    set_secure_random_fill_for_tests(alternate_random_fill);
    const vector<unsigned char> second = sha256_bytes(input);

    expect(first != second, "different CSPRNG bytes must change conditioned entropy");
    reset_secure_random_fill_for_tests();
}

void test_random_source_failure_is_rejected() {
    set_secure_random_fill_for_tests(failing_random_fill);
    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(fixture_entropy())); },
        "failed system entropy must abort generation"
    );
    reset_secure_random_fill_for_tests();
}

void test_null_random_hook_restores_production_source() {
    set_secure_random_fill_for_tests(nullptr);
    const vector<unsigned char> conditioned = sha256_bytes(fixture_entropy());
    expect(!conditioned.empty(), "null test hook must restore the production RNG");
    reset_secure_random_fill_for_tests();
}

void test_odd_capture_is_rejected() {
    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(vector<unsigned char>(4097, 1))); },
        "odd-sized microphone capture must be rejected"
    );
}

void test_constant_physical_capture_is_rejected() {
    expect_runtime_error(
        [] { static_cast<void>(sha256_bytes(vector<unsigned char>(4096, 0))); },
        "constant microphone capture must be rejected"
    );
}

void test_low_transition_capture_is_rejected() {
    vector<unsigned char> capture(8192, 0);
    for (size_t sample = 0; sample < 32; ++sample) {
        const int16_t value = static_cast<int16_t>(sample);
        capture[sample * 2] = static_cast<unsigned char>(value & 0xFF);
        capture[sample * 2 + 1] = static_cast<unsigned char>((value >> 8) & 0xFF);
    }

    expect_runtime_error(
        [&capture] { static_cast<void>(sha256_bytes(capture)); },
        "capture with too few transitions must be rejected"
    );
}

void test_long_constant_run_is_rejected() {
    vector<unsigned char> capture = fixture_entropy();
    fill(capture.begin(), capture.begin() + 2048, 0);

    expect_runtime_error(
        [&capture] { static_cast<void>(sha256_bytes(capture)); },
        "capture with an excessive constant run must be rejected"
    );
}

void test_generate_password_with_all_groups() {
    const PasswordOptions options{true, true, true, true};
    const vector<unsigned char> entropy = fixture_entropy();
    const string password = generate_password_from_seed(24, options, entropy);

    expect(password.size() == 24, "password length mismatch");
    expect(contains_any(password, "abcdefghijklmnopqrstuvwxyz"), "missing lowercase");
    expect(contains_any(password, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "missing uppercase");
    expect(contains_any(password, "0123456789"), "missing digit");
    expect(contains_any(password, "!@#$%^&*()-_=+[]{};:,.?/"), "missing symbol");
}

void test_each_single_charset() {
    const vector<unsigned char> entropy = fixture_entropy();
    const vector<pair<PasswordOptions, string>> cases = {
        {{true, false, false, false}, "abcdefghijklmnopqrstuvwxyz"},
        {{false, true, false, false}, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"},
        {{false, false, true, false}, "0123456789"},
        {{false, false, false, true}, "!@#$%^&*()-_=+[]{};:,.?/"}
    };

    for (const auto& test_case : cases) {
        const string password = generate_password_from_seed(40, test_case.first, entropy);
        expect(password.size() == 40, "single charset password length mismatch");
        expect(password.find_first_not_of(test_case.second) == string::npos, "single charset contains unexpected characters");
    }
}

void test_generate_password_length_one() {
    const PasswordOptions options{true, false, false, false};
    const string password = generate_password_from_seed(1, options, {42});

    expect(password.size() == 1, "length-one password mismatch");
    expect(contains_any(password, "abcdefghijklmnopqrstuvwxyz"), "length-one password must stay in charset");
}

void test_character_rejection_path() {
    const PasswordOptions options{false, false, true, false};
    const vector<unsigned char> entropy = {250, 7};
    const string password = generate_password_from_seed(1, options, entropy);
    expect(password == "7", "rejected byte must be skipped before character selection");
}

void test_shuffle_index_rejection_path() {
    const PasswordOptions options{true, true, false, false};
    vector<unsigned char> entropy = {0, 0, 0};
    entropy.insert(entropy.end(), {255, 255, 0, 0, 0, 0});
    const string password = generate_password_from_seed(3, options, entropy);
    expect_equal(password, "Aaa", "shuffle must skip the rejected 16-bit index");
}

void test_generation_refuses_exhausted_entropy() {
    const PasswordOptions options{true, true, true, true};
    expect_runtime_error(
        [&options] { static_cast<void>(generate_password_from_seed(32, options, {1, 2, 3, 4})); },
        "generation must fail instead of expanding exhausted entropy"
    );
}

void test_generate_password_validation_errors() {
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(10, {false, false, false, false}, {1})); },
        "no charset must be rejected"
    );
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(2, {true, true, true, false}, {1, 2, 3})); },
        "length below selected group count must be rejected"
    );
    expect_runtime_error(
        [] { static_cast<void>(generate_password_from_seed(0, {true, false, false, false}, {1})); },
        "non-positive length must be rejected"
    );
}

template<class Operation>
void test_allocation_failures(Operation op, bool invalid = false) {
    for (int i = 0; i < 512; ++i) {
        allocations_left = i;
        try {
            op();
            allocations_left = -1;
            expect(!invalid, "invalid input was accepted");
            return;
        } catch (const bad_alloc&) {
            allocations_left = -1;
        } catch (const runtime_error&) {
            allocations_left = -1;
            if (!invalid) throw;
            return;
        }
    }
    fail("allocation failure sweep did not reach a normal outcome");
}

void test_error_paths() {
    const auto input = fixture_entropy();
    const vector<unsigned char> zeros(4096, 0), odd(4097, 0), medium(65, 1), small(8, 1);
    set_secure_random_fill_for_tests(deterministic_random_fill);
    test_allocation_failures([&]{ sha256_bytes(input); });
    test_allocation_failures([&]{ sha256_bytes(small); });
    test_allocation_failures([&]{ sha256_bytes(odd); }, true);
    test_allocation_failures([&]{ sha256_bytes(zeros); }, true);
    set_secure_random_fill_for_tests(failing_random_fill);
    test_allocation_failures([&]{ sha256_bytes(medium); }, true);
    set_secure_random_fill_for_tests([](unsigned char*, size_t) -> bool {
        throw runtime_error("random provider unavailable");
    });
    expect_runtime_error([&]{ sha256_bytes(medium); }, "provider exceptions must propagate");
    reset_secure_random_fill_for_tests();
    for (int mask = 0; mask < 16; ++mask) {
        PasswordOptions o{bool(mask & 1), bool(mask & 2), bool(mask & 4), bool(mask & 8)};
        test_allocation_failures([&]{ generate_password_from_seed(32, o, input); }, mask == 0);
    }
    PasswordOptions all{true, true, true, true};
    for (int n : {0, 1, 32}) {
        test_allocation_failures([&]{ generate_password_from_seed(n, all, small); }, true);
    }
    expect_runtime_error([&]{ generate_password_from_seed(4, all, {}); }, "empty seed");
    expect_runtime_error([&]{ generate_password_from_seed(4, all, {0,0,0,0}); }, "shuffle exhausted");
}

}  // namespace

int main() {
    test_error_paths();
    test_sha256_bytes();
    test_medium_input_is_conditioned();
    test_large_capture_is_conditioned_and_mixed();
    test_different_system_entropy_changes_output();
    test_random_source_failure_is_rejected();
    test_null_random_hook_restores_production_source();
    test_odd_capture_is_rejected();
    test_constant_physical_capture_is_rejected();
    test_low_transition_capture_is_rejected();
    test_long_constant_run_is_rejected();
    test_generate_password_with_all_groups();
    test_each_single_charset();
    test_generate_password_length_one();
    test_character_rejection_path();
    test_shuffle_index_rejection_path();
    test_generation_refuses_exhausted_entropy();
    test_generate_password_validation_errors();

    cout << "All password core tests passed." << '\n';
    return 0;
}
