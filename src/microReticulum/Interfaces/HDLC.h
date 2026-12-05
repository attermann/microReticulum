/*
 * HDLC byte-stuffing framer for stream-oriented RNS interfaces.
 *
 * Mirrors the Python reference RNS/Interfaces/util/HDLC.py: FLAG (0x7E)
 * delimits frames, ESC (0x7D) escapes itself and FLAG (escaped byte =
 * original XOR 0x20). The shared-instance local interface carries packets
 * in exactly this framing; a zero-length frame (two consecutive FLAGs) is
 * a keepalive that the receive buffer skips.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "../Bytes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace RNS {
namespace Interfaces {

	class HDLC {
	public:
		static constexpr uint8_t FLAG = 0x7E;
		static constexpr uint8_t ESC = 0x7D;
		static constexpr uint8_t ESC_MASK = 0x20;

		//p data.replace(ESC, ESC+ESC^MASK).replace(FLAG, ESC+FLAG^MASK)
		static Bytes escape(const Bytes& data) {
			Bytes out;
			for (size_t i = 0; i < data.size(); i++) {
				uint8_t b = data[i];
				if (b == ESC || b == FLAG) {
					uint8_t pair[2] = {ESC, static_cast<uint8_t>(b ^ ESC_MASK)};
					out.append(pair, 2);
				}
				else {
					out.append(&b, 1);
				}
			}
			return out;
		}

		// returns an empty Bytes on an incomplete tail escape (the
		// receive buffer only feeds whole frames, so this is a guard,
		// not a normal path)
		static Bytes unescape(const Bytes& data) {
			Bytes out;
			for (size_t i = 0; i < data.size(); i++) {
				if (data[i] == ESC) {
					if (i + 1 >= data.size()) {
						return Bytes();
					}
					i++;
					uint8_t b = data[i] ^ ESC_MASK;
					out.append(&b, 1);
				}
				else {
					out.append(&data[i], 1);
				}
			}
			return out;
		}

		//p FLAG + escape(data) + FLAG
		static Bytes frame(const Bytes& data) {
			Bytes out;
			uint8_t flag = FLAG;
			out.append(&flag, 1);
			out.append(escape(data));
			out.append(&flag, 1);
			return out;
		}
	};

	/*
	 * Assembles HDLC frames from an arbitrary byte stream, mirroring the
	 * Python reference ReceiveBuffer: scan for FLAG-delimited spans,
	 * unescape, and deliver frames within (min_len, max_len]. Zero-length
	 * frames (keepalives) and over/undersized spans are skipped silently.
	 */
	class HdlcReceiveBuffer {
	public:
		using FrameCallback = std::function<void(const Bytes&)>;

		HdlcReceiveBuffer(size_t min_frame_len, size_t max_frame_len, FrameCallback on_frame) :
			_min_frame_len(min_frame_len),
			_max_frame_len(max_frame_len),
			_on_frame(on_frame) {}

		void feed(const uint8_t* data, size_t len) {
			if (data && len > 0) {
				_buf.insert(_buf.end(), data, data + len);
			}
			while (true) {
				size_t frame_start = findFlag(_off);
				if (frame_start == npos) {
					reset();
					return;
				}
				size_t frame_end = findFlag(frame_start + 1);
				if (frame_end == npos) {
					// partial frame: keep buffering unless the stream is
					// running away without a terminator
					if (_buf.size() - _off > _max_frame_len * 2) {
						reset();
					}
					return;
				}
				Bytes raw(&_buf[frame_start + 1], frame_end - frame_start - 1);
				Bytes frame = HDLC::unescape(raw);
				if (frame.size() > _min_frame_len && frame.size() <= _max_frame_len) {
					if (_on_frame) {
						_on_frame(frame);
					}
				}
				_off = frame_end;
				if (_off >= _buf.size() / 2) {
					_buf.erase(_buf.begin(), _buf.begin() + _off);
					_off = 0;
				}
			}
		}

		void reset() {
			_buf.clear();
			_off = 0;
		}

		size_t buffered() const {
			return _buf.size() - _off;
		}

	private:
		size_t findFlag(size_t from) const {
			for (size_t i = from; i < _buf.size(); i++) {
				if (_buf[i] == HDLC::FLAG) {
					return i;
				}
			}
			return npos;
		}

		static const size_t npos = static_cast<size_t>(-1);

		size_t _min_frame_len;
		size_t _max_frame_len;
		FrameCallback _on_frame;
		std::vector<uint8_t> _buf;
		size_t _off = 0;
	};

}
}
