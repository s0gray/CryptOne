/*
 * This file is part of the CryptOne distribution (https://github.com/s0gray/CryptOne).
 * Copyright (c) 2022 Sergey Salata.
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

#include "KeyFile.h"

#include <sodium.h>
#include <cstring>

namespace {
	const char MAGIC[4] = { 'C', '1', 'K', 'F' };
	const byte VERSION_2 = 2;
	const byte ALG_ARGON2ID = 1;
	const size_t SALT_SIZE = crypto_pwhash_SALTBYTES;          // 16
	const size_t NONCE_SIZE = crypto_secretbox_NONCEBYTES;     // 24
	const size_t HEADER_SIZE = 4 + 1 + 1 + 8 + 8;
	const size_t V2_SIZE = HEADER_SIZE + SALT_SIZE + NONCE_SIZE + KeyFile::SECRET_SIZE + crypto_secretbox_MACBYTES;
	const size_t V1_SIZE = 64;

	// limits accepted when reading a file, so a crafted file cannot ask for absurd resources
	const unsigned long long MAX_OPSLIMIT = 64;
	const unsigned long long MAX_MEMLIMIT = 4ULL * 1024 * 1024 * 1024;

	void putU64(std::string& out, unsigned long long v) {
		for (int i = 0; i < 8; i++)
			out.push_back((char)((v >> (8 * i)) & 0xff));
	}

	unsigned long long getU64(const byte* p) {
		unsigned long long v = 0;
		for (int i = 7; i >= 0; i--)
			v = (v << 8) | p[i];
		return v;
	}

	RetCode deriveKey(const std::string& password, const byte* salt, unsigned long long ops, size_t mem, byte* out) {
		if (crypto_pwhash(out, crypto_secretbox_KEYBYTES, password.data(), password.size(), salt,
			ops, mem, crypto_pwhash_ALG_ARGON2ID13) != 0) {
			return eFatal; // out of memory
		}
		return eOk;
	}

	RetCode unwrapLegacy(const std::string& fileData, const std::string& password, std::string& secret) {
		const std::string material = fileData.substr(0, 32) + password;
		byte hash[crypto_hash_sha256_BYTES];
		crypto_hash_sha256(hash, (const byte*)material.data(), material.size());
		secret.resize(KeyFile::SECRET_SIZE);
		for (size_t i = 0; i < KeyFile::SECRET_SIZE; i++)
			secret[i] = (char)((byte)fileData[32 + i] ^ hash[i]);
		sodium_memzero(hash, sizeof(hash));
		return eOk;
	}
}

RetCode KeyFile::wrap(const std::string& secret, const std::string& password, std::string& fileData,
	unsigned long long opsLimit, size_t memLimit) {
	if (secret.size() != SECRET_SIZE)
		return eBadLen;
	if (sodium_init() < 0)
		return eFatal;
	if (opsLimit == 0) opsLimit = crypto_pwhash_OPSLIMIT_MODERATE;
	if (memLimit == 0) memLimit = crypto_pwhash_MEMLIMIT_MODERATE;

	byte salt[SALT_SIZE];
	byte nonce[NONCE_SIZE];
	randombytes_buf(salt, sizeof(salt));
	randombytes_buf(nonce, sizeof(nonce));

	byte kek[crypto_secretbox_KEYBYTES];
	RetCode ret = deriveKey(password, salt, opsLimit, memLimit, kek);
	if (ret != eOk)
		return ret;

	byte boxed[SECRET_SIZE + crypto_secretbox_MACBYTES];
	crypto_secretbox_easy(boxed, (const byte*)secret.data(), SECRET_SIZE, nonce, kek);
	sodium_memzero(kek, sizeof(kek));

	fileData.assign(MAGIC, sizeof(MAGIC));
	fileData.push_back((char)VERSION_2);
	fileData.push_back((char)ALG_ARGON2ID);
	putU64(fileData, opsLimit);
	putU64(fileData, memLimit);
	fileData.append((const char*)salt, sizeof(salt));
	fileData.append((const char*)nonce, sizeof(nonce));
	fileData.append((const char*)boxed, sizeof(boxed));
	return eOk;
}

RetCode KeyFile::unwrap(const std::string& fileData, const std::string& password, std::string& secret, bool& isLegacy) {
	if (sodium_init() < 0)
		return eFatal;

	isLegacy = false;
	if (fileData.size() == V1_SIZE && fileData.compare(0, 4, MAGIC, 4) != 0) {
		isLegacy = true;
		return unwrapLegacy(fileData, password, secret);
	}

	if (fileData.size() != V2_SIZE || fileData.compare(0, 4, MAGIC, 4) != 0)
		return eBadFile;

	const byte* p = (const byte*)fileData.data();
	if (p[4] != VERSION_2 || p[5] != ALG_ARGON2ID)
		return eBadFile;

	const unsigned long long ops = getU64(p + 6);
	const unsigned long long mem = getU64(p + 14);
	if (ops < crypto_pwhash_OPSLIMIT_MIN || ops > MAX_OPSLIMIT || mem < crypto_pwhash_MEMLIMIT_MIN || mem > MAX_MEMLIMIT)
		return eBadFile;

	const byte* salt = p + HEADER_SIZE;
	const byte* nonce = salt + SALT_SIZE;
	const byte* boxed = nonce + NONCE_SIZE;

	byte kek[crypto_secretbox_KEYBYTES];
	RetCode ret = deriveKey(password, salt, ops, (size_t)mem, kek);
	if (ret != eOk)
		return ret;

	byte plain[SECRET_SIZE];
	const int rc = crypto_secretbox_open_easy(plain, boxed, SECRET_SIZE + crypto_secretbox_MACBYTES, nonce, kek);
	sodium_memzero(kek, sizeof(kek));
	if (rc != 0)
		return eBadArg; // wrong password or damaged file

	secret.assign((const char*)plain, SECRET_SIZE);
	sodium_memzero(plain, sizeof(plain));
	return eOk;
}
