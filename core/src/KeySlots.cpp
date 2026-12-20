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

#include "cryptone/KeySlots.h"
#include "cryptone/Error.h"

#include "Bytes.h"

#include <algorithm>

namespace cryptone {

static const char HEADER_MAGIC[] = "C1VH";
static const uint8_t HEADER_VERSION = 1;
static const size_t SLOT_ID_SIZE = 8;
static const size_t SALT_SIZE = 16;
static const size_t WRAPPED_SIZE = 24 + SecretKey::SIZE + 16;
static const size_t MAC_SIZE = 32;
static const size_t MAX_SLOTS = 32;

static const char KEYFILE_MAGIC[] = "C1VK";
static const uint8_t KEYFILE_VERSION = 1;

const char* slotTypeName(SlotType t) {
	switch (t) {
	case SlotType::Password: return "password";
	case SlotType::KeyFile: return "keyfile";
	}
	return "unknown";
}

static SecretKey headerMacKey(const SecretKey& master) {
	return crypto::deriveSubkey(master, 1, "C1header");
}

VaultHeader VaultHeader::create() {
	VaultHeader h;
	h.vaultId_ = crypto::randomBytes(VAULT_ID_SIZE);
	return h;
}

VaultHeader VaultHeader::parse(const std::string& data) {
	ByteReader r(data);
	if (r.raw(4) != std::string(HEADER_MAGIC, 4))
		throw Error("not a CryptOne vault header");
	if (r.u8() != HEADER_VERSION)
		throw Error("unsupported vault header version");
	VaultHeader h;
	h.vaultId_ = r.raw(VAULT_ID_SIZE);
	const size_t count = r.u8();
	if (count > MAX_SLOTS)
		throw Error("vault header is damaged");
	for (size_t i = 0; i < count; i++) {
		KeySlot s;
		const uint8_t type = r.u8();
		if (type != static_cast<uint8_t>(SlotType::Password) && type != static_cast<uint8_t>(SlotType::KeyFile))
			throw Error("vault header has a slot of unknown type");
		s.type = static_cast<SlotType>(type);
		s.id = r.raw(SLOT_ID_SIZE);
		s.label = r.str16();
		s.kdf.ops = r.u64();
		s.kdf.mem = r.u64();
		s.salt = r.raw(SALT_SIZE);
		s.wrapped = r.raw(WRAPPED_SIZE);
		h.slots_.push_back(std::move(s));
	}
	h.raw_ = data.substr(0, r.pos());
	h.mac_ = r.raw(MAC_SIZE);
	if (r.left() != 0)
		throw Error("vault header is damaged");
	return h;
}

std::string VaultHeader::serialize(const SecretKey& master) const {
	ByteWriter w;
	w.raw(std::string(HEADER_MAGIC, 4));
	w.u8(HEADER_VERSION);
	w.raw(vaultId_);
	w.u8(static_cast<uint8_t>(slots_.size()));
	for (const KeySlot& s : slots_) {
		w.u8(static_cast<uint8_t>(s.type));
		w.raw(s.id);
		w.str16(s.label);
		w.u64(s.kdf.ops);
		w.u64(s.kdf.mem);
		w.raw(s.salt);
		w.raw(s.wrapped);
	}
	return w.data() + crypto::mac(headerMacKey(master), w.data());
}

void VaultHeader::verify(const SecretKey& master) const {
	const std::string expected = crypto::mac(headerMacKey(master), raw_);
	if (expected.size() != mac_.size() || !std::equal(expected.begin(), expected.end(), mac_.begin()))
		throw AuthError("vault header was modified (MAC check failed)");
}

std::string VaultHeader::slotAd(const KeySlot& s) const {
	std::string ad(HEADER_MAGIC, 4);
	ad += vaultId_;
	ad.push_back(static_cast<char>(s.type));
	ad += s.id;
	return ad;
}

SecretKey VaultHeader::keyFileKek(const SecretKey& keyFileSecret, const std::string& salt) const {
	return crypto::keyedHash(keyFileSecret, std::string("CryptOne key file slot v1") + salt);
}

SecretKey VaultHeader::unlockWithPassword(const std::string& password) const {
	for (const KeySlot& s : slots_) {
		if (s.type != SlotType::Password)
			continue;
		try {
			const SecretKey kek = crypto::passwordKey(password, s.salt, s.kdf);
			return SecretKey::fromBytes(crypto::open(kek, s.wrapped, slotAd(s)));
		}
		catch (const AuthError&) {
		}
	}
	throw AuthError("wrong password");
}

SecretKey VaultHeader::unlockWithKeyFile(const SecretKey& keyFileSecret) const {
	for (const KeySlot& s : slots_) {
		if (s.type != SlotType::KeyFile)
			continue;
		try {
			return SecretKey::fromBytes(crypto::open(keyFileKek(keyFileSecret, s.salt), s.wrapped, slotAd(s)));
		}
		catch (const AuthError&) {
		}
	}
	throw AuthError("this key file does not unlock the vault");
}

std::string VaultHeader::addSlot(KeySlot slot, const SecretKey& kek, const SecretKey& master) {
	if (slots_.size() >= MAX_SLOTS)
		throw Error("too many key slots");
	if (slot.label.size() > 200)
		throw Error("slot label is too long");
	slot.id = crypto::randomBytes(SLOT_ID_SIZE);
	slot.wrapped = crypto::seal(kek, std::string(reinterpret_cast<const char*>(master.data()), SecretKey::SIZE), slotAd(slot));
	slots_.push_back(slot);
	return crypto::toHex(slot.id);
}

std::string VaultHeader::addPasswordSlot(const SecretKey& master, const std::string& password,
	const std::string& label, const crypto::KdfParams& kdf) {
	if (password.empty())
		throw Error("password must not be empty");
	kdf.validate();
	KeySlot s;
	s.type = SlotType::Password;
	s.label = label;
	s.kdf = kdf;
	s.salt = crypto::randomBytes(SALT_SIZE);
	return addSlot(s, crypto::passwordKey(password, s.salt, kdf), master);
}

std::string VaultHeader::addKeyFileSlot(const SecretKey& master, const SecretKey& keyFileSecret, const std::string& label) {
	KeySlot s;
	s.type = SlotType::KeyFile;
	s.label = label;
	s.salt = crypto::randomBytes(SALT_SIZE);
	return addSlot(s, keyFileKek(keyFileSecret, s.salt), master);
}

void VaultHeader::removeSlot(const std::string& slotIdHex) {
	auto it = std::find_if(slots_.begin(), slots_.end(),
		[&](const KeySlot& s) { return crypto::toHex(s.id) == slotIdHex; });
	if (it == slots_.end())
		throw NotFound("no key slot " + slotIdHex);
	if (slots_.size() == 1)
		throw Error("cannot remove the last key slot: the vault could never be opened again");
	slots_.erase(it);
}

namespace keyfile {

std::string generate() {
	std::string d(KEYFILE_MAGIC, 4);
	d.push_back(static_cast<char>(KEYFILE_VERSION));
	d += crypto::randomBytes(SecretKey::SIZE);
	return d;
}

SecretKey secretOf(const std::string& data) {
	if (data.size() != 5 + SecretKey::SIZE || data.compare(0, 4, KEYFILE_MAGIC, 4) != 0 ||
		static_cast<uint8_t>(data[4]) != KEYFILE_VERSION)
		throw Error("not a CryptOne key file");
	return SecretKey::fromBytes(data.substr(5));
}

} // namespace keyfile
} // namespace cryptone
