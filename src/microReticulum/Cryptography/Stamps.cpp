/*
 * Copyright (c) 2026 Chad Attermann
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at:
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 */

#include "Stamps.h"

#include "Hashes.h"
#include "HKDF.h"
#include "Random.h"
#include "X25519.h"

#include <Curve25519.h>
#include <SHA256.h>

#include <math.h>
#include <string.h>
#include <vector>

// The fixed-point stamp target mantissa table.
//
// TAB[f] = floor(2^33 * 2^(f/256)), f = 0..255
//
// These values are authoritative. DO NOT attempt to
// invent your own, calculate them at load time, or
// generate them on the fly. You have been warned.
static const uint64_t TAB[256] = {
	0x200000000, 0x201635f4b, 0x202c7b53f, 0x2042d0287, 0x2059347ce, 0x206fa85c2,
	0x20862bd0d, 0x209cbee5e, 0x20b361a62, 0x20ca141c7, 0x20e0d653b, 0x20f7a856e,
	0x210e8a30e, 0x21257becc, 0x213c7d958, 0x21538f363, 0x216ab0d9f, 0x2181e28bc,
	0x21992456e, 0x21b076467, 0x21c7d865a, 0x21df4abfb, 0x21f6cd5ff, 0x220e6051a,
	0x222603a02, 0x223db756b, 0x22557b80d, 0x226d5029e, 0x2285355d5, 0x229d2b269,
	0x22b531914, 0x22cd48a8e, 0x22e57078f, 0x22fda90d2, 0x2315f2711, 0x232e4cb06,
	0x2346b7d6d, 0x235f33f02, 0x2377c1080, 0x23905f2a5, 0x23a90e62d, 0x23c1cebd6,
	0x23daa045f, 0x23f383087, 0x240c7710c, 0x24257c6af, 0x243e9322f, 0x2457bb44f,
	0x2470f4dce, 0x248a3ff70, 0x24a39c9f6, 0x24bd0ae23, 0x24d68acbc, 0x24f01c683,
	0x2509bfc3e, 0x252374eb2, 0x253d3bea3, 0x255714cda, 0x2570ffa1b, 0x258afc72e,
	0x25a50b4dc, 0x25bf2c3ec, 0x25d95f527, 0x25f3a4957, 0x260dfc146, 0x262865dbd,
	0x2642e1f89, 0x265d70775, 0x26781164c, 0x2692c4cdc, 0x26ad8abf2, 0x26c86345b,
	0x26e34e6e7, 0x26fe4c463, 0x27195cda0, 0x27348036e, 0x274fb669c, 0x276aff7fd,
	0x27865b862, 0x27a1ca89d, 0x27bd4c982, 0x27d8e1be3, 0x27f48a095, 0x28104586c,
	0x282c1443e, 0x2847f64e1, 0x2863ebb2a, 0x287ff47f0, 0x289c10c0c, 0x28b840854,
	0x28d483da3, 0x28f0dacd1, 0x290d456b8, 0x2929c3c32, 0x294655e1a, 0x2962fbd4d,
	0x297fb5aa6, 0x299c83702, 0x29b96533f, 0x29d65b03b, 0x29f364ed3, 0x2a1082fe8,
	0x2a2db5459, 0x2a4afbd07, 0x2a6856ad3, 0x2a85c5e9e, 0x2aa34994b, 0x2ac0e1bbd,
	0x2ade8e6d6, 0x2afc4fb7c, 0x2b1a25a92, 0x2b38104ff, 0x2b560fba9, 0x2b7423f75,
	0x2b924d14b, 0x2bb08b213, 0x2bcede2b5, 0x2bed4641b, 0x2c0bc372e, 0x2c2a55cd9,
	0x2c48fd607, 0x2c67ba3a3, 0x2c868c699, 0x2ca573fd7, 0x2cc47104a, 0x2ce3838e1,
	0x2d02aba89, 0x2d21e9633, 0x2d413cccf, 0x2d60a5f4e, 0x2d8024ea1, 0x2d9fb9bba,
	0x2dbf6478c, 0x2ddf2530b, 0x2dfefbf2a, 0x2e1ee8cde, 0x2e3eebd1d, 0x2e5f050dd,
	0x2e7f34914, 0x2e9f7a6ba, 0x2ebfd6ac8, 0x2ee049635, 0x2f00d29fb, 0x2f2172715,
	0x2f4228e7d, 0x2f62f612e, 0x2f83da026, 0x2fa4d4c5f, 0x2fc5e66d9, 0x2fe70f092,
	0x30084ea87, 0x3029a55ba, 0x304b13329, 0x306c983d7, 0x308e348c4, 0x30afe82f3,
	0x30d1b3368, 0x30f395b26, 0x31158fb31, 0x3137a148f, 0x3159ca845, 0x317c0b75a,
	0x319e642d6, 0x31c0d4bc1, 0x31e35d322, 0x3205fda05, 0x3228b6172, 0x324b86a75,
	0x326e6f619, 0x32917056b, 0x32b489979, 0x32d7bb34e, 0x32fb053fb, 0x331e67c8f,
	0x3341e2e19, 0x3365769aa, 0x338923054, 0x33ace8329, 0x33d0c633c, 0x33f4bd1a0,
	0x3418ccf6b, 0x343cf5db1, 0x346137d89, 0x348593008, 0x34aa07647, 0x34ce9515e,
	0x34f33c266, 0x3517fca78, 0x353cd6aaf, 0x3561ca426, 0x3586d77fa, 0x35abfe747,
	0x35d13f32b, 0x35f699cc4, 0x361c0e531, 0x36419cd93, 0x366745709, 0x368d082b6,
	0x36b2e51bc, 0x36d8dc53e, 0x36feede5f, 0x372519e44, 0x374b60614, 0x3771c16f3,
	0x37983d209, 0x37bed387e, 0x37e584b7a, 0x380c50c28, 0x383337bb0, 0x385a39b3f,
	0x388156bff, 0x38a88ef1f, 0x38cfe25ca, 0x38f751131, 0x391edb280, 0x394680aea,
	0x396e41b9d, 0x39961e5cd, 0x39be16aab, 0x39e62ab6b, 0x3a0e5a940, 0x3a36a6561,
	0x3a5f0e101, 0x3a8791d59, 0x3ab031b9f, 0x3ad8edd0c, 0x3b01c62d9, 0x3b2abae3f,
	0x3b53cc07b, 0x3b7cf9ac7, 0x3ba643e60, 0x3bcfaac83, 0x3bf92e66f, 0x3c22ced63,
	0x3c4c8c29e, 0x3c7666762, 0x3ca05dcf1, 0x3cca7248c, 0x3cf4a3f78, 0x3d1ef2ef9,
	0x3d495f454, 0x3d73e90cf, 0x3d9e905b1, 0x3dc955443, 0x3df437dcc, 0x3e1f38396,
	0x3e4a566ed, 0x3e759291b, 0x3ea0ecb6d, 0x3ecc64f31, 0x3ef7fb5b3, 0x3f23b0044,
	0x3f4f83033, 0x3f7b746d2, 0x3fa784571, 0x3fd3b2d65 };

using namespace RNS;
using namespace RNS::Cryptography;

namespace {

	// Number of mining rounds between stop-condition checks, matching
	// RNS.Stamps.STOP_CHECK_INTERVAL.
	const uint32_t STOP_CHECK_INTERVAL = 64;

	// Bit length of a big-endian unsigned integer.
	uint32_t be_bit_length(const uint8_t* data, size_t len) {
		for (size_t i = 0; i < len; ++i) {
			if (data[i]) {
				uint8_t b = data[i];
				uint8_t bits = 0;
				while (b) { ++bits; b >>= 1; }
				return (uint32_t)((len - i - 1) * 8 + bits);
			}
		}
		return 0;
	}

	// Extracts the topmost count significant bits of a big-endian
	// unsigned integer, normalized with the leading one included.
	// Requires bl to be the bit length of the integer.
	uint64_t be_top_bits(const uint8_t* data, size_t len, uint32_t count, uint32_t bl) {
		if (bl == 0) return 0;
		uint64_t acc = 0;
		uint32_t bits = 0;
		for (size_t i = len - 1 - ((bl - 1) / 8); i < len; ++i) {
			if (bits == 0) {
				uint8_t b = data[i];
				uint8_t lead = 0;
				while (b) { ++lead; b >>= 1; }
				acc = data[i];
				bits = lead;
			}
			else {
				acc = (acc << 8) | data[i];
				bits += 8;
			}
			if (bits >= count) break;
		}
		if (bits >= count) return acc >> (bits - count);
		return acc << (count - bits);
	}

	// Upper-bounds bisection of a sorted table, matching the
	// semantics of Python bisect_right.
	uint32_t bisect_right(const uint64_t* table, uint32_t size, uint64_t value) {
		uint32_t lo = 0;
		uint32_t hi = size;
		while (lo < hi) {
			uint32_t mid = lo + (hi - lo) / 2;
			if (value < table[mid]) hi = mid;
			else lo = mid + 1;
		}
		return lo;
	}

	// Shifts a big-endian byte buffer left (towards more
	// significant bits).
	void be_shift_left(uint8_t* buf, size_t len, uint32_t bits) {
		if (!bits || !len) return;
		size_t byte_shift = bits / 8;
		uint32_t bit_shift = bits % 8;
		if (byte_shift >= len) {
			memset(buf, 0, len);
			return;
		}
		if (byte_shift) {
			memmove(buf, buf + byte_shift, len - byte_shift);
			memset(buf + len - byte_shift, 0, byte_shift);
		}
		if (bit_shift) {
			uint8_t carry = 0;
			for (size_t j = len; j-- > 0;) {
				uint8_t cur = buf[j];
				buf[j] = (uint8_t)((cur << bit_shift) | carry);
				carry = (uint8_t)(cur >> (8 - bit_shift));
			}
		}
	}

	// Shifts a big-endian byte buffer right (towards less
	// significant bits).
	void be_shift_right(uint8_t* buf, size_t len, uint32_t bits) {
		if (!bits || !len) return;
		size_t byte_shift = bits / 8;
		uint32_t bit_shift = bits % 8;
		if (byte_shift >= len) {
			memset(buf, 0, len);
			return;
		}
		if (byte_shift) {
			memmove(buf + byte_shift, buf, len - byte_shift);
			memset(buf, 0, byte_shift);
		}
		if (bit_shift) {
			uint8_t carry = 0;
			for (size_t j = 0; j < len; ++j) {
				uint8_t cur = buf[j];
				buf[j] = (uint8_t)((cur >> bit_shift) | carry);
				carry = (uint8_t)(cur << (8 - bit_shift));
			}
		}
	}

	// Compares two big-endian unsigned integers of equal byte
	// length. Returns true if lhs is less than rhs.
	bool be_less(const uint8_t* lhs, const uint8_t* rhs, size_t len) {
		for (size_t i = 0; i < len; ++i) {
			if (lhs[i] != rhs[i]) return lhs[i] < rhs[i];
		}
		return false;
	}

} // anonymous namespace

/*static*/ double Stamps::cost_to_fp(double cost) {
	double fp = floor(cost * COST_FP + 0.5);
	if (fp < 0) fp = 0;
	if (fp > STAMP_COST_CAP * COST_FP) fp = STAMP_COST_CAP * COST_FP;
	return fp;
}

/*static*/ Bytes Stamps::fp_to_bytes(double fp) {
	Bytes data;
	uint8_t* buf = data.writable(2);
	buf[0] = (uint8_t)(((int32_t)fp >> COST_FP_BITS) & 0xFF);
	buf[1] = (uint8_t)((int32_t)fp & 0xFF);
	return data;
}

/*static*/ double Stamps::fp_from_bytes(const Bytes& data) {
	if (!data || data.size() < 2) return 0;
	return (double)((((uint32_t)data.data()[0]) << COST_FP_BITS) | data.data()[1]);
}

/*static*/ Bytes Stamps::target_from_fp(double fp) {
	if (fp < 0) fp = 0;
	if (fp > STAMP_COST_CAP * COST_FP) fp = STAMP_COST_CAP * COST_FP;

	// Extract the integer and fractional parts of the exponent
	uint32_t q = (uint32_t)(256 * COST_FP - fp);
	uint32_t i = q / COST_FP;
	uint32_t f = q % COST_FP;

	// The trial target is TAB[f] scaled by 2^i and normalized
	// to a 33-bit mantissa, leaving an i+1 bit value.
	uint64_t tab = TAB[f & 0xFF];

	// Serialize as a 33-byte big-endian number. Values exceeding
	// 256 bits (possible only for a cost of zero) are truncated,
	// which preserves the "every digest passes" semantics since
	// any 256-bit digest compares less than the target.
	Bytes target;
	uint8_t* buf = target.writable(33);
	memset(buf, 0, 33);
	for (size_t n = 0; n < 5; ++n) {
		buf[28 + n] = (uint8_t)((tab >> (8 * (4 - n))) & 0xFF);
	}
	if (i >= MANTISSA_BITS) {
		be_shift_left(buf, 33, i - MANTISSA_BITS);
	}
	else {
		be_shift_right(buf, 33, MANTISSA_BITS - i);
	}
	return target;
}

/*static*/ Bytes Stamps::stamp_workblock(const Bytes& material, uint16_t expand_rounds /*= 0*/) {
	if (!expand_rounds) return material;
	Bytes workblock;
	for (uint16_t n = 0; n < expand_rounds; ++n) {
		Bytes round;
		uint8_t* round_buf = round.writable(1);
		round_buf[0] = (uint8_t)n;
		Bytes salt = sha256(material + round);
		workblock += hkdf(256, material, salt, {Bytes::NONE});
	}
	return workblock;
}

/*static*/ double Stamps::stamp_value(const Bytes& workblock, const Bytes& stamp) {
	Bytes product = sha256(workblock + stamp);
	const uint8_t* digest = product.data();
	uint32_t bl = be_bit_length(digest, product.size());
	if (bl == 0) return 256.0;

	uint32_t lz = 256 - bl;
	// Normalized mantissa to the scale of TAB: 34 bits,
	// 33 mantissa bits, leading one included.
	uint64_t mn = be_top_bits(digest, product.size(), MANTISSA_BITS + 1, bl);
	uint32_t climb = bisect_right(TAB, 256, mn);

	// The leading zero count is the legacy integer value, and the
	// mantissa quantizes the climb within it on the fixed-point
	// grid. The count always overshoots the actual climb, so
	// subtracting it floors the value onto the grid.
	double value_fp = (double)(((lz + 1) << COST_FP_BITS) - climb);
	return cost_from_fp(value_fp);
}

/*static*/ bool Stamps::stamp_valid(const Bytes& stamp, double target_cost, const Bytes& workblock) {
	Bytes target = target_from_cost(target_cost);
	Bytes result = sha256(workblock + stamp);

	// A target exceeding 256 bits accepts every digest
	if (target.size() > 0 && target.data()[0] != 0) return true;

	// Compare the 256-bit digest against the low 32 bytes of the
	// 33-byte big-endian target. The stamp is valid if the digest
	// does not exceed the target.
	return !be_less(target.data() + 1, result.data(), 32);
}

/*static*/ bool Stamps::mine_stamp(const Bytes& workblock, double cost, uint8_t size, const std::function<bool()>& should_stop, Bytes& stamp, double& value, uint32_t& rounds) {
	if (cost < 0 || cost > STAMP_COST_CAP) return false;
	Bytes target = target_from_cost(cost);
	// A target exceeding 256 bits accepts every digest
	bool always_valid = (target.data()[0] != 0);
	const uint8_t* limit = target.data() + 1;

	// The workblock is the same for every trial, so hash it once and copy
	// the state. For announces that leaves one SHA-256 block per trial.
	SHA256 prefix;
	prefix.update(workblock.data(), workblock.size());
	SHA256 trial;
	uint8_t digest[32];

	// Start somewhere random, then count. Drawing fresh random bytes for
	// every trial costs more than the hash (on nRF52 it empties the
	// hardware RNG pool and then polls it), and the digests are no more
	// predictable for it.
	std::vector<uint8_t> candidate(size);
	RNG.rand(candidate.data(), size);
	rounds = 0;
	uint32_t since_check = 0;
	while (true) {
		trial = prefix;
		trial.update(candidate.data(), size);
		trial.finalize(digest, sizeof(digest));
		if (always_valid || !be_less(limit, digest, sizeof(digest))) {
			stamp = Bytes(candidate.data(), size);
			value = stamp_value(workblock, stamp);
			return true;
		}
		for (uint8_t i = 0; i < size && ++candidate[i] == 0; ++i) {}
		++rounds;
		if (++since_check >= STOP_CHECK_INTERVAL) {
			since_check = 0;
			if (should_stop()) return false;
		}
	}
}

/*static*/ bool Stamps::mine_stamped_key(const Bytes& material, double cost, const std::function<bool()>& should_stop, Bytes& prv, Bytes& pub, double& value, uint32_t& rounds) {
	if (cost < 0 || cost > STAMP_COST_CAP) return false;
	Bytes target = target_from_cost(cost);
	// A target exceeding 256 bits accepts every digest
	bool always_valid = (target.data()[0] != 0);
	rounds = 0;
	while (true) {
		// Clamp the private scalar per RFC 7748 before evaluating the
		// public key, and store the clamped bytes as prv. Curve25519::eval
		// uses the scalar as-is (it only masks the high bit), while key
		// reconstruction from the stored private bytes clamps (and Python
		// X25519PrivateKey.generate returns clamped scalars too) — an
		// unclamped scalar here would make the mined public key mismatch
		// the key rebuilt from prv at link establishment.
		prv = random(32);
		uint8_t scalar[32];
		memcpy(scalar, prv.data(), 32);
		scalar[0] &= 0xF8;
		scalar[31] = (scalar[31] & 0x7F) | 0x40;
		prv = Bytes(scalar, 32);
		Curve25519::eval(pub.writable(32), scalar, 0);
		if (always_valid || !be_less(target.data() + 1, sha256(material + pub).data(), 32)) {
			value = stamp_value(material, pub);
			return true;
		}
		++rounds;
		if ((rounds % STOP_CHECK_INTERVAL) == 0) {
			if (should_stop()) return false;
		}
	}
}
