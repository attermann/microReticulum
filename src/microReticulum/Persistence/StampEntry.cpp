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

#include "StampEntry.h"

#include <MsgPack.h>

using namespace RNS;
using namespace RNS::Persistence;

// Encodes a StampEntry as a MsgPack array:
//   [version, stamp, stamp_value, generated]
//
// New fields are appended by bumping the array length; old decoders see the
// extra elements as trailing array members they can ignore.
/*static*/ std::vector<uint8_t> microStore::Codec<StampEntry>::encode(const StampEntry& entry) {

	if (!entry) return {};

	MsgPack::Packer p;
	p.packArraySize(4);

	// version
	p.pack(1);

	// stamp
	p.packBinary(entry._stamp.data(), entry._stamp.size());

	// stamp_value
	p.packFloat64(entry._stamp_value);

	// generated
	p.packFloat64(entry._generated);

	return std::vector<uint8_t>(p.data(), p.data() + p.size());
}

/*static*/ bool microStore::Codec<StampEntry>::decode(const std::vector<uint8_t>& data, StampEntry& entry) {
	if (data.empty()) return false;

	MsgPack::Unpacker u;
	u.feed(data.data(), data.size());

	if (!u.isArray()) return false;
	const size_t n = u.unpackArraySize();
	if (n < 4) return false;

	// version
	{
		int32_t version = 0;
		if (!u.deserialize(version)) return false;
		if (version != 1) return false;
	}

	// stamp
	{
		MsgPack::bin_t<uint8_t> b;
		if (!u.deserialize(b)) return false;
		entry._stamp = Bytes(b.data(), b.size());
	}

	// stamp_value
	if (!u.deserialize(entry._stamp_value)) return false;

	// generated
	if (!u.deserialize(entry._generated)) return false;

	return true;
}
