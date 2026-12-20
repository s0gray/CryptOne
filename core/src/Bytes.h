/*
 * This file is part of the CryptOne distribution (https://github.com/s0gray/CryptOne).
 * Copyright (c) 2022-2026 Sergey Salata.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

// Little-endian encoding helpers for the binary vault formats (internal).

#include "cryptone/Error.h"

#include <cstdint>
#include <string>

namespace cryptone {

class ByteWriter {
public:
	void u8(uint8_t v) { s_.push_back(static_cast<char>(v)); }
	void u16(uint16_t v) { for (int i = 0; i < 2; i++) u8(static_cast<uint8_t>(v >> (8 * i))); }
	void u64(uint64_t v) { for (int i = 0; i < 8; i++) u8(static_cast<uint8_t>(v >> (8 * i))); }
	void raw(const std::string& b) { s_ += b; }
	void str16(const std::string& b) {
		if (b.size() > 0xffff)
			throw Error("string too long");
		u16(static_cast<uint16_t>(b.size()));
		raw(b);
	}
	const std::string& data() const { return s_; }

private:
	std::string s_;
};

class ByteReader {
public:
	explicit ByteReader(const std::string& s, size_t pos = 0) : s_(s), pos_(pos) {}

	uint8_t u8() { need(1); return static_cast<uint8_t>(s_[pos_++]); }
	uint16_t u16() { uint16_t v = 0; for (int i = 0; i < 2; i++) v |= static_cast<uint16_t>(u8()) << (8 * i); return v; }
	uint64_t u64() { uint64_t v = 0; for (int i = 0; i < 8; i++) v |= static_cast<uint64_t>(u8()) << (8 * i); return v; }
	std::string raw(size_t n) { need(n); std::string r = s_.substr(pos_, n); pos_ += n; return r; }
	std::string str16() { return raw(u16()); }
	size_t pos() const { return pos_; }
	size_t left() const { return s_.size() - pos_; }

private:
	void need(size_t n) const {
		if (s_.size() - pos_ < n)
			throw Error("file is truncated or damaged");
	}
	const std::string& s_;
	size_t pos_;
};

} // namespace cryptone
