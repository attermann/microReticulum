#include <unity.h>

#include "microReticulum/Bytes.h"
#include "microReticulum/Identity.h"
#include "microReticulum/Packet.h"
#include "microReticulum/Utilities/Crc.h"
#include "microReticulum/Cryptography/HMAC.h"
#include "microReticulum/Cryptography/PKCS7.h"

#include <string.h>
#include <vector>
#include <unistd.h>
#include <time.h>
#include <stdint.h>
#include <sys/time.h>
#include <stdio.h>

// Imported from Crypto.cpp
// Computes CRC-8/HITAG checksum
// CBA Doesn't appear to support incremental checksum building
extern uint8_t crypto_crc8(uint8_t tag, const void *data, unsigned size);

void testHMAC() {

	{
		const char keystr[] = "key";
		const char datastr[] = "The quick brown fox jumps over the lazy dog";
		const uint8_t hasharr[] = {
			0xf7, 0xbc, 0x83, 0xf4, 0x30, 0x53, 0x84, 0x24,
			0xb1, 0x32, 0x98, 0xe6, 0xaa, 0x6f, 0xb1, 0x43,
			0xef, 0x4d, 0x59, 0xa1, 0x49, 0x46, 0x17, 0x59,
			0x97, 0x47, 0x9d, 0xbc, 0x2d, 0x1a, 0x3c, 0xd8
		};
		RNS::Bytes key(keystr);
		RNS::Bytes data(datastr);
		RNS::Bytes hash(hasharr, sizeof(hasharr));
		//TRACEF("expected hash: %s", hash.toHex().c_str());
		RNS::Cryptography::HMAC hmac(key, data);
		RNS::Bytes result = hmac.digest();
		//TRACEF("result hash:   %s", result.toHex().c_str());
		TEST_ASSERT_EQUAL_INT(0, memcmp(hash.data(), result.data(), result.size()));
	}
}

void testPKCS7() {
	
	const uint8_t str[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

	// test buffer of half blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE / 2;
		RNS::Bytes bytes(str, len);
		bytes = RNS::Cryptography::PKCS7::pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE, bytes.size());

		bytes = RNS::Cryptography::PKCS7::unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}

	// test buffer of one less blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE - 1;
		RNS::Bytes bytes(str, len);
		bytes = RNS::Cryptography::PKCS7::pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE, bytes.size());

		bytes = RNS::Cryptography::PKCS7::unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}

	// test buffer of blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE;
		RNS::Bytes bytes(str, len);
		bytes = RNS::Cryptography::PKCS7::pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE * 2, bytes.size());

		bytes = RNS::Cryptography::PKCS7::unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}

	// test inplace buffer of half blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE / 2;
		RNS::Bytes bytes(str, len);
		RNS::Cryptography::PKCS7::inplace_pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE, bytes.size());

		RNS::Cryptography::PKCS7::inplace_unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}

	// test inplace buffer of one less blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE - 1;
		RNS::Bytes bytes(str, len);
		RNS::Cryptography::PKCS7::inplace_pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE, bytes.size());

		RNS::Cryptography::PKCS7::inplace_unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}

	// test inplace buffer of blocksize
	{
		size_t len = RNS::Cryptography::PKCS7::BLOCKSIZE;
		RNS::Bytes bytes(str, len);
		RNS::Cryptography::PKCS7::inplace_pad(bytes);
		TEST_ASSERT_EQUAL_size_t(RNS::Cryptography::PKCS7::BLOCKSIZE * 2, bytes.size());

		RNS::Cryptography::PKCS7::inplace_unpad(bytes);
		TEST_ASSERT_EQUAL_size_t(len, bytes.size());
		TEST_ASSERT_EQUAL_INT(0, memcmp(bytes.data(), str, len));
	}
}

void testCrc8() {
	char data[32];
	uint8_t crc;

	strcpy(data, "foo");
	crc = crypto_crc8(0, data, strlen(data));
	TEST_ASSERT_EQUAL_UINT8(0x48, crc);

	strcpy(data, "bar");
	crc = crypto_crc8(0, data, strlen(data));
	TEST_ASSERT_EQUAL_UINT8(0xED, crc);

	strcpy(data, "foo");
	crc = crypto_crc8(0, data, strlen(data));
	TEST_ASSERT_EQUAL_UINT8(0x48, crc);

	strcpy(data, "foobarfoo");
	crc = crypto_crc8(0, data, strlen(data));
	TEST_ASSERT_EQUAL_UINT8(0x00, crc);

}

void testCrc32() {
	char data[16];
	uint32_t crc;

	strcpy(data, "foo");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0x8C736521, crc);

	strcpy(data, "bar");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0x76FF8CAA, crc);

	strcpy(data, "foo");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0x8C736521, crc);

	strcpy(data, "foobarfoo");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0xEE2F4613, crc);
}

void testIncrementalCrc32() {
	char data[16];
	uint32_t crc;

	strcpy(data, "foo");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0x8C736521, crc);

	strcpy(data, "bar");
	crc = RNS::Utilities::Crc::crc32(crc, data);
	TEST_ASSERT_EQUAL_UINT32(0x9EF61F95, crc);

	strcpy(data, "foo");
	crc = RNS::Utilities::Crc::crc32(crc, data);
	TEST_ASSERT_EQUAL_UINT32(0xEE2F4613, crc);

	strcpy(data, "foobarfoo");
	crc = RNS::Utilities::Crc::crc32(0, data);
	TEST_ASSERT_EQUAL_UINT32(0xEE2F4613, crc);
}

void testByteCrc32() {
	char data[16];
	strcpy(data, "foobarfoo");

	uint32_t crc = 0;
	for (int i = 0; i < strlen(data); i++) {
		crc = RNS::Utilities::Crc::crc32(crc, data[i]);
	}
	TEST_ASSERT_EQUAL_UINT32(0xEE2F4613, crc);
}

void testIdentityValidate() {
	RNS::Identity identity(true);
	RNS::Bytes message("the quick brown fox jumps over the lazy dog");

	RNS::Bytes signature = identity.sign(message);
	TEST_ASSERT_TRUE(identity.validate(signature, message));

	// A signature with a flipped byte must not validate.
	std::vector<uint8_t> tampered(signature.data(), signature.data() + signature.size());
	tampered[0] ^= 0xFF;
	RNS::Bytes bad_signature(tampered.data(), tampered.size());
	TEST_ASSERT_FALSE(identity.validate(bad_signature, message));

	// A valid signature against a different message must not validate.
	RNS::Bytes other_message("the quick brown fox jumps over the lazy cat");
	TEST_ASSERT_FALSE(identity.validate(signature, other_message));
}

// Keys held outside the process (a secure element, an HSM): the key objects only know their
// public halves and hand sign() / exchange() to wherever the private key lives. Here that
// "elsewhere" is a software key, so the results can be checked against an ordinary identity.
class DelegatingX25519PrivateKey : public RNS::Cryptography::X25519PrivateKey {
public:
	DelegatingX25519PrivateKey(RNS::Cryptography::X25519PrivateKey::Ptr inner) :
		X25519PrivateKey(External(), inner->public_key()->public_bytes()), _inner(inner) {}
	const RNS::Bytes exchange(const RNS::Bytes& peer_public_key) override { return _inner->exchange(peer_public_key); }
private:
	RNS::Cryptography::X25519PrivateKey::Ptr _inner;
};

class DelegatingEd25519PrivateKey : public RNS::Cryptography::Ed25519PrivateKey {
public:
	DelegatingEd25519PrivateKey(RNS::Cryptography::Ed25519PrivateKey::Ptr inner) :
		Ed25519PrivateKey(External(), inner->public_key()->public_bytes()), _inner(inner) {}
	const RNS::Bytes sign(const RNS::Bytes& message) override { return _inner->sign(message); }
private:
	RNS::Cryptography::Ed25519PrivateKey::Ptr _inner;
};

void testIdentityExternalKeys() {
	RNS::Identity software(true);
	RNS::Bytes prv = software.get_private_key();
	auto prv_x = RNS::Cryptography::X25519PrivateKey::from_private_bytes(prv.left(32));
	auto prv_ed = RNS::Cryptography::Ed25519PrivateKey::from_private_bytes(prv.right(32));

	RNS::Identity external(false);
	TEST_ASSERT_TRUE(external.load_private_keys(
		std::make_shared<DelegatingX25519PrivateKey>(prv_x),
		std::make_shared<DelegatingEd25519PrivateKey>(prv_ed)));
	TEST_ASSERT_FALSE(external.load_private_keys(nullptr, nullptr));

	// Same public keys, so the same identity on the network.
	TEST_ASSERT_TRUE(external.get_public_key() == software.get_public_key());
	TEST_ASSERT_TRUE(external.hash() == software.hash());
	// Nothing private to persist, and to_file() says so instead of writing an empty file.
	TEST_ASSERT_EQUAL_size_t(0, external.get_private_key().size());
	TEST_ASSERT_FALSE(external.to_file("/external_identity"));

	// Signatures made through the external key validate against the software identity.
	RNS::Bytes message("the quick brown fox jumps over the lazy dog");
	TEST_ASSERT_TRUE(software.validate(external.sign(message), message));

	// A token encrypted to the identity decrypts through the external key's exchange().
	RNS::Bytes token = software.encrypt(message);
	TEST_ASSERT_TRUE(external.decrypt(token) == message);
}

void testDirectAnnounceValidate() {
	RNS::Bytes raw;
	raw.assignHex("01001ca51f8ef219f9ec2836989bedf8f94f00ea82d820a754c794aaa294721649b23d605b6c43256e5562122ba7e275253f2351b7273ef6c1cbb20f967de4a5afbb6185163826b2fc9bedc125994493a7714bde18f49467e824469f326844232df4006b13abb528a94fcbcf54ecb8e020702c5a12cc22bc20e2adfc2429de4884a979c3062292668ae86dbd289865b276b54af5605e93355af12901eb142717d40e690e3703084b6f6e6e69636869776120616e6f6e796d6f7573205065657221c100e7aa7ec50f4604ce88c61c628dae800c");
	RNS::Packet packet(raw);
	packet.unpack();
	TEST_ASSERT_TRUE(RNS::Identity::validate_announce(packet));
}

void testRebroadcastAnnounceValidate() {
	RNS::Bytes raw;
	raw.assignHex("510139745d39d5108615635d433d6cb148031ca51f8ef219f9ec2836989bedf8f94f00ea82d820a754c794aaa294721649b23d605b6c43256e5562122ba7e275253f2351b7273ef6c1cbb20f967de4a5afbb6185163826b2fc9bedc125994493a7714bde18f49467e824469f326844232df4006b13abb528a94fcbcf54ecb8e020702c5a12cc22bc20e2adfc2429de4884a979c3062292668ae86dbd289865b276b54af5605e93355af12901eb142717d40e690e3703084b6f6e6e69636869776120616e6f6e796d6f7573205065657221c100e7aa7ec50f4604ce88c61c628dae800c");
	RNS::Packet packet(raw);
	packet.unpack();
	TEST_ASSERT_TRUE(RNS::Identity::validate_announce(packet));
}

void testDirectRatchetAnnounceValidate() {
	RNS::Bytes raw;
	raw.assignHex("2100a52cfe3145b34b01fdba73be95f61d81007f3e292b537a5c7599b9207d5bbabba9802e98477c466db3d8544f0457d3b05b475e7d2deb7c09742f5614e3b3c652cdaea173cbdfe745076911997b44c35d0ede18f49467e824469f32f51ba03fae006b13ac63a7d7664990d70a66582e097c86a85f649b5a69bafa98575ddcb902b48dab8144a6857dbf15b1d1cc440d48f686f6f9aa4f5e21ee401433745e36e5b25149ff2f0728133bf002bf45056b62947a178d9ea738218c185a9a5264a70da0ee6dc5004b6f6e6e69636869776120616e6f6e796d6f7573205065657221c10041439fddc0f5c12f29782f318538800c");
	RNS::Packet packet(raw);
	packet.unpack();
	TEST_ASSERT_TRUE(RNS::Identity::validate_announce(packet));
}

void testRebroadcastRatchetAnnounceValidate() {
	RNS::Bytes raw;
	raw.assignHex("710139745d39d5108615635d433d6cb14803a52cfe3145b34b01fdba73be95f61d81007f3e292b537a5c7599b9207d5bbabba9802e98477c466db3d8544f0457d3b05b475e7d2deb7c09742f5614e3b3c652cdaea173cbdfe745076911997b44c35d0ede18f49467e824469f32f51ba03fae006b13ac63a7d7664990d70a66582e097c86a85f649b5a69bafa98575ddcb902b48dab8144a6857dbf15b1d1cc440d48f686f6f9aa4f5e21ee401433745e36e5b25149ff2f0728133bf002bf45056b62947a178d9ea738218c185a9a5264a70da0ee6dc5004b6f6e6e69636869776120616e6f6e796d6f7573205065657221c10041439fddc0f5c12f29782f318538800c");
	RNS::Packet packet(raw);
	packet.unpack();
	TEST_ASSERT_TRUE(RNS::Identity::validate_announce(packet));
}

void setUp(void) {
    // set stuff up here before each test
}

void tearDown(void) {
    // clean stuff up here after each test
}

int runUnityTests(void) {
    UNITY_BEGIN();
	RUN_TEST(testHMAC);
	RUN_TEST(testPKCS7);
	RUN_TEST(testCrc8);
	RUN_TEST(testCrc32);
	RUN_TEST(testIncrementalCrc32);
	RUN_TEST(testByteCrc32);
	RUN_TEST(testIdentityValidate);
	RUN_TEST(testIdentityExternalKeys);
	RUN_TEST(testDirectAnnounceValidate);
	RUN_TEST(testRebroadcastAnnounceValidate);
	RUN_TEST(testDirectRatchetAnnounceValidate);
	RUN_TEST(testRebroadcastRatchetAnnounceValidate);
    return UNITY_END();
}

// For native dev-platform or for some embedded frameworks
int main(void) {
    return runUnityTests();
}

#ifdef ARDUINO
// For Arduino framework
void setup() {
    // Wait ~2 seconds before the Unity test runner
    // establishes connection with a board Serial interface
    delay(2000);
    
    runUnityTests();
}
void loop() {}
#endif

// For ESP-IDF framework
void app_main() {
    runUnityTests();
}
