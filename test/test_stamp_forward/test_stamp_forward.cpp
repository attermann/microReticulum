#include <unity.h>

#include <microStore/Adapters/UniversalFileSystem.h>

#include "microReticulum.h"
#include "microReticulum/Cryptography/Stamps.h"

#include <stdlib.h>
#include <unistd.h>

// A transport node passing on a path request for a destination it doesn't
// know has to send the requester's stamp with it, as the reference does. The
// stamp covers the destination and the tag, and neither changes on the way.

static const double COST = 6;

class RecordingInterface : public RNS::InterfaceImpl {
public:
	RecordingInterface(const char* name) : RNS::InterfaceImpl(name) { _IN = true; _OUT = true; _online = true; }
	virtual bool send_outgoing(const RNS::Bytes& data) {
		sent.push_back(data);
		InterfaceImpl::handle_outgoing(data);
		return true;
	}
	std::vector<RNS::Bytes> sent;
};

RNS::Reticulum reticulum({RNS::Type::NONE});

void testForwardedPathRequestKeepsItsStamp() {
	RNS::Transport::set_stamp_values(COST, COST, 0, COST, COST);

	RecordingInterface* near = new RecordingInterface("near");
	RecordingInterface* far = new RecordingInterface("far");
	RNS::Interface near_interface(near), far_interface(far);
	near_interface.mode(RNS::Type::Interface::MODE_GATEWAY);
	far_interface.mode(RNS::Type::Interface::MODE_GATEWAY);
	RNS::Transport::register_interface(near_interface);
	RNS::Transport::register_interface(far_interface);

	reticulum = RNS::Reticulum();
	reticulum.transport_enabled(true);
	reticulum.probe_destination_enabled(false);
	reticulum.remote_management_enabled(false);
	reticulum.start();

	RNS::Bytes wanted = RNS::Cryptography::random(16);
	RNS::Bytes requester = RNS::Cryptography::random(16);
	RNS::Bytes tag = RNS::Cryptography::random(16);
	RNS::Bytes stamp;
	double value = 0;
	uint32_t rounds = 0;
	TEST_ASSERT_TRUE(RNS::Cryptography::Stamps::mine_stamp(wanted + tag, COST, RNS::Type::Identity::STAMPLENGTH, []() { return false; }, stamp, value, rounds));

	uint8_t header[2] = {RNS::Type::Identity::EXTPAYLOADMARKER, 0x00};
	RNS::Destination path_request({RNS::Type::NONE}, RNS::Type::Destination::OUT, RNS::Type::Destination::PLAIN, "rnstransport", "path.request");
	RNS::Packet packet(path_request, wanted + requester + tag + RNS::Bytes(header, 2) + stamp);
	packet.pack();
	near_interface.handle_incoming(packet.raw());

	// Sent on straight away, without waiting for a mining tick
	TEST_ASSERT_EQUAL_MESSAGE(1, far->sent.size(), "path requests passed on");
	const RNS::Bytes& forwarded = far->sent[0];
	TEST_ASSERT_EQUAL_STRING_MESSAGE(stamp.toHex().c_str(), forwarded.right(RNS::Type::Identity::STAMPLENGTH).toHex().c_str(), "stamp passed on");
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
	// Everything here is written relative to the working directory
	char dir[] = "/tmp/test_stamp_forward.XXXXXX";
	if (!mkdtemp(dir) || chdir(dir) != 0) return 1;

	microStore::FileSystem filesystem{microStore::Adapters::UniversalFileSystem()};
	filesystem.init();
	RNS::Utilities::OS::register_filesystem(filesystem);

	UNITY_BEGIN();
	RUN_TEST(testForwardedPathRequestKeepsItsStamp);
	return UNITY_END();
}
