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

#pragma once

#include "Typedefs.h"

/**
*   Password-protected key file.
*
*   Format v2 (current):
*     "C1KF" | version=2 (1 byte) | alg=1 Argon2id (1 byte)
*     | opslimit (8 bytes LE) | memlimit (8 bytes LE)
*     | salt (16 bytes) | nonce (24 bytes)
*     | secretbox(secret key) (32 + 16 bytes)
*   A wrong password is detected by the secretbox MAC.
*
*   Format v1 (legacy, read only): salt (32) | key XOR SHA-256(salt + password) (32)
*/
class KeyFile {
public:
	static const size_t SECRET_SIZE = 32U;

	// wraps the secret key with a password using Argon2id;
	// opsLimit/memLimit default to libsodium's "moderate" profile when 0
	static RetCode wrap(const std::string& secret, const std::string& password, std::string& fileData,
		unsigned long long opsLimit = 0, size_t memLimit = 0);

	// unwraps a v2 or legacy v1 key file; isLegacy is set for v1 files
	static RetCode unwrap(const std::string& fileData, const std::string& password, std::string& secret, bool& isLegacy);
};
