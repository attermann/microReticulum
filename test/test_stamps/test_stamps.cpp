#include <unity.h>

#include "microReticulum/Bytes.h"
#include "microReticulum/Cryptography/Stamps.h"
#include "microReticulum/Cryptography/X25519.h"

#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>

using namespace RNS;

// Reference vectors generated with Python RNS 1.6.2 (RNS.Stamps)
static Bytes make_workblock() {
	Bytes data;
	uint8_t* buf = data.writable(90);
	for (size_t i = 0; i < 90; ++i) buf[i] = (uint8_t)i;
	return data;
}
static const Bytes WORKBLOCK = make_workblock();

struct StampValueVector {
	const char* stamp;
	double value;
};

static const StampValueVector STAMP_VALUE_VECTORS[] = {
	{"000102030405060708090a0b0c0d", 0.48828125},
	{"0708090a0b0c0d0e0f1011121314", 2.078125},
	{"0e0f101112131415161718191a1b", 6.06640625},
	{"15161718191a1b1c1d1e1f202122", 0.05859375},
	{"1c1d1e1f20212223242526272829", 0.96484375},
};

struct CostVector {
	double cost;
	const char* cost_bytes;
	const char* target;	// variable-length big-endian, as emitted by Python
};

static const CostVector COST_VECTORS[] = {
	{0.0,  "0000", "010000000000000000000000000000000000000000000000000000000000000000"},
	{1.0,  "0100", "8000000000000000000000000000000000000000000000000000000000000000"},
	{5.25, "0540", "06ba27e656000000000000000000000000000000000000000000000000000000"},
	{12.5, "0c80", "0b504f333c0000000000000000000000000000000000000000000000000000"},
	{15.8, "0fcd", "0125e857118000000000000000000000000000000000000000000000000000"},
	{23.5, "1780", "016a09e66780000000000000000000000000000000000000000000000000"},
	{25.0, "1900", "8000000000000000000000000000000000000000000000000000000000"},
	{100.0, "6400", "1000000000000000000000000000000000000000"},
};

static Bytes from_hex(const char* hex) {
	Bytes data;
	size_t len = strlen(hex) / 2;
	uint8_t* buf = data.writable(len);
	for (size_t i = 0; i < len; ++i) {
		unsigned int b;
		sscanf(hex + 2 * i, "%2x", &b);
		buf[i] = (uint8_t)b;
	}
	return data;
}

// Python emits variable-length big-endian targets; pad left to 33 bytes
static Bytes padded_target(const char* hex) {
	Bytes raw = from_hex(hex);
	Bytes target;
	uint8_t* buf = target.writable(33);
	memset(buf, 0, 33);
	memcpy(buf + 33 - raw.size(), raw.data(), raw.size());
	return target;
}

void testCostBytes() {
	for (const CostVector& vector : COST_VECTORS) {
		Bytes expected = from_hex(vector.cost_bytes);
		Bytes actual = Cryptography::Stamps::cost_to_bytes(vector.cost);
		TEST_ASSERT_TRUE_MESSAGE(expected == actual, vector.cost_bytes);
		TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)Cryptography::Stamps::cost_to_fp(vector.cost), Cryptography::Stamps::fp_from_bytes(actual), vector.cost_bytes);
		TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)Cryptography::Stamps::cost_to_fp(vector.cost), (uint32_t)Cryptography::Stamps::cost_to_fp(Cryptography::Stamps::quantize_cost(vector.cost)), vector.cost_bytes);
	}
}

void testTargets() {
	for (const CostVector& vector : COST_VECTORS) {
		Bytes expected = padded_target(vector.target);
		Bytes actual = Cryptography::Stamps::target_from_cost(vector.cost);
		if (!(expected == actual)) {
			ptrdiff_t diff = -1;
			for (size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
				if (expected.data()[i] != actual.data()[i]) { diff = i; break; }
			}
			printf("target mismatch for %g at byte %td\nexpected: %s\nactual:   %s\n", vector.cost, diff, expected.toHex().c_str(), actual.toHex().c_str());
		}
		TEST_ASSERT_EQUAL_size_t_MESSAGE(33, actual.size(), vector.target);
		TEST_ASSERT_TRUE_MESSAGE(expected == actual, vector.target);
	}
}

void testStampValues() {
	for (const StampValueVector& vector : STAMP_VALUE_VECTORS) {
		Bytes stamp = from_hex(vector.stamp);
		double value = Cryptography::Stamps::stamp_value(WORKBLOCK, stamp);
		// Values are exact binary fractions; compare on the fixed-point grid
		TEST_ASSERT_EQUAL_UINT32_MESSAGE((uint32_t)lround(vector.value * 256), (uint32_t)lround(value * 256), vector.stamp);
	}
}

void testPythonGeneratedStamp() {
	// Generated with Python RNS 1.6.2: generate_stamp(material, 10.0, expand_rounds=0, size=14)
	Bytes material = from_hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
	Bytes stamp = from_hex("96c6e777caeba627ffe6cd0e33e4");
	TEST_ASSERT_TRUE(Cryptography::Stamps::stamp_valid(stamp, 10.0, material));
	TEST_ASSERT_EQUAL_UINT32((uint32_t)lround(11.1015625 * 256), (uint32_t)lround(Cryptography::Stamps::stamp_value(material, stamp) * 256));
	TEST_ASSERT_FALSE(Cryptography::Stamps::stamp_valid(stamp, 12.0, material));
}

void testMineStamp() {
	// Cost 8 requires on average 256 trials
	Bytes stamp;
	double value = 0;
	uint32_t rounds = 0;
	TEST_ASSERT_TRUE(Cryptography::Stamps::mine_stamp(WORKBLOCK, 8.0, 14, []() { return false; }, stamp, value, rounds));
	TEST_ASSERT_EQUAL_size_t(14, stamp.size());
	TEST_ASSERT_TRUE(Cryptography::Stamps::stamp_valid(stamp, 8.0, WORKBLOCK));
	TEST_ASSERT_TRUE(value >= 8.0);
	TEST_ASSERT_TRUE(rounds > 0);
}

void testPythonStampedKey() {
	// Generated with Python RNS 1.6.2: generate_stamped_key(material, 12.0)
	// The public key acts as the stamp for the material
	Bytes material = from_hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f2021222324252627");
	Bytes prv = from_hex("d080627c882e137795ea834f3a345c30598528d01285c1183a57e0ce2e305e4e");
	Bytes pub = from_hex("28b2d5b9dbd0b714fefc98608cab62943ab02ca7ae3c13fc4bc737e9e37e6d71");
	TEST_ASSERT_TRUE(Cryptography::Stamps::stamp_valid(pub, 12.0, material));
	TEST_ASSERT_EQUAL_UINT32((uint32_t)lround(12.0625 * 256), (uint32_t)lround(Cryptography::Stamps::stamp_value(material, pub) * 256));
	// The mined keypair must be loadable and derive the stamped public key
	Cryptography::X25519PrivateKey::Ptr key = Cryptography::X25519PrivateKey::from_private_bytes(prv);
	TEST_ASSERT_TRUE(pub == key->public_key()->public_bytes());
}

void testMineStampedKey() {
	// Cost 8 requires on average 256 key generations
	Bytes prv;
	Bytes pub;
	double value = 0;
	uint32_t rounds = 0;
	Bytes material = WORKBLOCK.left(32);
	TEST_ASSERT_TRUE(Cryptography::Stamps::mine_stamped_key(material, 8.0, []() { return false; }, prv, pub, value, rounds));
	TEST_ASSERT_EQUAL_size_t(32, prv.size());
	TEST_ASSERT_EQUAL_size_t(32, pub.size());
	// The public key acts as the stamp for the material
	TEST_ASSERT_TRUE(Cryptography::Stamps::stamp_valid(pub, 8.0, material));
	TEST_ASSERT_TRUE(value >= 8.0);
	// The mined keypair must be loadable and derive the stamped public key
	Cryptography::X25519PrivateKey::Ptr key = Cryptography::X25519PrivateKey::from_private_bytes(prv);
	TEST_ASSERT_TRUE(pub == key->public_key()->public_bytes());
	// The returned private bytes must already be RFC 7748-clamped: key
	// reconstruction paths that clamp on load must derive the same public
	// key the stamp was mined for
	uint8_t scalar[32];
	memcpy(scalar, prv.data(), 32);
	scalar[0] &= 0xF8;
	scalar[31] = (scalar[31] & 0x7F) | 0x40;
	Bytes clamped(scalar, 32);
	TEST_ASSERT_TRUE(clamped == prv);
	Cryptography::X25519PrivateKey::Ptr clamped_key = Cryptography::X25519PrivateKey::from_private_bytes(clamped);
	TEST_ASSERT_TRUE(pub == clamped_key->public_key()->public_bytes());
}

void testAbort() {
	// An immediately-aborted search must not report success
	Bytes stamp;
	double value = 0;
	uint32_t rounds = 0;
	TEST_ASSERT_FALSE(Cryptography::Stamps::mine_stamp(WORKBLOCK, 32.0, 14, []() { return true; }, stamp, value, rounds));
}

void setUp(void) {
}

void tearDown(void) {
}

int runUnityTests(void) {
    UNITY_BEGIN();
	RUN_TEST(testCostBytes);
	RUN_TEST(testTargets);
	RUN_TEST(testStampValues);
	RUN_TEST(testPythonGeneratedStamp);
	RUN_TEST(testPythonStampedKey);
	RUN_TEST(testMineStamp);
	RUN_TEST(testMineStampedKey);
	RUN_TEST(testAbort);
    return UNITY_END();
}

int main(void) {
    return runUnityTests();
}

#ifdef ARDUINO
void setup() {
    delay(2000);
    runUnityTests();
}
void loop() {}
#endif

void app_main() {
    runUnityTests();
}
