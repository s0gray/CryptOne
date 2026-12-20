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

// Self-contained tests, no framework: run with ctest or directly.

#include "KeyFile.h"
#include "Process.h"
#include "SodiumGate.h"

#include <sodium.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond << std::endl; failures++; } } while (0)

// fast Argon2id parameters, so tests do not take seconds each
static const unsigned long long TEST_OPS = crypto_pwhash_OPSLIMIT_MIN;
static const size_t TEST_MEM = crypto_pwhash_MEMLIMIT_MIN;

static std::string randomSecret() {
	std::string s(KeyFile::SECRET_SIZE, '\0');
	randombytes_buf(&s[0], s.size());
	return s;
}

static void testKeyFileRoundTrip() {
	const std::string secret = randomSecret();
	std::string file;
	CHECK(KeyFile::wrap(secret, "correct horse", file, TEST_OPS, TEST_MEM) == eOk);
	CHECK(file.size() == 110);
	CHECK(file.compare(0, 4, "C1KF") == 0);

	std::string out;
	bool legacy = true;
	CHECK(KeyFile::unwrap(file, "correct horse", out, legacy) == eOk);
	CHECK(out == secret);
	CHECK(!legacy);
}

static void testKeyFileWrongPassword() {
	std::string file, out;
	bool legacy = false;
	CHECK(KeyFile::wrap(randomSecret(), "correct horse", file, TEST_OPS, TEST_MEM) == eOk);
	CHECK(KeyFile::unwrap(file, "wrong horse", out, legacy) == eBadArg);
	CHECK(out.empty());
}

static void testKeyFileTampered() {
	std::string file, out;
	bool legacy = false;
	CHECK(KeyFile::wrap(randomSecret(), "pw", file, TEST_OPS, TEST_MEM) == eOk);
	file[file.size() - 1] ^= 1;
	CHECK(KeyFile::unwrap(file, "pw", out, legacy) == eBadArg);

	// absurd memory limit in a crafted header is refused before any work is done
	std::string crafted;
	CHECK(KeyFile::wrap(randomSecret(), "pw", crafted, TEST_OPS, TEST_MEM) == eOk);
	crafted[6 + 8 + 7] = (char)0x7f;
	CHECK(KeyFile::unwrap(crafted, "pw", out, legacy) == eBadFile);

	CHECK(KeyFile::unwrap("short", "pw", out, legacy) == eBadFile);
}

// files written by CryptOne 1.0.x: salt(32) | key XOR SHA-256(salt + password)
static void testKeyFileLegacy() {
	const std::string secret = randomSecret();
	std::string salt(32, '\0');
	randombytes_buf(&salt[0], salt.size());
	const std::string material = salt + "old password";
	unsigned char hash[crypto_hash_sha256_BYTES];
	crypto_hash_sha256(hash, (const unsigned char*)material.data(), material.size());
	std::string file = salt;
	for (size_t i = 0; i < 32; i++)
		file.push_back((char)((unsigned char)secret[i] ^ hash[i]));

	std::string out;
	bool legacy = false;
	CHECK(KeyFile::unwrap(file, "old password", out, legacy) == eOk);
	CHECK(legacy);
	CHECK(out == secret);
}

static void testSymmetricRoundTrip() {
	SodiumGate gate;
	std::string key;
	CHECK(gate.generateSecretKey(key) == eOk);

	const std::string plain = "some data \0 with a zero byte";
	std::string encrypted, nonce, decrypted;
	CHECK(gate.encryptDataSymmetric(plain, encrypted, nonce, key) == eOk);
	CHECK(encrypted != plain);
	CHECK(gate.decryptDataSymmetric(decrypted, encrypted, nonce, key, plain.size()) == eOk);
	CHECK(decrypted == plain);

	std::string otherKey;
	CHECK(gate.generateSecretKey(otherKey) == eOk);
	CHECK(gate.decryptDataSymmetric(decrypted, encrypted, nonce, otherKey, plain.size()) != eOk);
}

// a folder name that a shell would interpret must reach tar untouched
static void testTarWithoutShell() {
	const fs::path work = fs::temp_directory_path() / "cryptone-test-tar";
	std::error_code ec;
	fs::remove_all(work, ec);
	fs::create_directories(work);
	const fs::path oldCwd = fs::current_path();
	fs::current_path(work);

	// characters a shell would act on; Windows does not allow < > | " in names
#ifdef WIN32
	const std::string folder = "my data & echo injected; x %PATH% ^ (y)";
#else
	const std::string folder = "my data; touch pwned & $(touch pwned) `touch pwned` > x";
#endif
	fs::create_directories(folder);
	{ std::ofstream(fs::path(folder) / "a.txt") << "hello"; }

	CHECK(Process::run({ "tar", "-czf", "out.tar.gz", "--", folder }) == 0);
	CHECK(!fs::exists("pwned"));
	fs::remove_all(folder);
	CHECK(Process::run({ "tar", "-xzf", "out.tar.gz" }) == 0);

	std::ifstream in(fs::path(folder) / "a.txt");
	std::string content;
	in >> content;
	CHECK(content == "hello");

	CHECK(Process::run({ "tar", "-xzf", "does-not-exist.tar.gz" }) != 0);
	CHECK(Process::run({ "cryptone-no-such-program" }) != 0);

	fs::current_path(oldCwd);
	fs::remove_all(work, ec);
}

int main() {
	if (sodium_init() < 0) {
		std::cerr << "sodium_init failed" << std::endl;
		return 1;
	}
	try {
		testKeyFileRoundTrip();
		testKeyFileWrongPassword();
		testKeyFileTampered();
		testKeyFileLegacy();
		testSymmetricRoundTrip();
		testTarWithoutShell();
	}
	catch (const std::exception& e) {
		std::cerr << "unexpected exception: " << e.what() << std::endl;
		return 1;
	}

	if (failures) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "all tests passed" << std::endl;
	return 0;
}
