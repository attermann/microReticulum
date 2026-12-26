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
#include "../Type.h"
#include "../Utilities/Memory.h"

#if defined(RNS_USE_FS) && RNS_PERSIST_KNOWN_DESTINATIONS
#include <microStore/FileStore.h>
#else
#include <microStore/HeapStore.h>
#endif
#include <microStore/TypedStore.h>
#include <microStore/Codec.h>

namespace RNS { namespace Persistence {

class StampEntry {
public:
	StampEntry() {}
	StampEntry(const RNS::Bytes& stamp, double stamp_value, double generated) :
		_stamp(stamp),
		_stamp_value(stamp_value),
		_generated(generated)
	{
	}
	inline explicit operator bool() const {
		// Treat presence of a stamp as the validity test
		return _stamp.size() > 0;
	}
	inline bool operator < (const StampEntry& entry) const {
		return _generated < entry._generated;
	}
public:
	RNS::Bytes _stamp;
	double _stamp_value = 0;
	double _generated = 0;
public:
#ifndef NDEBUG
	inline std::string debugString() const {
		return "StampEntry: stamp=" + _stamp.toHex() +
			" stamp_value=" + std::to_string(_stamp_value) +
			" generated=" + std::to_string(_generated);
	}
#endif
};

#if defined(RNS_USE_FS) && RNS_PERSIST_KNOWN_DESTINATIONS
using StampStore = microStore::BasicFileStore<Utilities::Memory::ContainerAllocator<uint8_t>>;
#else
using StampStore = microStore::BasicHeapStore<Utilities::Memory::ContainerAllocator<uint8_t>>;
#endif
using DestinationStamps = microStore::TypedStore<Bytes, StampEntry, StampStore>;

} }

namespace microStore {
template<>
struct Codec<RNS::Persistence::StampEntry>
{
	static std::vector<uint8_t> encode(const RNS::Persistence::StampEntry& entry);
	static bool decode(const std::vector<uint8_t>& data, RNS::Persistence::StampEntry& entry);
};
}
