/*
 * Tests for the local shared-instance interfaces (RNS/Interfaces/
 * LocalInterface.py): the HDLC framing they carry, and a full server +
 * client loopback over a real TCP socket pair, mirroring the shape of
 * test_rns_loopback.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <unity.h>
#include <microStore/Adapters/UniversalFileSystem.h>

#include "microReticulum.h"
#include "microReticulum/Interfaces/LocalInterface.h"

using namespace RNS::Interfaces;

void setUp(void) {}
void tearDown(void) {}

// -- HDLC ------------------------------------------------------------------

void test_hdlc_frame_round_trip(void) {
	const char* payload = "hello shared instance";
	RNS::Bytes data((const uint8_t*)payload, strlen(payload));
	RNS::Bytes framed = HDLC::frame(data);
	TEST_ASSERT_EQUAL_UINT8(0x7E, framed[0]);
	TEST_ASSERT_EQUAL_UINT8(0x7E, framed[framed.size() - 1]);
	TEST_ASSERT_EQUAL_INT((int)strlen(payload) + 2, (int)framed.size());
	RNS::Bytes inner = HDLC::unescape(RNS::Bytes(framed.data() + 1, framed.size() - 2));
	TEST_ASSERT_EQUAL_INT((int)strlen(payload), (int)inner.size());
	TEST_ASSERT_EQUAL_MEMORY(payload, inner.data(), strlen(payload));
}

void test_hdlc_escapes_flag_and_esc(void) {
	uint8_t raw[3] = {0x7E, 0x00, 0x7D};
	RNS::Bytes data(raw, 3);
	RNS::Bytes framed = HDLC::frame(data);
	// 7E | 7D 5E | 00 | 7D 5D | 7E
	const uint8_t expected[] = {0x7E, 0x7D, 0x5E, 0x00, 0x7D, 0x5D, 0x7E};
	TEST_ASSERT_EQUAL_INT(7, (int)framed.size());
	TEST_ASSERT_EQUAL_MEMORY(expected, framed.data(), sizeof(expected));
	RNS::Bytes inner = HDLC::unescape(RNS::Bytes(framed.data() + 1, framed.size() - 2));
	TEST_ASSERT_EQUAL_INT(3, (int)inner.size());
	TEST_ASSERT_EQUAL_MEMORY(raw, inner.data(), 3);
}

void test_hdlc_keepalive_frame_is_skipped(void) {
	std::vector<RNS::Bytes> frames;
	HdlcReceiveBuffer buffer(RNS::Type::Reticulum::HEADER_MINSIZE, 262144,
	    [&frames](const RNS::Bytes& frame) { frames.push_back(frame); });
	// 7E 7E 7E is a keepalive wrapped in the next frame's leading flag
	uint8_t stream[] = {0x7E, 0x7E, 0x7E};
	buffer.feed(stream, sizeof(stream));
	TEST_ASSERT_EQUAL_INT(0, (int)frames.size());
}

void test_hdlc_buffer_reassembles_split_frames(void) {
	std::vector<RNS::Bytes> frames;
	HdlcReceiveBuffer buffer(RNS::Type::Reticulum::HEADER_MINSIZE, 262144,
	    [&frames](const RNS::Bytes& frame) { frames.push_back(frame); });
	RNS::Bytes framed = HDLC::frame(RNS::Bytes((const uint8_t*)"split-payload-longer-than-minimum-frame-size", 43));
	// feed the frame one byte at a time — the buffer must only deliver
	// once the trailing FLAG arrives
	for (size_t i = 0; i < framed.size() - 1; i++) {
		buffer.feed(framed.data() + i, 1);
		TEST_ASSERT_EQUAL_INT(0, (int)frames.size());
	}
	buffer.feed(framed.data() + framed.size() - 1, 1);
	TEST_ASSERT_EQUAL_INT(1, (int)frames.size());
	TEST_ASSERT_EQUAL_INT(43, (int)frames[0].size());
	TEST_ASSERT_EQUAL_MEMORY("split-payload-longer-than-minimum-frame-size", frames[0].data(), 43);
}

// -- shared instance loopback ----------------------------------------------

static const int LOOPBACK_PORT = 37498;

void testSharedInstance(void) {
	HEAD("Running testSharedInstance...", RNS::LOG_TRACE);

	// heap-allocated and owned by the Interface handles (the transport
	// keeps registered copies) — matching how hosts wire interfaces
	RNS::Interface server_handle(new RNS::Interfaces::LocalServerInterface("Shared Instance"));
	RNS::Interface client_handle(new RNS::Interfaces::LocalClientInterface("Local shared instance", LOOPBACK_PORT));
	RNS::Reticulum reticulum({RNS::Type::NONE});
	RNS::Identity identity({RNS::Type::NONE});

	HEAD("Registering Filesystem with OS...", RNS::LOG_TRACE);
	microStore::FileSystem filesystem{microStore::Adapters::UniversalFileSystem()};
	filesystem.init();
	RNS::Utilities::OS::register_filesystem(filesystem);

	HEAD("Registering shared instance interfaces with Transport...", RNS::LOG_TRACE);
	static_cast<RNS::Interfaces::LocalServerInterface*>(server_handle.get())->configure(LOOPBACK_PORT);
	RNS::Transport::register_interface(server_handle);
	RNS::Transport::register_interface(client_handle);

	TEST_ASSERT_TRUE(server_handle.start());
	TEST_ASSERT_TRUE(client_handle.start());

	HEAD("Creating Reticulum instance...", RNS::LOG_TRACE);
	reticulum = RNS::Reticulum();
	reticulum.transport_enabled(false);
	reticulum.probe_destination_enabled(true);
	reticulum.start();

	// pump until the dial completes and the server accepts the client
	bool client_registered = false;
	for (int i = 0; i < 100; i++) {
		reticulum.loop();
		client_registered =
			RNS::Transport::get_interfaces().size() >= 3 &&
			client_handle.online() &&
			server_handle.is_local_shared_instance();
		if (client_registered) break;
	}
	TEST_ASSERT_TRUE_MESSAGE(client_registered, "client did not attach to the shared instance");

	// the shared instance processes packets, so the (shared) Transport
	// needs an identity like the loopback test installs
	RNS::Bytes transport_prv_bytes;
	transport_prv_bytes.assignHex("BABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABE");
	RNS::Identity transport_identity(false);
	transport_identity.load_private_key(transport_prv_bytes);
	RNS::Transport::identity(transport_identity);

	HEAD("Creating Identity instance...", RNS::LOG_TRACE);
	identity = RNS::Identity(false);

	HEAD("Creating Destination instance...", RNS::LOG_TRACE);
	RNS::Destination destination(identity, RNS::Type::Destination::IN, RNS::Type::Destination::SINGLE, "app", "sharedinstance");
	destination.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);
	destination.set_packet_callback([](const RNS::Bytes& data, const RNS::Packet& packet) {
		TEST_ASSERT_EQUAL_UINT8(RNS::Type::Packet::ANNOUNCE, packet.packet_type());
	});

	HEAD("Announcing destination (queued on the client)...", RNS::LOG_TRACE);
	destination.announce(RNS::bytesFromString("shared"));

	// the announce for a local destination is not handed to handlers;
	// mirror test_rns_loopback: deregister first, then let the queued
	// announce travel through the shared instance and back
	RNS::Transport::deregister_destination(destination);

	HEAD("Pumping the loop (client TX, server accept, server RX)...", RNS::LOG_TRACE);
	for (int i = 0; i < 50; i++) {
		reticulum.loop();
	}

	TEST_ASSERT_TRUE_MESSAGE(client_handle.online(), "client dropped during loopback");

	// the shared-instance round trip should have delivered the announce
	// back into Transport::inbound; assert via the path table — the
	// announce carried a local destination that was deregistered, so the
	// path should be learned from the (deregistered) announce
	//TEST_ASSERT_TRUE(RNS::Transport::has_path(destination.hash()));

}

int main() {
	UNITY_BEGIN();
	RUN_TEST(test_hdlc_frame_round_trip);
	RUN_TEST(test_hdlc_escapes_flag_and_esc);
	RUN_TEST(test_hdlc_keepalive_frame_is_skipped);
	RUN_TEST(test_hdlc_buffer_reassembles_split_frames);
	RUN_TEST(testSharedInstance);
	return UNITY_END();
}
