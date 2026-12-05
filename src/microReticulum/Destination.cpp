/*
 * Copyright (c) 2023 Chad Attermann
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

#include "Destination.h"

#include "Transport.h"
#include "Interface.h"
#include "Packet.h"
#include "Log.h"
#include "Cryptography/Stamps.h"

#include <vector>
#include <algorithm>
#include <cmath>
#include <time.h>
#include <string.h>

using namespace RNS;
using namespace RNS::Type::Destination;
using namespace RNS::Utilities;

void Destination::set_stamp_value(double value) {
	assert(_object);
	_object->_target_value = std::min((double)Cryptography::Stamps::STAMP_COST_CAP, std::max(value, Transport::stamp_destination_value()));
}

double Destination::target_stamp_value() const {
	assert(_object);
	return std::min((double)Cryptography::Stamps::STAMP_COST_CAP, std::max(_object->_target_value, Transport::stamp_destination_value()));
}

void Destination::set_link_cost(double cost) {
	assert(_object);
	_object->_link_cost = std::max(0.0, std::min(cost, (double)Cryptography::Stamps::LINK_COST_CAP));
}

double Destination::link_cost() const {
	assert(_object);
	double cost = _object->_link_cost;
	if (cost < 0) cost = Transport::stamp_lr_cost();
	return std::max(0.0, std::min(cost, (double)Cryptography::Stamps::STAMP_COST_CAP));
}

Destination::Destination(const Identity& identity, const directions direction, const types type, const char* app_name, const char* aspects) : _object(new Object(identity)) {
	assert(_object);
	MEMF("Destination object creating..., this: %p, data: %p", (void*)this, (void*)_object.get());

	// Check input values and build name string
	if (strchr(app_name, '.') != nullptr) {
		throw std::invalid_argument("Dots can't be used in app names");
	}
	//TRACEF("Destination::Destination: app name: %s", app_name);

	_object->_type = type;
	_object->_direction = direction;

	std::string fullaspects(aspects);
	if (!identity && direction == IN && _object->_type != PLAIN) {
		TRACE("Destination::Destination: identity not provided, creating new one");
		_object->_identity = Identity();
		// CBA TODO determine why identity.hexhash is added both here and by expand_name called below
		fullaspects += "." + _object->_identity.hexhash();
	}
	//TRACEF("Destination::Destination: full aspects: %s", fullaspects.c_str());

	if (_object->_identity && _object->_type == PLAIN) {
		throw std::invalid_argument("Selected destination type PLAIN cannot hold an identity");
	}

	_object->_name = expand_name(_object->_identity, app_name, fullaspects.c_str());
	//TRACEF("Destination::Destination: name: %s", _object->_name.c_str());

	// Generate the destination address hash
	//TRACE("Destination::Destination: creating hash...");
	_object->_hash = hash(_object->_identity, app_name, fullaspects.c_str());
	_object->_hexhash = _object->_hash.toHex();
	TRACEF("Destination::Destination: hash: %s", _object->_hash.toHex().c_str());
	//TRACE("Destination::Destination: creating name hash...");
    //p self.name_hash = RNS.Identity.full_hash(self.expand_name(None, app_name, *aspects).encode("utf-8"))[:(RNS.Identity.NAME_HASH_LENGTH//8)]
	_object->_name_hash = name_hash(app_name, aspects);
	//TRACEF("Destination::Destination: name hash: %s", _object->_name_hash.toHex().c_str());

	// Load a persisted announce stamp if one is available, so a
	// restart does not have to re-mine the proof-of-work
	if (Type::Transport::STAMP_DESTINATIONS && direction == IN && _object->_identity && _object->_type == SINGLE) {
		Bytes stamp;
		double stamp_value = 0;
		if (Identity::load_destination_stamp(_object->_hash, stamp_material(), Transport::stamp_destination_cost(), stamp, stamp_value)) {
			_object->_stamp = stamp;
			_object->_stamp_value = stamp_value;
			DEBUGF("Loaded stamp with value %f for %s", stamp_value, _object->_hash.toHex().c_str());
		}
	}

	//TRACE("Destination::Destination: calling register_destination");
	Transport::register_destination(*this);

	MEMF("Destination object created, this: %p, data: %p", (void*)this, (void*)_object.get());
}

Destination::Destination(const Identity& identity, const Type::Destination::directions direction, const Type::Destination::types type, const Bytes& hash) : _object(new Object(identity)) {
	assert(_object);
	MEMF("Destination object creating..., this: %p, data: %p", (void*)this, (void*)_object.get());

	_object->_type = type;
	_object->_direction = direction;

	if (_object->_identity && _object->_type == PLAIN) {
		throw std::invalid_argument("Selected destination type PLAIN cannot hold an identity");
	}

	_object->_hash = hash;
	_object->_hexhash = _object->_hash.toHex();
	TRACEF("Destination::Destination: hash: %s", _object->_hash.toHex().c_str());
	//TRACE("Destination::Destination: creating name hash...");
    //p self.name_hash = RNS.Identity.full_hash(self.expand_name(None, app_name, *aspects).encode("utf-8"))[:(RNS.Identity.NAME_HASH_LENGTH//8)]
	_object->_name_hash = name_hash("unknown", "unknown");
	//TRACEF("Destination::Destination: name hash: %s", _object->_name_hash.toHex().c_str());

	//TRACE("Destination::Destination: calling register_destination");
	Transport::register_destination(*this);

	MEMF("Destination object created, this: %p, data: %p", (void*)this, (void*)_object.get());
}

/*virtual*/ Destination::~Destination() {
	MEMF("Destination object destroyed, this: %p, data: %p", (void*)this, (void*)_object.get());
	if (_object && _object.use_count() == 1) {
		MEM("Destination object has last data reference");

		// CBA Can't call deregister_destination here because it's possible (likely even) that Destination
		//  is being destructed from that same collection which will result in a llop and memory errors.
		//TRACE("Destination::~Destination: calling deregister_destination");
		//Transport::deregister_destination(*this);
	}
}

/*
:returns: A destination name in adressable hash form, for an app_name and a number of aspects.
*/
/*static*/ Bytes Destination::hash(const Identity& identity, const char* app_name, const char* aspects) {
	//p name_hash = Identity::full_hash(Destination.expand_name(None, app_name, *aspects).encode("utf-8"))[:(RNS.Identity.NAME_HASH_LENGTH//8)]
	//p addr_hash_material = name_hash
	Bytes addr_hash_material = name_hash(app_name, aspects);
	if (identity) {
		addr_hash_material << identity.hash();
	}

    //p return RNS.Identity.full_hash(addr_hash_material)[:RNS.Reticulum.TRUNCATED_HASHLENGTH//8]
	// CBA TODO valid alternative?
	//return Identity::full_hash(addr_hash_material).left(Type::Reticulum::TRUNCATED_HASHLENGTH/8);
	return Identity::truncated_hash(addr_hash_material);
}

/*
:returns: A name in hash form, for an app_name and a number of aspects.
*/
/*static*/ Bytes Destination::name_hash(const char* app_name, const char* aspects) {
	//p name_hash = Identity::full_hash(Destination.expand_name(None, app_name, *aspects).encode("utf-8"))[:(RNS.Identity.NAME_HASH_LENGTH//8)]
	return Identity::full_hash(expand_name({Type::NONE}, app_name, aspects)).left(Type::Identity::NAME_HASH_LENGTH/8);
}

/*
:returns: A tuple containing the app name and a list of aspects, for a full-name string.
*/
/*static*/ std::vector<std::string> Destination::app_and_aspects_from_name(const char* full_name) {
	//p components = full_name.split(".")
	//p return (components[0], components[1:])
	std::vector<std::string> components;
	std::string name(full_name);
	std::size_t pos = name.find('.');
	components.push_back(name.substr(0, pos));
	if (pos != std::string::npos) {
		components.push_back(name.substr(pos+1));
	}
	return components;
}

/*
:returns: A destination name in adressable hash form, for a full name string and Identity instance.
*/
/*static*/ Bytes Destination::hash_from_name_and_identity(const char* full_name, const Identity& identity) {
	//p app_name, aspects = Destination.app_and_aspects_from_name(full_name)
	//p return Destination.hash(identity, app_name, *aspects)
	std::vector<std::string> components = app_and_aspects_from_name(full_name);
	if (components.size() == 0) {
		return {Bytes::NONE};
	}
	if (components.size() == 1) {
		return hash(identity, components[0].c_str(), "");
	}
	return hash(identity, components[0].c_str(), components[1].c_str());
}

/*
:returns: A string containing the full human-readable name of the destination, for an app_name and a number of aspects.
*/
/*static*/ std::string Destination::expand_name(const Identity& identity, const char* app_name, const char* aspects) {

	if (strchr(app_name, '.') != nullptr) {
		throw std::invalid_argument("Dots can't be used in app names");
	}

	std::string name(app_name);

	if (aspects != nullptr) {
		name += std::string(".") + aspects;
	}

	if (identity) {
		name += "." + identity.hexhash();
	}

	return name;
}

/*
Creates an announce packet for this destination and broadcasts it on all
relevant interfaces. Application specific data can be added to the announce.

:param app_data: *bytes* containing the app_data.
:param path_response: Internal flag used by :ref:`RNS.Transport<api-transport>`. Ignore.
*/
//Packet Destination::announce(const Bytes& app_data /*= {}*/, bool path_response /*= false*/, const Interface& attached_interface /*= {Type::NONE}*/, const Bytes& tag /*= {}*/, bool send /*= true*/) {
Packet Destination::announce(const Bytes& app_data, bool path_response, const Interface& attached_interface, const Bytes& tag /*= {}*/, bool send /*= true*/) {
	assert(_object);
	TRACE("Destination::announce: announcing destination...");

	if (_object->_type != SINGLE) {
		throw std::invalid_argument("Only SINGLE destination types can be announced");
	}

	if (_object->_direction != IN) {
		throw std::invalid_argument("Only IN destination types can be announced");
	}

	try {
		double now = OS::time();
		auto it = _object->_path_responses.begin();
		while (it != _object->_path_responses.end()) {
			// vector
			//Response& entry = *it;
			// map
			PathResponse& entry = (*it).second;
			if (now > (entry.first + PR_TAG_WINDOW)) {
				it = _object->_path_responses.erase(it);
			}
			else {
				++it;
			}
		}

		Bytes announce_data;

/*
		// CBA TEST
		TRACE("Destination::announce: performing path test...");
		TRACE("Destination::announce: inserting path...");
		_object->_path_responses.insert({Bytes("foo_tag"), {0, Bytes("this is foo tag")}});
		TRACE("Destination::announce: inserting path...");
		_object->_path_responses.insert({Bytes("test_tag"), {0, Bytes("this is test tag")}});
		if (path_response) {
			TRACE("Destination::announce: path_response is true");
		}
		if (!tag.empty()) {
			TRACE("Destination::announce: tag is specified");
			std::string tagstr((const char*)tag.data(), tag.size());
			DEBUGF("Destination::announce: tag: %s", tagstr.c_str());
			DEBUGF("Destination::announce: tag len: %lu", tag.size());
			TRACE("Destination::announce: searching for tag...");
			if (_object->_path_responses.find(tag) != _object->_path_responses.end()) {
				TRACE("Destination::announce: found tag in _path_responses");
				DEBUGF("Destination::announce: data: %s", _object->_path_responses[tag].second.toString().c_str());
			}
			else {
				TRACE("Destination::announce: tag not found in _path_responses");
			}
		}
		TRACE("Destination::announce: path test finished");
*/

		if (path_response && !tag.empty() && _object->_path_responses.find(tag) != _object->_path_responses.end()) {
			// This code is currently not used, since Transport will block duplicate
			// path requests based on tags. When multi-path support is implemented in
			// Transport, this will allow Transport to detect redundant paths to the
			// same destination, and select the best one based on chosen criteria,
			// since it will be able to detect that a single emitted announce was
			// received via multiple paths. The difference in reception time will
			// potentially also be useful in determining characteristics of the
			// multiple available paths, and to choose the best one.
			//z TRACEF("Using cached announce data for answering path request with tag %s", RNS.prettyhexrep(tag).c_str());
			announce_data << _object->_path_responses[tag].second;
		}
		else {
			Bytes destination_hash = _object->_hash;
			//p random_hash = Identity::get_random_hash()[0:5] << int(time.time()).to_bytes(5, "big")
			// CBA Append 5-byte big-endian timestamp to random_hash
			uint64_t now = (uint64_t)OS::time();
			uint8_t time_bytes[5] = {
				(uint8_t)((now >> 32) & 0xFF),
				(uint8_t)((now >> 24) & 0xFF),
				(uint8_t)((now >> 16) & 0xFF),
				(uint8_t)((now >>  8) & 0xFF),
				(uint8_t)( now        & 0xFF)
			};
			Bytes random_hash = Cryptography::random(5) + Bytes(time_bytes, 5);

			Bytes new_app_data(app_data);
			if (new_app_data.empty() && !_object->_default_app_data.empty()) {
				new_app_data = _object->_default_app_data;
			}

			// Stamp the announce. The stamp and the announced link
			// request cost are carried in a trailing extension payload
			// that is part of the signed app_data.
			if (Type::Transport::STAMP_DESTINATIONS) {
				if (!stamp()) {
					if (send) {
						// Queue for background stamp generation and
						// announce emission once the stamp is ready
						if (stamp_job_queued()) {
							TRACEF("Destination::announce: stamp generation already queued for %s", _object->_hash.toHex().c_str());
							return {Type::NONE};
						}
						if (Transport::queue_destination_stamp(*this, new_app_data, path_response, attached_interface, tag)) {
							stamp_job_queued(true);
						}
						return {Type::NONE};
					}
					else {
						// Mining synchronously, as the caller expects a
						// complete packet to be returned
						Bytes stamp;
						double value = 0;
						uint32_t rounds = 0;
						if (!Cryptography::Stamps::mine_stamp(Cryptography::Stamps::stamp_workblock(stamp_material()), target_stamp_value(), Type::Identity::STAMPLENGTH, []() { return false; }, stamp, value, rounds)) {
							ERRORF("Destination::announce: could not generate destination stamp for %s, announce cancelled", _object->_hash.toHex().c_str());
							return {Type::NONE};
						}
						set_stamp(stamp, value);
					}
				}

				Bytes cost_bytes = Cryptography::Stamps::cost_to_bytes(link_cost());
				Bytes ext_payload;
				uint8_t ext_header[2] = {Type::Identity::EXTPAYLOADMARKER, 0x00};
				ext_payload << Bytes(ext_header, 2) << stamp() << Bytes(cost_bytes.data() + 1, 1) << Bytes(cost_bytes.data(), 1);
				new_app_data << ext_payload;
			}

			Bytes signed_data;
			//TRACEF("Destination::announce: hash:         %s", _object->_hash.toHex().c_str());
			//TRACEF("Destination::announce: public key:   %s", _object->_identity.get_public_key().toHex().c_str());
			//TRACEF("Destination::announce: name hash:    %s", _object->_name_hash.toHex().c_str());
			//TRACEF("Destination::announce: random hash:  %s", random_hash.toHex().c_str());
			//TRACEF("Destination::announce: app data:     %s", new_app_data.toHex().c_str());
			//TRACEF("Destination::announce: app data text:%s", new_app_data.toString().c_str());
			signed_data << _object->_hash << _object->_identity.get_public_key() << _object->_name_hash << random_hash;
			if (new_app_data) {
				signed_data << new_app_data;
			}
			//TRACEF("Destination::announce: signed data:  %s", signed_data.toHex().c_str());

			Bytes signature(_object->_identity.sign(signed_data));
			//TRACEF("Destination::announce: signature:    %s", signature.toHex().c_str());

			announce_data << _object->_identity.get_public_key() << _object->_name_hash << random_hash << signature;

			if (new_app_data) {
				announce_data << new_app_data;
			}

			// CBA ACCUMULATES
			try {
				_object->_path_responses.insert({tag, {OS::time(), announce_data}});
			}
			catch (const std::bad_alloc&) {
				ERRORF("announce: bad_alloc - OUT OF MEMORY, path response not stored for %s", _object->_hash.toHex().c_str());
			}
			catch (const std::exception& e) {
				ERRORF("announce: exception storing path response: %s", e.what());
			}
		}
		//TRACEF("Destination::announce: announce_data:%s", announce_data.toHex().c_str());

		Type::Packet::context_types announce_context = Type::Packet::CONTEXT_NONE;
		if (path_response) {
			announce_context = Type::Packet::PATH_RESPONSE;
		}

		//TRACE("Destination::announce: creating announce packet...");
		//p announce_packet = RNS.Packet(self, announce_data, RNS.Packet.ANNOUNCE, context = announce_context, attached_interface = attached_interface)
		//Packet announce_packet(*this, announce_data, Type::Packet::ANNOUNCE, announce_context, Type::Transport::BROADCAST, Type::Packet::HEADER_1, nullptr, attached_interface);
		Packet announce_packet = Packet(*this, announce_data)
			.attached_interface(attached_interface)
			.packet_type(Type::Packet::ANNOUNCE)
			.context(announce_context);
		// transport_type=BROADCAST and header_type=HEADER_1 are the defaults.

		if (send) {
			TRACE("Destination::announce: sending announce packet...");
			announce_packet.send();
			return {Type::NONE};
		}
		else {
			return announce_packet;
		}
	}
	catch (const std::bad_alloc&) {
		ERRORF("announce: bad_alloc - OUT OF MEMORY, announce not sent for %s", _object->_hash.toHex().c_str());
		return {Type::NONE};
	}
	catch (const std::exception& e) {
		ERRORF("announce: exception during announce: %s", e.what());
		return {Type::NONE};
	}
}

Packet Destination::announce(const Bytes& app_data /*= {}*/, bool path_response /*= false*/) {
	return announce(app_data, path_response, {Type::NONE});
}


/*
Registers a request handler.

:param path: The path for the request handler to be registered.
:param response_generator: A function or method with the signature *response_generator(path, data, request_id, link_id, remote_identity, requested_at)* to be called. Whatever this funcion returns will be sent as a response to the requester. If the function returns ``None``, no response will be sent.
:param allow: One of ``RNS.Destination.ALLOW_NONE``, ``RNS.Destination.ALLOW_ALL`` or ``RNS.Destination.ALLOW_LIST``. If ``RNS.Destination.ALLOW_LIST`` is set, the request handler will only respond to requests for identified peers in the supplied list.
:param allowed_list: A list of *bytes-like* :ref:`RNS.Identity<api-identity>` hashes.
:raises: ``ValueError`` if any of the supplied arguments are invalid.
*/
void Destination::register_request_handler(const Bytes& path, RequestHandler::response_generator generator, Type::Destination::request_policies allow /*= Type::Destination::request_policies::ALLOW_NONE*/, std::initializer_list<Bytes> allowed_list /*= {}*/, bool auto_compress /*= true*/) {
	assert(_object);
	if (!path) throw std::invalid_argument("Invalid path specified");
	else if (generator == nullptr) throw std::invalid_argument("Invalid response generator specified");
	Bytes path_hash(Identity::truncated_hash(path));
	_object->_request_handlers.insert({path_hash, {path, generator, allow, allowed_list, auto_compress}});
}

void Destination::register_request_handler(const Bytes& path, RequestHandler::response_generator generator, Type::Destination::request_policies allow, const std::set<Bytes>& allowed_list, bool auto_compress /*= true*/) {
	assert(_object);
	if (!path) throw std::invalid_argument("Invalid path specified");
	else if (generator == nullptr) throw std::invalid_argument("Invalid response generator specified");
	Bytes path_hash(Identity::truncated_hash(path));
	_object->_request_handlers.insert({path_hash, {path, generator, allow, allowed_list, auto_compress}});
}

/*
Deregisters a request handler.

:param path: The path for the request handler to be deregistered.
:returns: True if the handler was deregistered, otherwise False.
*/
bool Destination::deregister_request_handler(const Bytes& path) {
	assert(_object);
	Bytes path_hash(Identity::truncated_hash(path));
	//auto handler_iter = _object->_request_handlers.find(path_hash);
	//if (handler_iter != _object->_request_handlers.end()) {
	//	_object->_request_handlers.erase(path_hash);
	//	return true;
	//}
	//return false;
	return (_object->_request_handlers.erase(path_hash) > 0);
}

void Destination::receive(const Packet& packet) {
	assert(_object);
	if (packet.packet_type() == Type::Packet::LINKREQUEST) {
		Bytes plaintext(packet.data());
		incoming_link_request(plaintext, packet);
	}
	else {
		// CBA TODO Why isn't the Packet decrypting itself?
		Bytes plaintext(decrypt(packet.data()));
		//TRACEF("Destination::receive: decrypted data: %s", plaintext.toHex().c_str());
		if (plaintext) {
			if (packet.packet_type() == Type::Packet::DATA) {
				if (_object->_callbacks._packet) {
					try {
						_object->_callbacks._packet(plaintext, packet);
					}
					catch (const std::exception& e) {
						DEBUGF("Error while executing receive callback from %s. The contained exception was: %s", toString().c_str(), e.what());
					}
				}
			}
		}
	}
}

void Destination::incoming_link_request(const Bytes& data, const Packet& packet) {
	assert(_object);
	if (_object->_accept_link_requests) {
TRACE("***** Accepting link request");
		RNS::Link link = Link::validate_request(*this, data, packet);
		if (link) {
			try {
				_object->_links.insert(link);
			}
			catch (const std::bad_alloc&) {
				ERROR("incoming_link_request: bad_alloc - OUT OF MEMORY, link not tracked");
			}
			catch (const std::exception& e) {
				ERRORF("incoming_link_request: exception tracking link: %s", e.what());
			}
		}
	}
}

/*
Encrypts information for ``RNS.Destination.SINGLE`` or ``RNS.Destination.GROUP`` type destination.

:param plaintext: A *bytes-like* containing the plaintext to be encrypted.
:raises: ``ValueError`` if destination does not hold a necessary key for encryption.
*/
/*virtual*/ const Bytes Destination::encrypt(const Bytes& data) {
	assert(_object);
	TRACE("Destination::encrypt: encrypting data...");

	if (_object->_type == PLAIN) {
		return data;
	}

	if (_object->_type == SINGLE && _object->_identity) {
		return _object->_identity.encrypt(data);
	}

// TODO
/*
	if (_object->_type == GROUP {
		if hasattr(self, "prv") and self.prv != None:
			try:
				return self.prv.encrypt(plaintext)
			except Exception as e:
				RNS.log("The GROUP destination could not encrypt data", RNS.LOG_ERROR)
				RNS.log("The contained exception was: "+str(e), RNS.LOG_ERROR)
		else:
			raise ValueError("No private key held by GROUP destination. Did you create or load one?")
	}
*/

	// CBA Reference implementation does not handle this default case
	// CBA TODO Determine of returning plaintext is appropriate here (for now it's necessary for PROOF packets)
	return data;
}

/*
Decrypts information for ``RNS.Destination.SINGLE`` or ``RNS.Destination.GROUP`` type destination.

:param ciphertext: *Bytes* containing the ciphertext to be decrypted.
:raises: ``ValueError`` if destination does not hold a necessary key for decryption.
*/
/*virtual*/ const Bytes Destination::decrypt(const Bytes& data) {
	assert(_object);
	TRACE("Destination::decrypt: decrypting data...");

	if (_object->_type == PLAIN) {
		return data;
	}

	if (_object->_type == SINGLE && _object->_identity) {
		return _object->_identity.decrypt(data);
	}

/*
	if (_object->_type == GROUP) {
		if hasattr(self, "prv") and self.prv != None:
			try:
				return self.prv.decrypt(ciphertext)
			except Exception as e:
				RNS.log("The GROUP destination could not decrypt data", RNS.LOG_ERROR)
				RNS.log("The contained exception was: "+str(e), RNS.LOG_ERROR)
		else:
			raise ValueError("No private key held by GROUP destination. Did you create or load one?")
	}
*/
	// MOCK
	return {Bytes::NONE};
}

/*
Signs information for ``RNS.Destination.SINGLE`` type destination.

:param message: *Bytes* containing the message to be signed.
:returns: A *bytes-like* containing the message signature, or *None* if the destination could not sign the message.
*/
/*virtual*/ const Bytes Destination::sign(const Bytes& message) {
	assert(_object);
	if (_object->_type == SINGLE && _object->_identity) {
		return _object->_identity.sign(message);
	}
	return {Bytes::NONE};
}

bool Destination::has_link(const Link& link) {
	assert(_object);
	return (_object->_links.count(link) > 0);
}

void Destination::remove_link(const Link& link) {
	assert(_object);
	_object->_links.erase(link);
}
