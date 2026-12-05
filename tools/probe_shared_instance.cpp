/* Passive shared-instance probe: attach to a running Python rnsd on
 * 127.0.0.1:37428 and report connectivity + any inbound frames. Sends
 * nothing — read-only verification of wire compatibility.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <microReticulum.h>
#include <microReticulum/Interfaces/LocalInterface.h>
#include <microStore/Adapters/PosixFileSystem.h>

#include <cstdio>
#include <thread>
#include <chrono>

int main() {
	// never touch a real Reticulum config dir: the C++ port defaults the
	// storage path to the process cwd, so pin it to a throwaway root
	RNS::Reticulum::storagepath("/tmp/volvelle-probe-rns");
	microStore::Adapters::PosixFileSystem posix_fs;
	microStore::FileSystem filesystem{posix_fs};
	RNS::Utilities::OS::register_filesystem(filesystem);
	RNS::Reticulum reticulum;
	reticulum.transport_enabled(false);
	reticulum.start();

	RNS::Interface client(new RNS::Interfaces::LocalClientInterface("Local shared instance", 37428));
	RNS::Transport::register_interface(client);
	if (!client.start()) {
		printf("probe: could not connect to shared instance\n");
		return 1;
	}

	for (int i = 0; i < 20; i++) {
		reticulum.loop();
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
	}

	printf("probe: online=%d\n", client.online() ? 1 : 0);
	printf("probe: is_connected_to_shared_instance=%d\n",
	    client.is_connected_to_shared_instance() ? 1 : 0);
	printf("probe: rx frames=%zu bytes=%zu\n", (size_t)client.rx(), (size_t)client.traffic_counter_rxb());
	return 0;
}
