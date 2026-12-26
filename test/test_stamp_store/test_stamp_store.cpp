#include <unity.h>

#include <microStore/Adapters/UniversalFileSystem.h>

#include "microReticulum.h"
#include "microReticulum/Cryptography/Stamps.h"

#include <stdlib.h>
#include <unistd.h>

// A restart must not re-mine the announce stamps of the destinations
// Transport creates for itself. The store is written first, as an earlier
// run would have left it, and then Reticulum starts on top of it.

static const double COST = 6;

RNS::Reticulum reticulum({RNS::Type::NONE});

static RNS::Bytes stamp_after_start(const RNS::Bytes& hash) {
	for (auto& [destination_hash, destination] : RNS::Transport::destinations()) {
		RNS::Destination copy = destination;
		if (destination_hash == hash) return copy.stamp();
	}
	TEST_FAIL_MESSAGE("destination was not created");
	return {RNS::Bytes::NONE};
}

void testTransportDestinationsKeepTheirStamps() {
	RNS::Transport::set_stamp_values(COST, 0, 0, COST, 0);

	RNS::Identity identity;
	TEST_ASSERT_TRUE(identity.to_file("./transport_identity"));

	const char* aspects[] = {"remote.management", "probe"};
	RNS::Bytes hashes[2], stamps[2];
	{
		microStore::FileSystem fs{microStore::Adapters::UniversalFileSystem()};
		fs.init();
		RNS::Persistence::StampStore store;
		TEST_ASSERT_TRUE(store.init(fs, "./stamps/", false, RNS_DESTINATION_STAMPS_SEGMENT_SIZE, RNS_DESTINATION_STAMPS_SEGMENT_COUNT));
		RNS::Persistence::DestinationStamps typed(store);
		for (int i = 0; i < 2; ++i) {
			hashes[i] = RNS::Destination::hash(identity, "rnstransport", aspects[i]);
			RNS::Bytes material = hashes[i] + identity.get_public_key() + RNS::Destination::name_hash("rnstransport", aspects[i]);
			double value = 0;
			uint32_t rounds = 0;
			TEST_ASSERT_TRUE(RNS::Cryptography::Stamps::mine_stamp(material, COST, RNS::Type::Identity::STAMPLENGTH, []() { return false; }, stamps[i], value, rounds));
			TEST_ASSERT_TRUE(typed.put(hashes[i], RNS::Persistence::StampEntry(stamps[i], value, 0)));
		}
	}

	reticulum = RNS::Reticulum();
	reticulum.transport_enabled(true);
	reticulum.probe_destination_enabled(true);
	reticulum.remote_management_enabled(true);
	reticulum.start();

	TEST_ASSERT_EQUAL_STRING_MESSAGE(stamps[1].toHex().c_str(), stamp_after_start(hashes[1]).toHex().c_str(), "rnstransport.probe");
	TEST_ASSERT_EQUAL_STRING_MESSAGE(stamps[0].toHex().c_str(), stamp_after_start(hashes[0]).toHex().c_str(), "rnstransport.remote.management");
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
	// Everything here is written relative to the working directory
	char dir[] = "/tmp/test_stamp_store.XXXXXX";
	if (!mkdtemp(dir) || chdir(dir) != 0) return 1;

	microStore::FileSystem filesystem{microStore::Adapters::UniversalFileSystem()};
	filesystem.init();
	RNS::Utilities::OS::register_filesystem(filesystem);

	UNITY_BEGIN();
	RUN_TEST(testTransportDestinationsKeepTheirStamps);
	return UNITY_END();
}
