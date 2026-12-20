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

// Thin layer over libsodium used by the vault core.
// Byte strings are std::string; keys live in guarded memory (SecretKey).

#include <cstdint>
#include <iosfwd>
#include <string>

namespace cryptone {

// 32-byte key in memory allocated by sodium_malloc: locked, guarded, wiped on free.
class SecretKey {
public:
	static constexpr size_t SIZE = 32;

	SecretKey();
	~SecretKey();
	SecretKey(const SecretKey& other);
	SecretKey& operator=(const SecretKey& other);
	SecretKey(SecretKey&& other) noexcept;
	SecretKey& operator=(SecretKey&& other) noexcept;

	static SecretKey random();
	static SecretKey fromBytes(const std::string& bytes); // must be SIZE bytes

	unsigned char* data() { return p_; }
	const unsigned char* data() const { return p_; }
	bool operator==(const SecretKey& other) const;

private:
	unsigned char* p_;
};

namespace crypto {

// sodium_init once; throws if libsodium cannot start
void init();

std::string randomBytes(size_t n);
std::string toHex(const std::string& bytes);
std::string fromHex(const std::string& hex); // throws on bad input

// Argon2id cost; stored next to each password slot so it can be raised later
struct KdfParams {
	uint64_t ops = 0;
	uint64_t mem = 0;

	static KdfParams interactive(); // ~64 MiB, for tests and slow machines
	static KdfParams moderate();    // ~256 MiB, default
	static KdfParams sensitive();   // ~1 GiB
	static KdfParams byName(const std::string& name); // interactive|moderate|sensitive

	// refuses values outside what libsodium accepts or above 4 GiB / 64 ops,
	// so a crafted header cannot make unlock hang or exhaust memory
	void validate() const;
};

SecretKey passwordKey(const std::string& password, const std::string& salt, const KdfParams& params);

// subkey of a master key, as crypto_kdf_derive_from_key; ctx is exactly 8 chars
SecretKey deriveSubkey(const SecretKey& master, uint64_t id, const char* ctx);

// 32-byte BLAKE2b of msg keyed with key
SecretKey keyedHash(const SecretKey& key, const std::string& msg);
std::string mac(const SecretKey& key, const std::string& msg); // same, as plain bytes

// XChaCha20-Poly1305: result is nonce(24) || ciphertext || tag(16)
std::string seal(const SecretKey& key, const std::string& plain, const std::string& ad);
std::string open(const SecretKey& key, const std::string& sealed, const std::string& ad); // throws AuthError

// Incremental BLAKE2b-256 of file contents
class Hasher {
public:
	Hasher();
	void update(const char* data, size_t len);
	std::string final(); // 32 bytes
private:
	alignas(64) unsigned char state_[384];
};

// Blob format, one blob holds up to a few MiB of one file:
//   "C1BL" | version 1 | blob id (16) | secretstream header (24)
//   | chunks: secretstream(64 KiB plaintext) ... last chunk tagged FINAL
// The key of each blob is derived from the vault's blob key and the blob id.
constexpr size_t BLOB_ID_SIZE = 16;
constexpr size_t BLOB_CHUNK = 64 * 1024;

// Reads up to maxPlain bytes from in, writes the blob to out, feeds the plaintext
// to hasher if given. Returns the number of plaintext bytes consumed.
uint64_t encryptBlob(const SecretKey& blobKey, const std::string& blobId, std::istream& in,
	uint64_t maxPlain, std::ostream& out, Hasher* hasher);

// Decrypts a whole blob; throws AuthError on a bad MAC, a wrong id or truncation.
// Returns the number of plaintext bytes written.
uint64_t decryptBlob(const SecretKey& blobKey, const std::string& blobId, std::istream& in,
	std::ostream& out, Hasher* hasher);

} // namespace crypto
} // namespace cryptone
