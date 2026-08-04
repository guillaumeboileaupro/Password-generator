#include "password_core.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;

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

void test_sha256_bytes() {
    const vector<unsigned char> input = {'a', 'b', 'c'};
    const string digest = to_hex(sha256_bytes(input));
    expect_equal(
        digest,
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "sha256 digest mismatch"
    );
}

void test_large_capture_is_conditioned_without_counter_expansion() {
    const vector<unsigned char> input = fixture_entropy();
    const vector<unsigned char> conditioned = sha256_bytes(input);

    expect(conditioned.size() == 2048, "each fresh 64-byte capture chunk must produce one mixed digest block");
}

void test_large_capture_is_mixed_with_fresh_system_entropy() {
    const vector<unsigned char> input = fixture_entropy();
    const vector<unsigned char> first = sha256_bytes(input);
    const vector<unsigned char> second = sha256_bytes(input);

    expect(first != second, "the same microphone capture must be mixed with fresh system CSPRNG output");
}

void test_constant_physical_capture_is_rejected() {
    const vector<unsigned char> silent_capture(4096, 0);

    try {
        static_cast<void>(sha256_bytes(silent_capture));
        fail("constant microphone capture must be rejected");
    } catch (const runtime_error&) {
    }
}

void test_generate_password_from_physical_entropy_with_all_groups() {
    const PasswordOptions options{true, true, true, true};
    const vector<unsigned char> entropy = sha256_bytes(fixture_entropy());
    const string password = generate_password_from_seed(24, options, entropy);

    expect(password.size() == 24, "password length mismatch");
    expect(contains_any(password, "abcdefghijklmnopqrstuvwxyz"), "missing lowercase");
    expect(contains_any(password, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"), "missing uppercase");
    expect(contains_any(password, "0123456789"), "missing digit");
    expect(contains_any(password, "!@#$%^&*()-_=+[]{};:,.?/"), "missing symbol");
}

void test_generate_password_single_charset() {
    const PasswordOptions options{false, false, true, false};
    const vector<unsigned char> entropy = sha256_bytes(fixture_entropy());
    const string password = generate_password_from_seed(40, options, entropy);

    expect(password.size() == 40, "single charset password length mismatch");
    expect(password.find_first_not_of("0123456789") == string::npos, "single charset password contains unexpected characters");
}

void test_generate_password_length_one() {
    const PasswordOptions options{true, false, false, false};
    const vector<unsigned char> entropy = {42};
    const string password = generate_password_from_seed(1, options, entropy);

    expect(password.size() == 1, "length-one password mismatch");
    expect(contains_any(password, "abcdefghijklmnopqrstuvwxyz"), "length-one password must stay in charset");
}

void test_generation_refuses_to_expand_exhausted_entropy() {
    const PasswordOptions options{true, true, true, true};
    const vector<unsigned char> entropy = {1, 2, 3, 4};

    try {
        static_cast<void>(generate_password_from_seed(32, options, entropy));
        fail("generation must fail instead of pseudo-randomly expanding exhausted entropy");
    } catch (const runtime_error&) {
    }
}

void test_generate_password_throws_without_charset() {
    const PasswordOptions options{false, false, false, false};
    const vector<unsigned char> entropy = {1};

    try {
        static_cast<void>(generate_password_from_seed(10, options, entropy));
        fail("expected exception when no charset is selected");
    } catch (const runtime_error&) {
    }
}

void test_generate_password_throws_when_length_is_too_short() {
    const PasswordOptions options{true, true, true, false};
    const vector<unsigned char> entropy = {1, 2, 3};

    try {
        static_cast<void>(generate_password_from_seed(2, options, entropy));
        fail("expected exception when length is too short");
    } catch (const runtime_error&) {
    }
}

void test_generate_password_throws_when_length_is_non_positive() {
    const PasswordOptions options{true, false, false, false};
    const vector<unsigned char> entropy = {1, 2, 3};

    try {
        static_cast<void>(generate_password_from_seed(0, options, entropy));
        fail("expected exception when length is non positive");
    } catch (const runtime_error&) {
    }
}

}  // namespace

int main() {
    test_sha256_bytes();
    test_large_capture_is_conditioned_without_counter_expansion();
    test_large_capture_is_mixed_with_fresh_system_entropy();
    test_constant_physical_capture_is_rejected();
    test_generate_password_from_physical_entropy_with_all_groups();
    test_generate_password_single_charset();
    test_generate_password_length_one();
    test_generation_refuses_to_expand_exhausted_entropy();
    test_generate_password_throws_without_charset();
    test_generate_password_throws_when_length_is_too_short();
    test_generate_password_throws_when_length_is_non_positive();

    cout << "All password core tests passed." << '\n';
    return 0;
}
