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

#include "cryptone/Crypto.h"
#include "cryptone/Error.h"

#include <sodium.h>

#include <cstring>
#include <istream>
#include <ostream>
#include <vector>

namespace cryptone {

// ---- SecretKey ----

static unsigned char* allocKey() {
	crypto::init();
	auto* p = static_cast<unsigned char*>(sodium_malloc(SecretKey::SIZE));
	if (!p)
		throw Error("out of secure memory");
	std::memset(p, 0, SecretKey::SIZE);
	return p;
}

SecretKey::SecretKey() : p_(allocKey()) {}

SecretKey::~SecretKey() {
	if (p_)
		sodium_free(p_);
}

SecretKey::SecretKey(const SecretKey& other) : p_(allocKey()) {
	std::memcpy(p_, other.p_, SIZE);
}

SecretKey& SecretKey::operator=(const SecretKey& other) {
	if (this != &other)
		std::memcpy(p_, other.p_, SIZE);
	return *this;
}

SecretKey::SecretKey(SecretKey&& other) noexcept : p_(other.p_) {
	other.p_ = nullptr;
}

SecretKey& SecretKey::operator=(SecretKey&& other) noexcept {
	if (this != &other) {
		if (p_)
			sodium_free(p_);
		p_ = other.p_;
		other.p_ = nullptr;
	}
	return *this;
}

SecretKey SecretKey::random() {
	SecretKey k;
	randombytes_buf(k.p_, SIZE);
	return k;
}

SecretKey SecretKey::fromBytes(const std::string& bytes) {
	if (bytes.size() != SIZE)
		throw Error("bad key length");
	SecretKey k;
	std::memcpy(k.p_, bytes.data(), SIZE);
	return k;
}

bool SecretKey::operator==(const SecretKey& other) const {
	return sodium_memcmp(p_, other.p_, SIZE) == 0;
}

namespace crypto {

void init() {
	static const int rc = sodium_init();
	if (rc < 0)
		throw Error("libsodium failed to initialize");
}

std::string randomBytes(size_t n) {
	init();
	std::string s(n, '\0');
	if (n)
		randombytes_buf(&s[0], n);
	return s;
}

std::string toHex(const std::string& bytes) {
	std::string hex(bytes.size() * 2 + 1, '\0');
	sodium_bin2hex(&hex[0], hex.size(), reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
	hex.pop_back();
	return hex;
}

std::string fromHex(const std::string& hex) {
	std::string bin(hex.size() / 2, '\0');
	size_t len = 0;
	const char* end = nullptr;
	if (hex.size() % 2 != 0 ||
		sodium_hex2bin(reinterpret_cast<unsigned char*>(&bin[0]), bin.size(), hex.c_str(), hex.size(), nullptr, &len, &end) != 0 ||
		len != bin.size() || end != hex.c_str() + hex.size())
		throw Error("bad hex string");
	return bin;
}

// ---- KDF ----

static const uint64_t MAX_OPS = 64;
static const uint64_t MAX_MEM = 4ULL * 1024 * 1024 * 1024;

KdfParams KdfParams::interactive() { return { crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE }; }
KdfParams KdfParams::moderate() { return { crypto_pwhash_OPSLIMIT_MODERATE, crypto_pwhash_MEMLIMIT_MODERATE }; }
KdfParams KdfParams::sensitive() { return { crypto_pwhash_OPSLIMIT_SENSITIVE, crypto_pwhash_MEMLIMIT_SENSITIVE }; }

KdfParams KdfParams::byName(const std::string& name) {
	if (name == "interactive") return interactive();
	if (name == "moderate") return moderate();
	if (name == "sensitive") return sensitive();
	throw Error("unknown KDF profile '" + name + "' (use interactive, moderate or sensitive)");
}

void KdfParams::validate() const {
	if (ops < crypto_pwhash_OPSLIMIT_MIN || ops > MAX_OPS || mem < crypto_pwhash_MEMLIMIT_MIN || mem > MAX_MEM)
		throw Error("unsupported Argon2id parameters in vault header");
}

SecretKey passwordKey(const std::string& password, const std::string& salt, const KdfParams& params) {
	init();
	params.validate();
	if (salt.size() != crypto_pwhash_SALTBYTES)
		throw Error("bad salt length");
	SecretKey key;
	if (crypto_pwhash(key.data(), SecretKey::SIZE, password.data(), password.size(),
		reinterpret_cast<const unsigned char*>(salt.data()), params.ops, static_cast<size_t>(params.mem),
		crypto_pwhash_ALG_ARGON2ID13) != 0)
		throw Error("not enough memory for Argon2id");
	return key;
}

SecretKey deriveSubkey(const SecretKey& master, uint64_t id, const char* ctx) {
	static_assert(SecretKey::SIZE == crypto_kdf_KEYBYTES, "key size");
	if (std::strlen(ctx) != crypto_kdf_CONTEXTBYTES)
		throw Error("KDF context must be 8 characters");
	SecretKey sub;
	crypto_kdf_derive_from_key(sub.data(), SecretKey::SIZE, id, ctx, master.data());
	return sub;
}

SecretKey keyedHash(const SecretKey& key, const std::string& msg) {
	SecretKey out;
	crypto_generichash(out.data(), SecretKey::SIZE, reinterpret_cast<const unsigned char*>(msg.data()), msg.size(),
		key.data(), SecretKey::SIZE);
	return out;
}

std::string mac(const SecretKey& key, const std::string& msg) {
	std::string out(32, '\0');
	crypto_generichash(reinterpret_cast<unsigned char*>(&out[0]), out.size(),
		reinterpret_cast<const unsigned char*>(msg.data()), msg.size(), key.data(), SecretKey::SIZE);
	return out;
}

// ---- AEAD ----

static const size_t NONCE = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
static const size_t TAG = crypto_aead_xchacha20poly1305_ietf_ABYTES;

std::string seal(const SecretKey& key, const std::string& plain, const std::string& ad) {
	std::string out = randomBytes(NONCE);
	out.resize(NONCE + plain.size() + TAG);
	unsigned long long clen = 0;
	crypto_aead_xchacha20poly1305_ietf_encrypt(
		reinterpret_cast<unsigned char*>(&out[NONCE]), &clen,
		reinterpret_cast<const unsigned char*>(plain.data()), plain.size(),
		reinterpret_cast<const unsigned char*>(ad.data()), ad.size(), nullptr,
		reinterpret_cast<const unsigned char*>(out.data()), key.data());
	return out;
}

std::string open(const SecretKey& key, const std::string& sealed, const std::string& ad) {
	if (sealed.size() < NONCE + TAG)
		throw AuthError("encrypted data is truncated");
	std::string plain(sealed.size() - NONCE - TAG, '\0');
	unsigned long long plen = 0;
	if (crypto_aead_xchacha20poly1305_ietf_decrypt(
		plain.empty() ? nullptr : reinterpret_cast<unsigned char*>(&plain[0]), &plen, nullptr,
		reinterpret_cast<const unsigned char*>(sealed.data() + NONCE), sealed.size() - NONCE,
		reinterpret_cast<const unsigned char*>(ad.data()), ad.size(),
		reinterpret_cast<const unsigned char*>(sealed.data()), key.data()) != 0)
		throw AuthError("decryption failed: wrong key or damaged data");
	return plain;
}

// ---- Hasher ----

static_assert(sizeof(crypto_generichash_state) <= 384, "generichash state size");

Hasher::Hasher() {
	init();
	crypto_generichash_init(reinterpret_cast<crypto_generichash_state*>(state_), nullptr, 0, 32);
}

void Hasher::update(const char* data, size_t len) {
	crypto_generichash_update(reinterpret_cast<crypto_generichash_state*>(state_),
		reinterpret_cast<const unsigned char*>(data), len);
}

std::string Hasher::final() {
	std::string out(32, '\0');
	crypto_generichash_final(reinterpret_cast<crypto_generichash_state*>(state_),
		reinterpret_cast<unsigned char*>(&out[0]), out.size());
	return out;
}

// ---- Blobs ----

static const char BLOB_MAGIC[4] = { 'C', '1', 'B', 'L' };
static const unsigned char BLOB_VERSION = 1;
static const size_t BLOB_PREFIX = 4 + 1 + BLOB_ID_SIZE;
static const size_t SS_HEADER = crypto_secretstream_xchacha20poly1305_HEADERBYTES;
static const size_t SS_ABYTES = crypto_secretstream_xchacha20poly1305_ABYTES;

static std::string blobPrefix(const std::string& blobId) {
	std::string p(BLOB_MAGIC, 4);
	p.push_back(static_cast<char>(BLOB_VERSION));
	p += blobId;
	return p;
}

// reads as many bytes as available, up to n
static size_t readUpTo(std::istream& in, char* buf, size_t n) {
	in.read(buf, static_cast<std::streamsize>(n));
	const size_t got = static_cast<size_t>(in.gcount());
	if (in.bad())
		throw Error("read error");
	return got;
}

uint64_t encryptBlob(const SecretKey& blobKey, const std::string& blobId, std::istream& in,
	uint64_t maxPlain, std::ostream& out, Hasher* hasher) {
	if (blobId.size() != BLOB_ID_SIZE)
		throw Error("bad blob id");
	const std::string prefix = blobPrefix(blobId);
	const SecretKey key = keyedHash(blobKey, blobId);

	crypto_secretstream_xchacha20poly1305_state st;
	unsigned char header[SS_HEADER];
	crypto_secretstream_xchacha20poly1305_init_push(&st, header, key.data());
	out.write(prefix.data(), prefix.size());
	out.write(reinterpret_cast<const char*>(header), sizeof(header));

	std::vector<char> cur(BLOB_CHUNK), next(BLOB_CHUNK);
	std::vector<unsigned char> enc(BLOB_CHUNK + SS_ABYTES);
	uint64_t total = 0;

	auto take = [&](std::vector<char>& buf) {
		const uint64_t left = maxPlain - total;
		const size_t want = static_cast<size_t>(left < BLOB_CHUNK ? left : BLOB_CHUNK);
		const size_t got = want ? readUpTo(in, buf.data(), want) : 0;
		total += got;
		return got;
	};

	size_t curLen = take(cur);
	bool first = true;
	for (;;) {
		const size_t nextLen = curLen == BLOB_CHUNK ? take(next) : 0;
		const bool last = nextLen == 0;
		if (hasher)
			hasher->update(cur.data(), curLen);
		unsigned long long clen = 0;
		crypto_secretstream_xchacha20poly1305_push(&st, enc.data(), &clen,
			reinterpret_cast<const unsigned char*>(cur.data()), curLen,
			first ? reinterpret_cast<const unsigned char*>(prefix.data()) : nullptr, first ? prefix.size() : 0,
			last ? crypto_secretstream_xchacha20poly1305_TAG_FINAL : crypto_secretstream_xchacha20poly1305_TAG_MESSAGE);
		out.write(reinterpret_cast<const char*>(enc.data()), static_cast<std::streamsize>(clen));
		first = false;
		if (last)
			break;
		cur.swap(next);
		curLen = nextLen;
	}
	sodium_memzero(cur.data(), cur.size());
	sodium_memzero(next.data(), next.size());
	if (!out)
		throw Error("write error");
	return total;
}

uint64_t decryptBlob(const SecretKey& blobKey, const std::string& blobId, std::istream& in,
	std::ostream& out, Hasher* hasher) {
	const std::string prefix = blobPrefix(blobId);
	std::string got(BLOB_PREFIX, '\0');
	if (readUpTo(in, &got[0], got.size()) != got.size() || got.compare(0, 4, BLOB_MAGIC, 4) != 0)
		throw AuthError("not a CryptOne blob");
	if (static_cast<unsigned char>(got[4]) != BLOB_VERSION)
		throw Error("unsupported blob version");
	if (got != prefix)
		throw AuthError("blob id does not match the catalog");

	unsigned char header[SS_HEADER];
	if (readUpTo(in, reinterpret_cast<char*>(header), sizeof(header)) != sizeof(header))
		throw AuthError("blob is truncated");
	const SecretKey key = keyedHash(blobKey, blobId);
	crypto_secretstream_xchacha20poly1305_state st;
	if (crypto_secretstream_xchacha20poly1305_init_pull(&st, header, key.data()) != 0)
		throw AuthError("bad blob header");

	std::vector<char> enc(BLOB_CHUNK + SS_ABYTES);
	std::vector<unsigned char> plain(BLOB_CHUNK);
	uint64_t total = 0;
	bool first = true;
	for (;;) {
		const size_t n = readUpTo(in, enc.data(), enc.size());
		if (n < SS_ABYTES)
			throw AuthError("blob is truncated");
		unsigned long long plen = 0;
		unsigned char tag = 0;
		if (crypto_secretstream_xchacha20poly1305_pull(&st, plain.data(), &plen, &tag,
			reinterpret_cast<const unsigned char*>(enc.data()), n,
			first ? reinterpret_cast<const unsigned char*>(prefix.data()) : nullptr, first ? prefix.size() : 0) != 0)
			throw AuthError("blob is damaged (MAC check failed)");
		first = false;
		if (hasher)
			hasher->update(reinterpret_cast<const char*>(plain.data()), static_cast<size_t>(plen));
		out.write(reinterpret_cast<const char*>(plain.data()), static_cast<std::streamsize>(plen));
		total += plen;
		if (tag == crypto_secretstream_xchacha20poly1305_TAG_FINAL) {
			char extra;
			if (readUpTo(in, &extra, 1) != 0)
				throw AuthError("unexpected data after the end of the blob");
			break;
		}
		if (n != enc.size())
			throw AuthError("blob is truncated");
	}
	sodium_memzero(plain.data(), plain.size());
	if (!out)
		throw Error("write error");
	return total;
}

} // namespace crypto
} // namespace cryptone
