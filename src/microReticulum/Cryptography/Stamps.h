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

#pragma once

#include "../Bytes.h"

#include <functional>
#include <stdint.h>

namespace RNS { namespace Cryptography { namespace Stamps {

	// Global hard cap on stamp cost to ensure search-space viability
	// at 14-byte stamp sizes. Matches RNS.Transport.STAMP_COST_CAP.
	constexpr uint16_t STAMP_COST_CAP = 100;

	// Global hard cap on link request cost, separate from detached stamps.
	// Matches RNS.Transport.LINK_COST_CAP.
	constexpr uint16_t LINK_COST_CAP = 40;

	// Fixed-point cost grid parameters, matching RNS.Stamps
	constexpr uint8_t MANTISSA_BITS = 33;
	constexpr uint8_t COST_FP_BITS  = 8;
	constexpr uint16_t COST_FP      = 1 << COST_FP_BITS;	// 256

	// Converts a floating point stamp cost to its fixed-point
	// representation on the 8.8 fixed-point TAB cost grid.
	// Matches RNS.Stamps.cost_to_fp.
	double cost_to_fp(double cost);

	// Converts a fixed-point cost back to its floating point
	// representation. Matches RNS.Stamps.cost_from_fp.
	inline double cost_from_fp(double fp) { return fp / COST_FP; }

	// Quantizes a cost onto the fixed-point grid, so that cost
	// comparisons are always performed between like values.
	// Matches RNS.Stamps.quantize_cost.
	inline double quantize_cost(double cost) { return cost_from_fp(cost_to_fp(cost)); }

	// Serializes a fixed-point cost to its two-byte big-endian
	// representation (integer part, fractional part).
	// Matches RNS.Stamps.fp_to_bytes / cost_to_bytes.
	Bytes fp_to_bytes(double fp);
	inline Bytes cost_to_bytes(double cost) { return fp_to_bytes(cost_to_fp(cost)); }

	// Deserializes a fixed-point cost from its two-byte
	// big-endian representation. Matches RNS.Stamps.fp_from_bytes /
	// cost_from_bytes.
	double fp_from_bytes(const Bytes& data);
	inline double cost_from_bytes(const Bytes& data) { return cost_from_fp(fp_from_bytes(data)); }

	// Derives the 33-byte big-endian trial target for a fixed-point
	// cost value. Matches RNS.Stamps.target_from_fp. Note that the
	// target for a cost of zero is a 257-bit number which no 256-bit
	// digest can exceed, effectively disabling the difficulty.
	Bytes target_from_fp(double fp);
	inline Bytes target_from_cost(double cost) { return target_from_fp(cost_to_fp(cost)); }

	// Prepares the workblock that stamps are mined against. The
	// Transport-layer stamp types (announces, path requests and link
	// requests) all use expand_rounds = 0, that is, the raw material
	// as the workblock. The expansion machinery is kept for parity
	// with the reference implementation.
	// Matches RNS.Stamps.stamp_workblock.
	Bytes stamp_workblock(const Bytes& material, uint16_t expand_rounds = 0);

	// Computes the value of a stamp for a given workblock as a
	// floating point cost value. Matches RNS.Stamps.stamp_value.
	double stamp_value(const Bytes& workblock, const Bytes& stamp);

	// Validates a stamp against a target cost for a given workblock.
	// Matches RNS.Stamps.stamp_valid.
	bool stamp_valid(const Bytes& stamp, double target_cost, const Bytes& workblock);

	// Searches for a detached stamp of the specified size carrying at
	// least the requested cost for the given workblock. The search
	// runs until a stamp is found or the should_stop predicate
	// returns true, making it suitable for cooperative time-sliced
	// execution on embedded systems. Matches the search performed by
	// RNS.Stamps.generate_stamp.
	//
	// Returns true if a stamp was found, in which case the stamp and
	// its computed value are stored in the out parameters.
	bool mine_stamp(const Bytes& workblock, double cost, uint8_t size, const std::function<bool()>& should_stop, Bytes& stamp, double& value, uint32_t& rounds);

	// Searches for an internally stamped X25519 keypair where the
	// public key itself carries the requested stamp value for the
	// given material. The public key acts as the stamp, so no
	// detached stamp is created. Matches the key-mode search
	// performed by RNS.Stamps.generate_stamped_key.
	//
	// Returns true if a keypair was found, in which case the private
	// and public keys and the computed value are stored in the out
	// parameters.
	bool mine_stamped_key(const Bytes& material, double cost, const std::function<bool()>& should_stop, Bytes& prv, Bytes& pub, double& value, uint32_t& rounds);

} } }
