/*
 * Local shared-instance interfaces (implementation).
 *
 * Wire-compatible with the Python reference LocalServerInterface /
 * LocalClientInterface and reticulum-js's local_client.js: TCP
 * 127.0.0.1:37428 (macOS/Windows mode; Linux's abstract AF_UNIX mode is
 * a possible follow-up), HDLC framing, no handshake, transport work
 * delegated to the shared instance.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "LocalInterface.h"

#include "../Log.h"
#include "../Transport.h"
#include "../Type.h"

#include <arpa/inet.h>
#include <cmath>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace RNS {
namespace Interfaces {

	const double LocalClientInterface::RECONNECT_WAIT = 8.0;

	namespace {

		double monoTime() {
			struct timeval tv;
			if (gettimeofday(&tv, 0) != 0) {
				return 0.0;
			}
			return (double)tv.tv_sec + (double)tv.tv_usec / 1000000.0;
		}

		void setNonBlocking(int fd) {
			int flags = fcntl(fd, F_GETFL, 0);
			if (flags >= 0) {
				fcntl(fd, F_SETFL, flags | O_NONBLOCK);
			}
		}

		void enableKeepalive(int fd) {
			int one = 1;
			setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
		}

		// closes a socket fd, guarding against -1/EBADF
		void closeFd(int& fd) {
			if (fd >= 0) {
				::close(fd);
				fd = -1;
			}
		}

	}

	// -- LocalServerInterface ------------------------------------------------

	LocalServerInterface::~LocalServerInterface() {
		detach();
	}

	bool LocalServerInterface::start() {
		if (_listen_fd >= 0) {
			return true;
		}
		int fd = ::socket(AF_INET, SOCK_STREAM, 0);
		if (fd < 0) {
			ERRORF("LocalServerInterface: cannot create socket: %s", strerror(errno));
			return false;
		}
		//p ThreadingTCPServer.server_bind: SO_REUSEADDR
		int reuse = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = htons((uint16_t)_port);
		if (::bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
			ERRORF("LocalServerInterface: cannot bind 127.0.0.1:%d: %s", _port, strerror(errno));
			closeFd(fd);
			return false;
		}
		if (::listen(fd, 16) != 0) {
			ERRORF("LocalServerInterface: cannot listen: %s", strerror(errno));
			closeFd(fd);
			return false;
		}
		setNonBlocking(fd);
		_listen_fd = fd;
		//p self.is_local_shared_instance = True
		_is_local_shared_instance = true;
		_IN = true;
		_OUT = false;
		_online = true;
		DEBUGF("LocalServerInterface: listening on 127.0.0.1:%d", _port);
		return true;
	}

	void LocalServerInterface::stop() {
		detach();
	}

	void LocalServerInterface::detach() {
		closeFd(_listen_fd);
		_online = false;
	}

	void LocalServerInterface::loop() {
		if (!_online || _listen_fd < 0) {
			return;
		}
		acceptClients();
	}

	void LocalServerInterface::acceptClients() {
		while (true) {
			sockaddr_in peer{};
			socklen_t peer_len = sizeof(peer);
			int fd = ::accept(_listen_fd, (struct sockaddr*)&peer, &peer_len);
			if (fd < 0) {
				if (errno == EAGAIN || errno == EWOULDBLOCK) {
					return;
				}
				if (errno == EINTR) {
					continue;
				}
				ERRORF("LocalServerInterface: accept failed: %s", strerror(errno));
				return;
			}
			//p interface_name = str(handler.client_address[1])
			uint16_t peer_port = ntohs(peer.sin_port);
			_clients += 1;
			LocalClientInterface* client = new LocalClientInterface(fd, peer_port);
			RNS::Interface handle(client);
			//p spawned_interface.parent_interface = self
			client->setParentServer(shared_from_this());
			client->configureAdopted();
			RNS::Transport::register_interface(handle);
			DEBUGF("LocalServerInterface: client attached from 127.0.0.1:%u (%u attached)",
			    (unsigned)peer_port, (unsigned)_clients);
		}
	}

	// -- LocalClientInterface ------------------------------------------------

	LocalClientInterface::LocalClientInterface(const char* name, int port) :
		InterfaceImpl(name),
		_initiator(true),
		_target_port(port),
		_rxbuf(RNS::Type::Reticulum::HEADER_MINSIZE, 262144,
		    [this](const Bytes& frame) { handle_incoming(frame); }) {}

	LocalClientInterface::LocalClientInterface(int fd, uint16_t peer_port) :
		InterfaceImpl("LocalClientInterface"),
		_socket(fd),
		_adopted(true),
		_peer_port(peer_port),
		_rxbuf(RNS::Type::Reticulum::HEADER_MINSIZE, 262144,
		    [this](const Bytes& frame) { handle_incoming(frame); }) {}

	LocalClientInterface::~LocalClientInterface() {
		detach();
	}

	bool LocalClientInterface::start() {
		if (_adopted) {
			if (_socket >= 0) {
				setNonBlocking(_socket);
				enableKeepalive(_socket);
				_online = true;
				_IN = true;
				_OUT = true;
			}
			return _socket >= 0;
		}
		// initiator: dial the shared instance; a failed first dial is not
		// fatal — loop() retries after RECONNECT_WAIT (Python reconnects
		// for the lifetime of the process)
		_IN = true;
		_OUT = true;
		return connectSocket();
	}

	bool LocalClientInterface::connectSocket() {
		int fd = ::socket(AF_INET, SOCK_STREAM, 0);
		if (fd < 0) {
			return false;
		}
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = htons((uint16_t)_target_port);
		if (::connect(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0) {
			closeFd(fd);
			return false;
		}
		setNonBlocking(fd);
		enableKeepalive(fd);
		_socket = fd;
		_online = true;
		_HW_MTU = RNS::Type::Reticulum::MTU;
		_AUTOCONFIGURE_MTU = true;
		//p self.is_connected_to_shared_instance = True
		_is_connected_to_shared_instance = true;
		DEBUGF("LocalClientInterface: connected to shared instance on 127.0.0.1:%d", _target_port);
		return true;
	}

	void LocalClientInterface::stop() {
		detach();
	}

	void LocalClientInterface::detach() {
		closeFd(_socket);
		_online = false;
	}

	void LocalClientInterface::loop() {
		if (_online && _socket >= 0) {
			drainInbound();
			flushOutbound();
			return;
		}
		if (_initiator && !_adopted && !_online) {
			double now = monoTime();
			if (now >= _next_reconnect) {
				_next_reconnect = now + RECONNECT_WAIT;
				if (!connectSocket()) {
					TRACE("LocalClientInterface: shared instance not available, retrying");
				}
			}
		}
	}

	void LocalClientInterface::drainInbound() {
		uint8_t chunk[4096];
		while (true) {
			ssize_t n = ::recv(_socket, chunk, sizeof(chunk), MSG_DONTWAIT);
			if (n > 0) {
				_rxbuf.feed(chunk, (size_t)n);
				continue;
			}
			if (n == 0) {
				// orderly shutdown: the shared instance went away
				DEBUG("LocalClientInterface: shared instance closed the connection");
				teardownConnection();
				return;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				return;
			}
			if (errno == EINTR) {
				continue;
			}
			DEBUGF("LocalClientInterface: connection error: %s", strerror(errno));
			teardownConnection();
			return;
		}
	}

	void LocalClientInterface::flushOutbound() {
		if (_txbuf.empty() || _socket < 0) {
			return;
		}
		while (!_txbuf.empty()) {
			ssize_t n = ::send(_socket, _txbuf.data(), _txbuf.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
			if (n > 0) {
				_txbuf.erase(_txbuf.begin(), _txbuf.begin() + n);
				continue;
			}
			if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
				return;
			}
			if (n < 0 && errno == EINTR) {
				continue;
			}
			teardownConnection();
			return;
		}
	}

	void LocalClientInterface::teardownConnection() {
		closeFd(_socket);
		_rxbuf.reset();
		_txbuf.clear();
		_online = false;
		if (_adopted) {
			// daemon side: deregister the dead client interface; keep our own
			// shared reference so the impl survives the deregistration itself
			std::shared_ptr<InterfaceImpl> self_impl = shared_from_this();
			RNS::Interface self(self_impl);
			RNS::Transport::deregister_interface(self);
			return;
		}
		// initiator side: Python calls Transport.shared_connection_disappeared()
		// and keeps retrying; loop() re-dials after RECONNECT_WAIT
		_next_reconnect = monoTime() + RECONNECT_WAIT;
	}

	bool LocalClientInterface::send_outgoing(const Bytes& data) {
		if (!_online || _socket < 0) {
			return false;
		}
		Bytes framed = HDLC::frame(data);
		_txbuf.insert(_txbuf.end(), framed.data(), framed.data() + framed.size());
		flushOutbound();
		return true;
	}

}
}
