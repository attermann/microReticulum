/*
 * Local shared-instance interfaces: the loopback transport multiplexer
 * that lets several Reticulum processes on one machine share a single
 * transport (the Python reference's rnsd model, RNS/Interfaces/
 * LocalInterface.py).
 *
 * The server (usually the first instance on the machine, or a dedicated
 * daemon) listens on TCP 127.0.0.1:<port> (default 37428, Python's
 * local_interface_port) and wraps every accepted connection in a client
 * interface. Clients simply connect — there is no handshake; packets
 * flow as HDLC frames both ways and the daemon forwards between all
 * attached clients and its own hardware interfaces. A connected client
 * disables its own transport: the shared instance does all transport
 * work (Python: is_connected_to_shared_instance).
 *
 * macOS does not support Linux's abstract AF_UNIX sockets, so the C++
 * port implements the TCP mode, which is what Python uses on macOS and
 * Windows and what reticulum-js dials by default.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "../Interface.h"
#include "../Bytes.h"
#include "HDLC.h"

#include <stdint.h>
#include <vector>

namespace RNS {
namespace Interfaces {

	class LocalServerInterface : public RNS::InterfaceImpl {
	public:
		//p Python Reticulum.local_interface_port default
		static const int DEFAULT_PORT = 37428;

	public:
		LocalServerInterface(const char* name = "Shared Instance") :
			InterfaceImpl(name) {}
		virtual ~LocalServerInterface();

		// per-instance endpoint, set before start()
		inline void configure(int port) { _port = port; }

		/*virtual*/ bool start();
		/*virtual*/ void stop();
		/*virtual*/ void loop();
		/*virtual*/ void detach();

		/*virtual*/ inline std::string toString() const {
			return "Shared Instance[" + std::to_string(_port) + "]";
		}

	protected:
		// the server interface itself never transmits; it only accepts
		// connections and forwards between them (Python process_outgoing: pass)
		/*virtual*/ inline bool send_outgoing(const Bytes& data) {
			(void)data;
			return true;
		}

	private:
		void acceptClients();

		int _listen_fd = -1;
		int _port = DEFAULT_PORT;
		uint32_t _clients = 0;
	};

	class LocalClientInterface : public RNS::InterfaceImpl {
	public:
		//p Python LocalClientInterface.RECONNECT_WAIT
		static const double RECONNECT_WAIT;

	public:
		// initiator: dial the shared instance on 127.0.0.1:<port>
		LocalClientInterface(const char* name, int port);
		// adopted: a connection accepted by the local server (the daemon
		// side of a client attach); never reconnects
		LocalClientInterface(int fd, uint16_t peer_port);
		virtual ~LocalClientInterface();

		/*virtual*/ bool start();
		/*virtual*/ void stop();
		/*virtual*/ void loop();
		/*virtual*/ void detach();

		// daemon side: link the accepted connection back to its server so
		// Transport's local-client detection (parent_interface ->
		// is_local_shared_instance) and hop counting work. The wrapper
		// shares the server's canonical shared_ptr control block — a second
		// independent owner of the same raw pointer would double-delete.
		void setParentServer(std::shared_ptr<InterfaceImpl> server) {
			_parent_interface = HInterface(new Interface(server));
		}

		// adopted-connection defaults (called by the server before start());
		// set directly on the impl — the Interface handle's setters are
		// protected and the server owns the client impl anyway
		void configureAdopted() {
			_IN = true;
			_OUT = true;
			_mode = RNS::Type::Interface::MODE_FULL;
			_bitrate = 1000 * 1000;
			_HW_MTU = RNS::Type::Reticulum::MTU;
			_AUTOCONFIGURE_MTU = true;
		}

		/*virtual*/ inline std::string toString() const {
			if (_adopted) {
				return "LocalInterface[" + std::to_string(_peer_port) + "]";
			}
			return "LocalInterface[" + std::to_string(_target_port) + "]";
		}

	protected:
		/*virtual*/ bool send_outgoing(const Bytes& data);

	private:
		bool connectSocket();
		void drainInbound();
		void flushOutbound();
		void teardownConnection();

		int _socket = -1;
		bool _adopted = false;
		bool _initiator = false;
		int _target_port = 0;
		uint16_t _peer_port = 0;
		double _next_reconnect = 0.0;
		HdlcReceiveBuffer _rxbuf;
		std::vector<uint8_t> _txbuf;
	};

}
}
