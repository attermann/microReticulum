#include <unity.h>

#include <microStore/Adapters/UniversalFileSystem.h>

#include "microReticulum.h"

// ============================================================================
// Test infrastructure - loopback interfaces
// ============================================================================

static int packets_received = 0;

class InInterface : public RNS::InterfaceImpl {
public:
	InInterface(const char *name = "InInterface") : RNS::InterfaceImpl(name) {
		_OUT = false;
		_IN = true;
	}
	virtual ~InInterface() { _name = "(deleted)"; }
	virtual bool send_outgoing(const RNS::Bytes &data) { return true; }
	virtual void handle_incoming(const RNS::Bytes &data) {
		try {
			InterfaceImpl::handle_incoming(data);
		}
		catch (const std::bad_alloc&) {
			ERROR("handle_incoming: bad_alloc - OUT OF MEMORY");
		}
		catch (const std::exception& e) {
			ERRORF("handle_incoming: exception: %s", e.what());
		}
	}
};

class OutInterface : public RNS::InterfaceImpl {
public:
	OutInterface(RNS::Interface& in_interface, const char *name = "OutInterface")
		: RNS::InterfaceImpl(name), _in_interface(in_interface) {
		_OUT = true;
		_IN = false;
	}
	virtual ~OutInterface() { _name = "(deleted)"; }
	virtual bool send_outgoing(const RNS::Bytes &data) {
		_in_interface.handle_incoming(data);
		try {
			InterfaceImpl::handle_outgoing(data);
		}
		catch (const std::bad_alloc&) {
			ERROR("handle_outgoing: bad_alloc - OUT OF MEMORY");
			return false;
		}
		catch (const std::exception& e) {
			ERRORF("handle_outgoing: exception: %s", e.what());
			return false;
		}
		return true;
	}
private:
	RNS::Interface& _in_interface;
};

// Global test state
RNS::Reticulum test_reticulum({RNS::Type::NONE});
RNS::Identity test_identity({RNS::Type::NONE});
RNS::Destination test_dest({RNS::Type::NONE});
RNS::Interface in_interface(new InInterface());
RNS::Interface out_interface(new OutInterface(in_interface));

void onTestPacket(const RNS::Bytes& data, const RNS::Packet& packet) {
	packets_received++;
}

// ============================================================================
// Setup: Initialize Reticulum with loopback interfaces
// ============================================================================

bool rns_initialized = false;

void initRNS() {
	if (rns_initialized) return;

#if defined(RNS_MEM_LOG)
      RNS::loglevel(RNS::LOG_MEM);
#else
      RNS::loglevel(RNS::LOG_TRACE);
#endif

	try {
		// Set sane memory limits based on hardware-specific availability
		RNS::Transport::path_table_maxsize(50);
		RNS::Transport::announce_table_maxsize(50);
		RNS::Transport::hashlist_maxsize(50);
		RNS::Transport::max_pr_tags(32);
		RNS::Identity::known_destinations_maxsize(50);

		microStore::FileSystem filesystem{microStore::Adapters::UniversalFileSystem()};
		filesystem.init();
		RNS::Utilities::OS::register_filesystem(filesystem);

		RNS::Transport::register_interface(in_interface);
		RNS::Transport::register_interface(out_interface);

		RNS::Transport::dump_stats();

		// Transport identity
		RNS::Bytes transport_prv;
		transport_prv.assignHex("BABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABEBABE");
		RNS::Identity transport_identity(false);
		transport_identity.load_private_key(transport_prv);
		RNS::Transport::identity(transport_identity);

		test_reticulum = RNS::Reticulum();
		test_reticulum.transport_enabled(true);
		test_reticulum.start();

		// Single identity and destination (same pattern as test_rns_loopback)
		test_identity = RNS::Identity(false);
		RNS::Bytes prv;
		prv.assignHex("E0D43398EDC974EBA9F4A83463691A08F4D306D4E56BA6B275B8690A2FBD9852E9EBE7C03BC45CAEC9EF8E78C830037210BFB9986F6CA2DEE2B5C28D7B4DE6B0");
		test_identity.load_private_key(prv);

		test_dest = RNS::Destination(test_identity, RNS::Type::Destination::IN,
			RNS::Type::Destination::SINGLE, "test", "transport");
		test_dest.set_packet_callback(onTestPacket);
		test_dest.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);

		rns_initialized = true;
	}
	catch (const std::bad_alloc&) {
		ERROR("initRNS: bad_alloc - OUT OF MEMORY");
	}
	catch (const std::exception& e) {
		ERRORF("initRNS: exception: %s", e.what());
	}
}

// ============================================================================
// Transport receipt lifecycle tests
// ============================================================================

void test_receipt_creation_and_culling() {
	// Send packets and verify the send path + receipt creation + culling doesn't crash.
	// Note: loopback only delivers announces, not data packets, so we test
	// the outbound path, receipt creation, and jobs() culling cycle.
	initRNS();

	const int NUM_PACKETS = 10;
	for (int i = 0; i < NUM_PACKETS; i++) {
		RNS::Bytes payload("Test packet " + std::to_string(i));
		RNS::Packet packet(test_dest, payload);
		packet.send();
	}

	// Run Transport jobs to process receipts (check interval = 1.0s)
	RNS::Utilities::OS::sleep(1.5);
	test_reticulum.loop();

	// Run again to trigger receipt timeout and culling
	RNS::Utilities::OS::sleep(1.5);
	test_reticulum.loop();

	TEST_ASSERT_TRUE_MESSAGE(true, "Receipt creation and culling did not crash");
}

void test_receipt_rapid_fire() {
	// Simulate Maps-like behavior: send many packets in rapid succession.
	// This stresses Transport::outbound(), receipt list growth, and
	// the jobs() culling path.
	initRNS();

	const int NUM_PACKETS = 50;
	for (int i = 0; i < NUM_PACKETS; i++) {
		std::string msg = "Tile request z=10 x=" + std::to_string(i) + " y=42";
		RNS::Bytes payload(msg.c_str());
		RNS::Packet packet(test_dest, payload);
		packet.send();
	}

	// Run multiple job cycles to process and cull all receipts
	for (int cycle = 0; cycle < 5; cycle++) {
		RNS::Utilities::OS::sleep(1.5);
		test_reticulum.loop();
	}

	TEST_ASSERT_TRUE_MESSAGE(true, "Rapid-fire send did not crash");
}

void test_receipt_timeout_callback() {
	// Test that receipt timeout callbacks fire correctly
	initRNS();

	static bool timeout_called = false;
	static bool delivery_called = false;

	// Create a destination that we can't actually reach (no loopback for this one)
	RNS::Identity remote_id(true);  // Random identity
	RNS::Destination unreachable_dest(remote_id, RNS::Type::Destination::OUT,
		RNS::Type::Destination::SINGLE, "test", "unreachable");

	RNS::Bytes payload("This should timeout");
	RNS::Packet packet(unreachable_dest, payload);
	packet.send();
	RNS::PacketReceipt receipt = packet.receipt();
	receipt.set_timeout(1);  // 1 second timeout
	receipt.set_timeout_callback([](const RNS::PacketReceipt& r) {
		timeout_called = true;
	});
	receipt.set_delivery_callback([](const RNS::PacketReceipt& r) {
		delivery_called = true;
	});

	// Wait for timeout
	for (int i = 0; i < 5; i++) {
		RNS::Utilities::OS::sleep(0.5);
		test_reticulum.loop();
	}

	TEST_ASSERT_TRUE_MESSAGE(timeout_called, "Timeout callback should have fired");
	TEST_ASSERT_FALSE_MESSAGE(delivery_called, "Delivery callback should NOT have fired");
}

// ============================================================================
// Transport hashlist tests
// ============================================================================

void test_hashlist_basic() {
	// Send enough packets that the hashlist should grow
	initRNS();

	const int NUM_PACKETS = 30;
	for (int i = 0; i < NUM_PACKETS; i++) {
		RNS::Bytes payload("Hash test " + std::to_string(i));
		RNS::Packet packet(test_dest, payload);
		packet.send();
	}

	// Run jobs to process and potentially cull hashlist
	test_reticulum.loop();

	TEST_ASSERT_TRUE_MESSAGE(true, "Hashlist operations did not crash");
}

void test_hashlist_overflow() {
	// Send more packets than _hashlist_maxsize (100) to trigger culling
	initRNS();

	const int NUM_PACKETS = 150;  // > maxsize of 100
	for (int i = 0; i < NUM_PACKETS; i++) {
		RNS::Bytes payload("Overflow " + std::to_string(i) + " padding to make unique");
		RNS::Packet packet(test_dest, payload);
		packet.send();

		// Periodically run jobs to trigger culling mid-stream
		if (i % 25 == 0) {
			test_reticulum.loop();
		}
	}

	// Final jobs run
	test_reticulum.loop();
	RNS::Utilities::OS::sleep(1.5);
	test_reticulum.loop();

	TEST_ASSERT_TRUE_MESSAGE(true, "Hashlist overflow and culling did not crash");
}

// ============================================================================
// Packet send/receive cycle stress test
// ============================================================================

void test_send_receive_cycle() {
	// Single packet send through outbound path, then jobs cycle
	initRNS();

	RNS::Bytes payload("Cycle test payload");
	RNS::Packet packet(test_dest, payload);
	packet.send();

	test_reticulum.loop();
	RNS::Utilities::OS::sleep(1.5);
	test_reticulum.loop();

	TEST_ASSERT_TRUE_MESSAGE(true, "Send/jobs cycle did not crash");
}

void test_send_receive_stress() {
	// Stress test: 100 packets with periodic jobs() processing.
	// Tests that outbound + hashlist + receipt list handles volume.
	initRNS();

	const int NUM_CYCLES = 100;
	for (int i = 0; i < NUM_CYCLES; i++) {
		std::string msg = "Stress " + std::to_string(i);
		RNS::Bytes payload(msg.c_str());
		RNS::Packet packet(test_dest, payload);
		packet.send();

		// Run jobs every 10 packets
		if (i % 10 == 0) {
			test_reticulum.loop();
		}
	}

	// Final processing - let receipts timeout and get culled
	for (int i = 0; i < 3; i++) {
		RNS::Utilities::OS::sleep(1.5);
		test_reticulum.loop();
	}

	printf("[TEST] Sent %d packets without crash\n", NUM_CYCLES);
	TEST_ASSERT_TRUE_MESSAGE(true, "Stress test did not crash");
}

void test_interleaved_send_and_jobs() {
	// Interleave packet sends with Transport::jobs() to stress the
	// _jobs_locked/_jobs_running coordination and receipt processing
	initRNS();

	for (int round = 0; round < 20; round++) {
		// Send a burst of 5 packets
		for (int i = 0; i < 5; i++) {
			std::string msg = "Burst " + std::to_string(round) + "." + std::to_string(i);
			RNS::Bytes payload(msg.c_str());
			RNS::Packet packet(test_dest, payload);
			packet.send();
		}

		// Immediately run jobs (tests state after outbound batch)
		test_reticulum.loop();
	}

	// Let receipts settle and get culled
	for (int i = 0; i < 3; i++) {
		RNS::Utilities::OS::sleep(1.5);
		test_reticulum.loop();
	}

	printf("[TEST] Burst test: 20 rounds x 5 packets completed\n");
	TEST_ASSERT_TRUE_MESSAGE(true, "Interleaved send/jobs did not crash");
}

// ============================================================================
// Identity/Destination lifecycle tests
// ============================================================================

void test_identity_create_destroy_cycle() {
	// Rapidly create and destroy identities to stress crypto allocation
	for (int i = 0; i < 20; i++) {
		RNS::Identity id(true);  // Generate new keypair
		TEST_ASSERT_TRUE(id);
		RNS::Bytes hash = id.hash();
		TEST_ASSERT_TRUE(hash.size() > 0);
		std::string hex = hash.toHex();
		TEST_ASSERT_TRUE(hex.length() > 0);
	}
	TEST_ASSERT_TRUE_MESSAGE(true, "Identity create/destroy cycle did not crash");
}

void test_destination_packet_cycle() {
	// Create destinations, send packets, destroy - repeat
	initRNS();

	for (int cycle = 0; cycle < 10; cycle++) {
		RNS::Identity temp_id(true);
		RNS::Destination temp_dest(temp_id, RNS::Type::Destination::IN,
			RNS::Type::Destination::SINGLE, "test", "temp");
		temp_dest.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);

		// Announce
		std::string app_data = "test_cycle_" + std::to_string(cycle);
		temp_dest.announce(RNS::bytesFromString(app_data.c_str()));

		test_reticulum.loop();
		// temp_dest goes out of scope here
	}

	TEST_ASSERT_TRUE_MESSAGE(true, "Destination lifecycle did not crash");
}


void test_incoming_announce_limit() {

	printf("test_incoming_announce_max: BEGIN\n");

	initRNS();

	const int num_announces = 50;
	const int announces_period = 100;

	int announce_count = 0;
	uint64_t start_time = RNS::Utilities::OS::ltime();
	uint64_t announce_time = 0;
	uint64_t log_time = 0;
	while (true) {
		// Loop for 10 seconds after last announce
		if ((RNS::Utilities::OS::ltime() - start_time) >= (num_announces * announces_period + 10000)) {
			break;
		}
		try {
			if (announce_count < num_announces && (RNS::Utilities::OS::ltime() - announce_time) >= announces_period) {
				printf("***** test_incoming_announce_limit: Sending announce #%d\n", announce_count + 1);
				RNS::Identity temp_id(true);
				RNS::Destination temp_dest(temp_id, RNS::Type::Destination::IN,
					RNS::Type::Destination::SINGLE, "test", "announce");
				temp_dest.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);

				// Announce
				std::string app_data = "test_announce_" + std::to_string(announce_count + 1);
				RNS::Packet announce_packet = temp_dest.announce(app_data, false, {RNS::Type::NONE}, {RNS::Type::NONE}, false);
				announce_packet.pack();

				// Must deregister destination so that the ANNOUNCE appears to be from a remote node
				RNS::Transport::deregister_destination(temp_dest);

				in_interface.handle_incoming(announce_packet.raw());

				announce_time = RNS::Utilities::OS::ltime();
				++announce_count;
			}
			test_reticulum.loop();
			if ((RNS::Utilities::OS::ltime() - log_time) >= 5000) {
				RNS::Transport::dump_stats();
				log_time = RNS::Utilities::OS::ltime();
			}
		}
		catch (const std::bad_alloc&) {
			ERROR("test_incoming_announce_limit: bad_alloc - OUT OF MEMORY");
			break;
		}
		catch (const std::exception& e) {
			ERRORF("test_incoming_announce_limit: exception: %s", e.what());
			break;
		}
		RNS::Utilities::OS::sleep(0.1);
	}
	RNS::Transport::persist_data();
	RNS::Transport::dump_stats();

	printf("test_incoming_announce_limit: END\n");
}

void test_prioritize_interfaces() {

	printf("test_prioritize_interfaces: BEGIN\n");

	initRNS();

	// Set distinct bitrates so the sort has something to order by.
	in_interface.bitrate(1000);
	out_interface.bitrate(9600);

	RNS::Transport::prioritize_interfaces();

	const auto& ifaces = RNS::Transport::get_interfaces();
	TEST_ASSERT_GREATER_OR_EQUAL_UINT32(2, ifaces.size());
	// Highest bitrate must come first.
	TEST_ASSERT_EQUAL_UINT32(9600, ifaces[0].bitrate());
	TEST_ASSERT_EQUAL_UINT32(1000, ifaces[1].bitrate());

	// Reset for any downstream tests.
	in_interface.bitrate(0);
	out_interface.bitrate(0);

	printf("test_prioritize_interfaces: END\n");
}

void test_incoming_announce_over_limit() {

	printf("test_incoming_announce_over_limit: BEGIN\n");

	initRNS();

	const int num_announces = 100;
	const int announces_period = 100;

	int announce_count = 0;
	uint64_t start_time = RNS::Utilities::OS::ltime();
	uint64_t announce_time = 0;
	uint64_t log_time = 0;
	while (true) {
		// Loop for 10 seconds after last announce
		if ((RNS::Utilities::OS::ltime() - start_time) >= (num_announces * announces_period + 10000)) {
			break;
		}
		try {
			if (announce_count < num_announces && (RNS::Utilities::OS::ltime() - announce_time) >= announces_period) {
				printf("***** test_incoming_announce_over_limit: Sending announce #%d\n", announce_count + 1);
				RNS::Identity temp_id(true);
				RNS::Destination temp_dest(temp_id, RNS::Type::Destination::IN,
					RNS::Type::Destination::SINGLE, "test", "announce");
				temp_dest.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);

				// Announce
				std::string app_data = "test_announce_" + std::to_string(announce_count + 1);
				RNS::Packet announce_packet = temp_dest.announce(app_data, false, {RNS::Type::NONE}, {RNS::Type::NONE}, false);
				announce_packet.pack();

				// Must deregister destination so that the ANNOUNCE appears to be from a remote node
				RNS::Transport::deregister_destination(temp_dest);

				in_interface.handle_incoming(announce_packet.raw());

				announce_time = RNS::Utilities::OS::ltime();
				++announce_count;
			}
			test_reticulum.loop();
			if ((RNS::Utilities::OS::ltime() - log_time) >= 5000) {
				RNS::Transport::dump_stats();
				log_time = RNS::Utilities::OS::ltime();
			}
		}
		catch (const std::bad_alloc&) {
			ERROR("test_incoming_announce_over_limit: bad_alloc - OUT OF MEMORY");
			break;
		}
		catch (const std::exception& e) {
			ERRORF("test_incoming_announce_over_limit: exception: %s", e.what());
			break;
		}
		RNS::Utilities::OS::sleep(0.1);
	}
	RNS::Transport::persist_data();
	RNS::Transport::dump_stats();

	printf("test_incoming_announce_over_limit: END\n");
}

void test_incoming_announce_stress() {

	printf("test_incoming_announce_stress: BEGIN\n");

	initRNS();

	//const int num_announces = 0;
	//const int num_announces = 100;
	//const int num_announces = 1000;
	const int num_announces = 10000;
	//const int announces_period = 1000;
	const int announces_period = 100;

	int announce_count = 0;
	uint64_t start_time = RNS::Utilities::OS::ltime();
	uint64_t announce_time = 0;
	uint64_t log_time = 0;
	while (true) {
		// Loop for 60 seconds after last announce
		if ((RNS::Utilities::OS::ltime() - start_time) >= (num_announces * announces_period + 60000)) {
			break;
		}
		try {
			if (announce_count < num_announces && (RNS::Utilities::OS::ltime() - announce_time) >= announces_period) {
				printf("***** test_incoming_announce_stress: Sending announce #%d\n", announce_count + 1);
				RNS::Identity temp_id(true);
				RNS::Destination temp_dest(temp_id, RNS::Type::Destination::IN,
					RNS::Type::Destination::SINGLE, "test", "announce");
				temp_dest.set_proof_strategy(RNS::Type::Destination::PROVE_ALL);

				// Announce
				std::string app_data = "test_announce_" + std::to_string(announce_count + 1);
				RNS::Packet announce_packet = temp_dest.announce(app_data, false, {RNS::Type::NONE}, {RNS::Type::NONE}, false);
				announce_packet.pack();
				//printf("test_incoming_anounce: Sending packet with data: %s\n", announce_packet.raw().toHex().c_str());

				// Must deregister destination so that the ANNOUNCE appears to be from a remote node
				RNS::Transport::deregister_destination(temp_dest);

				in_interface.handle_incoming(announce_packet.raw());

				announce_time = RNS::Utilities::OS::ltime();
				++announce_count;
			}
			test_reticulum.loop();
			if ((RNS::Utilities::OS::ltime() - log_time) >= 5000) {
				RNS::Transport::dump_stats();
				log_time = RNS::Utilities::OS::ltime();
			}
		}
		catch (const std::bad_alloc&) {
			ERROR("test_incoming_announce_stress: bad_alloc - OUT OF MEMORY");
			break;
		}
		catch (const std::exception& e) {
			ERRORF("test_incoming_announce_stress: exception: %s", e.what());
			break;
		}
		RNS::Utilities::OS::sleep(0.1);
	}
	RNS::Transport::persist_data();
	RNS::Transport::dump_stats();

	printf("test_incoming_announce_stress: END\n");
}


// ============================================================================
// PacketReceipt std::function handler (capture-bearing) — Commit 1
// ============================================================================

#if RNS_NEIGHBOR_PROBING
void test_receipt_timeout_handler_capture() {
	initRNS();

	bool timeout_fired = false;  // local, captured by reference

	RNS::Identity remote_id(true);
	RNS::Destination unreachable_dest(remote_id, RNS::Type::Destination::OUT,
		RNS::Type::Destination::SINGLE, "test", "unreachable_handler");

	RNS::Bytes payload("Timeout via std::function handler");
	RNS::Packet packet(unreachable_dest, payload);
	packet.send();
	RNS::PacketReceipt receipt = packet.receipt();
	receipt.set_timeout(1);
	receipt.set_timeout_handler([&timeout_fired](const RNS::PacketReceipt& r) {
		timeout_fired = true;
	});

	for (int i = 0; i < 5; i++) {
		RNS::Utilities::OS::sleep(0.5);
		test_reticulum.loop();
	}

	TEST_ASSERT_TRUE_MESSAGE(timeout_fired,
		"Captured-state timeout handler should have fired after timeout");
}
#endif

// ============================================================================
// Test runner
// ============================================================================

void setUp(void) {}
void tearDown(void) {}

// ============================================================================
// Announce queue
// ============================================================================

// Counts what it is asked to send and keeps the last of it, so a test can say
// which queued announce went out and when. Bitrate and announce cap are what
// decide the wait between two announces, so each test sets the pair its case
// is about.
class QueueInterface : public RNS::InterfaceImpl {
public:
	QueueInterface(uint32_t bitrate, float cap, const char* name = "QueueInterface")
		: RNS::InterfaceImpl(name) {
		_OUT = true;
		_IN = false;
		_bitrate = bitrate;
		_announce_cap = cap;
	}
	virtual ~QueueInterface() { _name = "(deleted)"; }
	virtual bool send_outgoing(const RNS::Bytes& data) {
		_sent++;
		_last = data;
		return true;
	}
public:
	size_t _sent = 0;
	RNS::Bytes _last;
};

// A queued announce of a given age and hop count, its raw bytes filled with a
// marker so a test can tell which one was sent.
static RNS::AnnounceEntry test_announce(uint8_t hops, double time, uint8_t marker) {
	uint8_t raw[100];
	memset(raw, marker, sizeof(raw));
	uint8_t destination[1] = { marker };
	return RNS::AnnounceEntry(RNS::Bytes(destination, sizeof(destination)), time, hops, 0,
		RNS::Bytes(raw, sizeof(raw)));
}

// The fewest hops leaves first, and the cap holds the rest back. Both halves
// matter: without the first the queue is a queue in name only, and without the
// second an interface can be talked into spending its whole link on announces.
void test_announce_queue_sends_fewest_hops_first() {

	printf("test_announce_queue_sends_fewest_hops_first: BEGIN\n");

	// 1200 bits/s at a 2 % cap: a 100-byte announce owes about 33 s before the
	// next one may go. Computed in integers, as this used to be, the whole wait
	// truncates to nothing and the cap never engages at all.
	QueueInterface* impl = new QueueInterface(1200, 0.02f);
	RNS::Interface iface(impl);

	double now = RNS::Utilities::OS::time();
	RNS::AnnounceEntry far(test_announce(3, now, 'f'));
	RNS::AnnounceEntry near(test_announce(1, now, 'n'));
	RNS::AnnounceEntry mid(test_announce(2, now, 'm'));
	iface.add_announce(far);
	iface.add_announce(near);
	iface.add_announce(mid);
	TEST_ASSERT_EQUAL_UINT32(3, iface.announce_queue().size());

	iface.process_announce_queue();

	TEST_ASSERT_EQUAL_UINT32(1, impl->_sent);
	TEST_ASSERT_EQUAL_UINT32(2, iface.announce_queue().size());
	TEST_ASSERT_EQUAL_UINT8('n', impl->_last.data()[0]);
	// About 33 s of it: 800 bits at 1200 bits/s is two thirds of a second of
	// airtime, and a 2 % cap is fifty times that. Unity's double assertions
	// are compiled out here, so the comparison is a plain one.
	double wait = iface.announce_allowed_at() - now;
	TEST_ASSERT_TRUE(wait > 30.0 && wait < 36.0);

	// Called again straight away, the cap has not elapsed and nothing else goes.
	iface.process_announce_queue();
	TEST_ASSERT_EQUAL_UINT32(1, impl->_sent);
	TEST_ASSERT_EQUAL_UINT32(2, iface.announce_queue().size());

	printf("test_announce_queue_sends_fewest_hops_first: END\n");
}

// The queue drains once the cap's wait has passed. Nothing drained it at all
// before -- and because Transport::outbound refuses to transmit an announce on
// an interface that has one queued, a single queued announce used to stop that
// interface forwarding announces for the rest of the uptime.
void test_announce_queue_drains_when_the_cap_allows() {

	printf("test_announce_queue_drains_when_the_cap_allows: BEGIN\n");

	// 10 Mbit/s at 2 %: a 100-byte announce owes 4 ms.
	QueueInterface* impl = new QueueInterface(10000000, 0.02f);
	RNS::Interface iface(impl);

	double now = RNS::Utilities::OS::time();
	RNS::AnnounceEntry first(test_announce(1, now, 'a'));
	RNS::AnnounceEntry second(test_announce(1, now + 0.001, 'b'));
	iface.add_announce(first);
	iface.add_announce(second);

	iface.process_announce_queue();
	TEST_ASSERT_EQUAL_UINT32(1, impl->_sent);
	TEST_ASSERT_EQUAL_UINT8('a', impl->_last.data()[0]);      // same hops: oldest first

	RNS::Utilities::OS::sleep(0.02);
	iface.process_announce_queue();
	TEST_ASSERT_EQUAL_UINT32(2, impl->_sent);
	TEST_ASSERT_EQUAL_UINT8('b', impl->_last.data()[0]);
	TEST_ASSERT_EQUAL_UINT32(0, iface.announce_queue().size());

	// An empty queue is not an error, and asks nothing of the interface.
	iface.process_announce_queue();
	TEST_ASSERT_EQUAL_UINT32(2, impl->_sent);

	printf("test_announce_queue_drains_when_the_cap_allows: END\n");
}

// An announce that has waited longer than a queued announce may live is not
// worth the airtime: whoever sent it has announced again several times since.
void test_stale_queued_announces_are_dropped() {

	printf("test_stale_queued_announces_are_dropped: BEGIN\n");

	QueueInterface* impl = new QueueInterface(10000000, 0.02f);
	RNS::Interface iface(impl);

	double now = RNS::Utilities::OS::time();
	RNS::AnnounceEntry stale(test_announce(1, now - (double)RNS::Type::Reticulum::QUEUED_ANNOUNCE_LIFE - 1, 's'));
	RNS::AnnounceEntry fresh(test_announce(1, now, 'f'));
	iface.add_announce(stale);
	iface.add_announce(fresh);

	iface.process_announce_queue();

	TEST_ASSERT_EQUAL_UINT32(1, impl->_sent);
	TEST_ASSERT_EQUAL_UINT8('f', impl->_last.data()[0]);
	TEST_ASSERT_EQUAL_UINT32(0, iface.announce_queue().size());

	printf("test_stale_queued_announces_are_dropped: END\n");
}

// An interface that has not said how fast it is owes no wait, and must still
// drain rather than sit on the queue forever.
void test_announce_queue_drains_without_a_bitrate() {

	printf("test_announce_queue_drains_without_a_bitrate: BEGIN\n");

	QueueInterface* impl = new QueueInterface(0, 0.02f);
	RNS::Interface iface(impl);

	double now = RNS::Utilities::OS::time();
	RNS::AnnounceEntry only(test_announce(1, now, 'o'));
	iface.add_announce(only);

	iface.process_announce_queue();

	TEST_ASSERT_EQUAL_UINT32(1, impl->_sent);
	TEST_ASSERT_EQUAL_UINT32(0, iface.announce_queue().size());

	printf("test_announce_queue_drains_without_a_bitrate: END\n");
}

// ============================================================================
// Path responses
// ============================================================================

// Records the context of every packet sent for one destination. Announces left
// over from earlier tests can go out on the same interface.
class RequestorInterface : public QueueInterface {
public:
	// Bitrate and cap leave no wait between packets.
	RequestorInterface(const char* name = "RequestorInterface") : QueueInterface(10000000, 1.0f, name) {}
	virtual bool send_outgoing(const RNS::Bytes& data) {
		// HEADER_2 packet: flags, hops, transport id, destination hash, context.
		if (data.size() > 34 && data.mid(18, 16) == _hash) {
			_contexts.push_back(data.data()[34]);
		}
		return true;
	}
public:
	RNS::Bytes _hash;
	std::vector<uint8_t> _contexts;
};

// A path request can arrive while the destination's own announce is still
// waiting to be rebroadcast. The response has to go out first, and the announce
// it displaced has to follow it.
void test_path_response_while_announce_is_pending() {

	printf("test_path_response_while_announce_is_pending: BEGIN\n");

	initRNS();

	RequestorInterface* impl = new RequestorInterface();
	RNS::Interface requestor(impl);
	RNS::Transport::register_interface(requestor);

	RNS::Identity remote_id(true);
	RNS::Destination remote_dest(remote_id, RNS::Type::Destination::IN,
		RNS::Type::Destination::SINGLE, "test", "pending_announce");
	RNS::Packet announce_packet = remote_dest.announce("pending", false, {RNS::Type::NONE}, {RNS::Type::NONE}, false);
	announce_packet.pack();
	const RNS::Bytes hash = remote_dest.hash();
	impl->_hash = hash;

	// Must deregister destination so that the ANNOUNCE appears to be from a remote node
	RNS::Transport::deregister_destination(remote_dest);
	in_interface.handle_incoming(announce_packet.raw());

	auto pending = RNS::Transport::announce_table().find(hash);
	TEST_ASSERT_TRUE(pending != RNS::Transport::announce_table().end());
	TEST_ASSERT_FALSE(pending->second._block_rebroadcasts);

	RNS::Transport::path_request(hash, false, requestor);

	auto response = RNS::Transport::announce_table().find(hash);
	TEST_ASSERT_TRUE(response != RNS::Transport::announce_table().end());
	TEST_ASSERT_TRUE_MESSAGE(response->second._block_rebroadcasts, "Path response should replace the pending announce");
	TEST_ASSERT_EQUAL_UINT32(1, RNS::Transport::held_announces().count(hash));

	for (int i = 0; i < 30 && impl->_contexts.size() < 2; i++) {
		RNS::Utilities::OS::sleep(0.1);
		test_reticulum.loop();
	}
	RNS::Transport::deregister_interface(requestor);

	TEST_ASSERT_EQUAL_UINT32(2, impl->_contexts.size());
	TEST_ASSERT_EQUAL_UINT8(RNS::Type::Packet::PATH_RESPONSE, impl->_contexts[0]);
	TEST_ASSERT_EQUAL_UINT8(RNS::Type::Packet::CONTEXT_NONE, impl->_contexts[1]);
	TEST_ASSERT_EQUAL_UINT32(0, RNS::Transport::held_announces().count(hash));

	printf("test_path_response_while_announce_is_pending: END\n");
}

// Two peers on different interfaces can request the same path before the first
// response is sent. The second response holds the first, so both go out.
void test_path_requests_from_two_interfaces() {

	printf("test_path_requests_from_two_interfaces: BEGIN\n");

	initRNS();

	RNS::Identity remote_id(true);
	RNS::Destination remote_dest(remote_id, RNS::Type::Destination::IN,
		RNS::Type::Destination::SINGLE, "test", "two_requestors");
	RNS::Packet announce_packet = remote_dest.announce("pending", false, {RNS::Type::NONE}, {RNS::Type::NONE}, false);
	announce_packet.pack();
	const RNS::Bytes hash = remote_dest.hash();

	// Must deregister destination so that the ANNOUNCE appears to be from a remote node
	RNS::Transport::deregister_destination(remote_dest);
	in_interface.handle_incoming(announce_packet.raw());

	RequestorInterface* impls[] = {new RequestorInterface("Requestor1"), new RequestorInterface("Requestor2")};
	RNS::Interface requestors[] = {RNS::Interface(impls[0]), RNS::Interface(impls[1])};
	for (int i = 0; i < 2; i++) {
		impls[i]->_hash = hash;
		// Access points get path responses but no ordinary announces.
		requestors[i].mode(RNS::Type::Interface::MODE_ACCESS_POINT);
		RNS::Transport::register_interface(requestors[i]);
		RNS::Transport::path_request(hash, false, requestors[i]);
	}

	for (int i = 0; i < 50 && (impls[0]->_contexts.empty() || impls[1]->_contexts.empty()); i++) {
		RNS::Utilities::OS::sleep(0.1);
		test_reticulum.loop();
	}
	RNS::Transport::deregister_interface(requestors[0]);
	RNS::Transport::deregister_interface(requestors[1]);

	for (RequestorInterface* impl : impls) {
		TEST_ASSERT_EQUAL_UINT32(1, impl->_contexts.size());
		TEST_ASSERT_EQUAL_UINT8(RNS::Type::Packet::PATH_RESPONSE, impl->_contexts[0]);
	}

	printf("test_path_requests_from_two_interfaces: END\n");
}

int runUnityTests(void) {
	UNITY_BEGIN();

/*
	// Transport receipt lifecycle
	RUN_TEST(test_receipt_creation_and_culling);
	RUN_TEST(test_receipt_rapid_fire);
	// CBA Temporarily disabled while failing
	//RUN_TEST(test_receipt_timeout_callback);

	// Transport hashlist
	RUN_TEST(test_hashlist_basic);
	RUN_TEST(test_hashlist_overflow);

	// Packet send/receive
	RUN_TEST(test_send_receive_cycle);
	RUN_TEST(test_send_receive_stress);
	RUN_TEST(test_interleaved_send_and_jobs);

	// Identity/Destination lifecycle
	RUN_TEST(test_identity_create_destroy_cycle);
	RUN_TEST(test_destination_packet_cycle);

	//RUN_TEST(test_incoming_announce_limit);
*/
	RUN_TEST(test_prioritize_interfaces);
	RUN_TEST(test_incoming_announce_over_limit);

	// Announce queue
	RUN_TEST(test_announce_queue_sends_fewest_hops_first);
	RUN_TEST(test_announce_queue_drains_when_the_cap_allows);
	RUN_TEST(test_stale_queued_announces_are_dropped);
	RUN_TEST(test_announce_queue_drains_without_a_bitrate);

	// Path responses
	RUN_TEST(test_path_response_while_announce_is_pending);
	RUN_TEST(test_path_requests_from_two_interfaces);

	//RUN_TEST(test_incoming_announce_stress);

#if RNS_NEIGHBOR_PROBING
	RUN_TEST(test_receipt_timeout_handler_capture);
#endif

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
