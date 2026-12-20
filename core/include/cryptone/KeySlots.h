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

// Vault header: the vault id and the key slots that each hold the master key
// wrapped with one way of unlocking (LUKS style). Adding or removing a way to
// unlock rewrites one slot; the data is never re-encrypted.
//
// Format (all integers little-endian):
//   "C1VH" | version 1 | vault id (16) | slot count (1)
//   slot: type (1) | slot id (8) | label (u16 len + bytes)
//         | Argon2id ops (8) | mem (8) | salt (16)
//         | wrapped master key: XChaCha20-Poly1305 nonce (24) + key (32) + tag (16)
//   | MAC (32): BLAKE2b of everything above, keyed with a subkey of the master key
//
// The AD of each wrapped key is "C1VH" | vault id | type | slot id, so a slot
// cannot be moved to another vault or turned into another type. The MAC lets
// unlock detect a header whose slots were removed or replaced.

#include "cryptone/Crypto.h"

#include <string>
#include <vector>

namespace cryptone {

enum class SlotType : uint8_t {
	Password = 1,
	KeyFile = 2, // 32 random bytes in a file, normally on a USB stick
};

const char* slotTypeName(SlotType t);

struct KeySlot {
	SlotType type = SlotType::Password;
	std::string id;    // 8 random bytes
	std::string label;
	crypto::KdfParams kdf; // zero for key file slots
	std::string salt;  // 16 bytes
	std::string wrapped;
};

class VaultHeader {
public:
	static constexpr size_t VAULT_ID_SIZE = 16;

	// new vault with a fresh vault id and no slots
	static VaultHeader create();
	// parses without checking the MAC (the MAC needs the master key)
	static VaultHeader parse(const std::string& data);
	std::string serialize(const SecretKey& master) const;
	void verify(const SecretKey& master) const; // throws AuthError if the MAC is wrong

	const std::string& vaultId() const { return vaultId_; }
	std::string vaultIdHex() const { return crypto::toHex(vaultId_); }
	const std::vector<KeySlot>& slots() const { return slots_; }

	// Unlock: tries every slot of the matching type; throws AuthError if none opens.
	SecretKey unlockWithPassword(const std::string& password) const;
	SecretKey unlockWithKeyFile(const SecretKey& keyFileSecret) const;

	// return the new slot id (hex)
	std::string addPasswordSlot(const SecretKey& master, const std::string& password,
		const std::string& label, const crypto::KdfParams& kdf);
	std::string addKeyFileSlot(const SecretKey& master, const SecretKey& keyFileSecret, const std::string& label);
	// refuses to remove the last slot
	void removeSlot(const std::string& slotIdHex);

private:
	std::string slotAd(const KeySlot& s) const;
	std::string addSlot(KeySlot slot, const SecretKey& kek, const SecretKey& master);
	SecretKey keyFileKek(const SecretKey& keyFileSecret, const std::string& salt) const;

	std::string vaultId_;
	std::vector<KeySlot> slots_;
	std::string raw_; // bytes the MAC covers, kept from parse()
	std::string mac_;
};

// Key file on a USB stick: "C1VK" | version 1 | 32 random bytes.
// One key file can unlock several vaults.
namespace keyfile {
std::string generate();                       // new file contents
SecretKey secretOf(const std::string& data); // throws if not a key file
} // namespace keyfile

} // namespace cryptone
