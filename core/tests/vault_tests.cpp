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

// Tests of the vault core. Self-contained, no framework: run with ctest or directly.

#include "cryptone/Catalog.h"
#include "cryptone/Crypto.h"
#include "cryptone/Error.h"
#include "cryptone/KeySlots.h"
#include "cryptone/Vault.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using namespace cryptone;

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond << std::endl; failures++; } } while (0)

template <class E, class F>
static bool throws(F f) {
	try {
		f();
	}
	catch (const E&) {
		return true;
	}
	catch (const std::exception& e) {
		std::cerr << "  (threw another exception: " << e.what() << ")" << std::endl;
	}
	return false;
}

static const crypto::KdfParams FAST = { 1, 8192 }; // minimum Argon2id cost, tests only

static std::string readAll(const fs::path& p) {
	std::ifstream in(p, std::ios::binary);
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

static void writeAll(const fs::path& p, const std::string& data) {
	fs::create_directories(p.parent_path());
	std::ofstream out(p, std::ios::binary);
	out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

static fs::path freshDir(const std::string& name) {
	const fs::path d = fs::temp_directory_path() / ("cryptone-vault-test-" + name);
	std::error_code ec;
	fs::remove_all(d, ec);
	fs::create_directories(d);
	return d;
}

// ---- crypto ----

static void testBlobRoundTrip() {
	const SecretKey key = SecretKey::random();
	const std::string id = crypto::randomBytes(crypto::BLOB_ID_SIZE);
	for (size_t size : { size_t(0), size_t(1), crypto::BLOB_CHUNK - 1, crypto::BLOB_CHUNK, crypto::BLOB_CHUNK + 1,
		3 * crypto::BLOB_CHUNK + 17 }) {
		const std::string plain = crypto::randomBytes(size);
		std::istringstream in(plain);
		std::ostringstream enc;
		crypto::Hasher h1;
		CHECK(crypto::encryptBlob(key, id, in, 1 << 30, enc, &h1) == size);

		std::istringstream encIn(enc.str());
		std::ostringstream dec;
		crypto::Hasher h2;
		CHECK(crypto::decryptBlob(key, id, encIn, dec, &h2) == size);
		CHECK(dec.str() == plain);
		CHECK(h1.final() == h2.final());
		if (size >= 64) // a short plaintext can occur in random ciphertext by chance
			CHECK(enc.str().find(plain.substr(0, 64)) == std::string::npos);
	}
}

static void testBlobLimitAndTamper() {
	const SecretKey key = SecretKey::random();
	const std::string id = crypto::randomBytes(crypto::BLOB_ID_SIZE);
	const std::string plain = crypto::randomBytes(5 * crypto::BLOB_CHUNK);

	// maxPlain splits a stream into several blobs
	std::istringstream in(plain);
	std::ostringstream first;
	CHECK(crypto::encryptBlob(key, id, in, 2 * crypto::BLOB_CHUNK, first, nullptr) == 2 * crypto::BLOB_CHUNK);
	std::ostringstream second;
	CHECK(crypto::encryptBlob(key, id, in, 1 << 30, second, nullptr) == 3 * crypto::BLOB_CHUNK);

	const std::string blob = first.str();
	auto decrypt = [&](const std::string& data, const std::string& blobId, const SecretKey& k) {
		std::istringstream i(data);
		std::ostringstream o;
		crypto::decryptBlob(k, blobId, i, o, nullptr);
	};
	decrypt(blob, id, key);

	std::string flipped = blob;
	flipped[blob.size() / 2] ^= 1;
	CHECK(throws<AuthError>([&] { decrypt(flipped, id, key); }));
	CHECK(throws<AuthError>([&] { decrypt(blob.substr(0, blob.size() - 1), id, key); }));
	// cut exactly at a chunk boundary: no FINAL tag
	CHECK(throws<AuthError>([&] { decrypt(blob.substr(0, 4 + 1 + 16 + 24 + crypto::BLOB_CHUNK + 17), id, key); }));
	CHECK(throws<AuthError>([&] { decrypt(blob + "x", id, key); }));
	CHECK(throws<AuthError>([&] { decrypt(blob, crypto::randomBytes(16), key); }));
	CHECK(throws<AuthError>([&] { decrypt(blob, id, SecretKey::random()); }));
}

// ---- key slots ----

static void testKeySlots() {
	const SecretKey master = SecretKey::random();
	VaultHeader h = VaultHeader::create();
	const std::string pwSlot = h.addPasswordSlot(master, "correct horse", "pw", FAST);
	const std::string kf = keyfile::generate();
	h.addKeyFileSlot(master, keyfile::secretOf(kf), "usb");

	const std::string data = h.serialize(master);
	VaultHeader p = VaultHeader::parse(data);
	CHECK(p.vaultId() == h.vaultId());
	CHECK(p.slots().size() == 2);
	CHECK(p.unlockWithPassword("correct horse") == master);
	CHECK(p.unlockWithKeyFile(keyfile::secretOf(kf)) == master);
	p.verify(master);
	CHECK(throws<AuthError>([&] { p.unlockWithPassword("wrong"); }));
	CHECK(throws<AuthError>([&] { p.unlockWithKeyFile(keyfile::secretOf(keyfile::generate())); }));
	CHECK(throws<Error>([&] { keyfile::secretOf("not a key file"); }));

	// a header with a slot removed by someone without the key fails the MAC
	VaultHeader edited = VaultHeader::parse(data);
	edited.removeSlot(pwSlot);
	const std::string forged = edited.serialize(SecretKey::random());
	VaultHeader f = VaultHeader::parse(forged);
	const SecretKey m = f.unlockWithKeyFile(keyfile::secretOf(kf));
	CHECK(throws<AuthError>([&] { f.verify(m); }));

	// the last slot cannot go
	VaultHeader one = VaultHeader::create();
	const std::string only = one.addPasswordSlot(master, "x", "", FAST);
	CHECK(throws<Error>([&] { one.removeSlot(only); }));

	// absurd Argon2id cost in a crafted header is refused before any work
	std::string crafted = data;
	const size_t memOffset = 4 + 1 + 16 + 1 + 1 + 8 + 2 + 2 + 8; // magic ver id count | type id label("pw") ops
	crafted[memOffset + 7] = 0x7f;
	CHECK(throws<Error>([&] { VaultHeader::parse(crafted).unlockWithPassword("correct horse"); }));
	CHECK(throws<Error>([&] { VaultHeader::parse(data.substr(0, 30)); }));
}

// ---- catalog ----

static void testCatalog() {
	Catalog c = Catalog::create(3);
	const int64_t docs = c.makeDirs("/docs/2026");
	CHECK(c.lookup("/docs/2026")->id == docs);
	CHECK(c.lookup("docs")->isDir);
	CHECK(!c.lookup("/nope"));
	CHECK(c.pathOf(docs) == "/docs/2026");
	CHECK(c.effectiveReplicas(docs) == 3);
	c.setReplicas(c.lookup("/docs")->id, 5);
	CHECK(c.effectiveReplicas(docs) == 5);
	c.setReplicas(c.lookup("/docs")->id, std::nullopt);
	CHECK(c.effectiveReplicas(docs) == 3);
	CHECK(throws<Error>([&] { c.setReplicas(Catalog::ROOT, std::nullopt); }));
	CHECK(throws<Error>([&] { c.setReplicas(docs, 0); }));

	const int64_t f = c.makeFile(docs, "report.txt");
	CHECK(throws<Error>([&] { c.makeDir(docs, "report.txt"); }));
	CHECK(throws<Error>([&] { c.makeDirs("/docs/2026/report.txt/x"); }));
	CHECK(throws<Error>([&] { Catalog::splitPath("/a/../b"); }));
	CHECK(Catalog::splitPath("//a///b/").size() == 2);

	const std::string b1 = crypto::randomBytes(16), b2 = crypto::randomBytes(16), b3 = crypto::randomBytes(16);
	c.addVersion(f, 10, std::string(32, 'h'), { { b1, 10, 60, {} } });
	c.addLocation(b1, "aa");
	c.addVersion(f, 20, std::string(32, 'i'), { { b2, 15, 70, {} }, { b3, 5, 50, {} } });
	c.addLocation(b2, "aa");
	c.addLocation(b2, "bb");
	CHECK(c.get(f).size == 20);
	CHECK(c.latestVersion(f)->blobs.size() == 2);
	CHECK(c.latestVersion(f)->blobs[0].id == b2);
	CHECK(c.locations(b2).size() == 2);

	auto old = c.pruneVersions(f);
	CHECK(old.size() == 1 && old[0].id == b1 && old[0].locations == std::vector<std::string>{ "aa" });
	CHECK(c.versions(f).size() == 1);

	// snapshot round trip
	c.setGeneration(7);
	Catalog d = Catalog::load(c.serialize());
	CHECK(d.generation() == 7);
	CHECK(d.lookup("/docs/2026/report.txt")->size == 20);
	CHECK(d.countFiles() == 1);

	auto freed = d.remove(d.lookup("/docs")->id);
	CHECK(freed.size() == 2);
	CHECK(!d.lookup("/docs"));
	CHECK(d.countBlobs() == 0);

	{
		Catalog::Transaction tx(d);
		d.makeDirs("/rolled/back");
	}
	CHECK(!d.lookup("/rolled"));
	CHECK(throws<Error>([&] { Catalog::load("garbage"); }));
}

// ---- vault, end to end ----

static void testVaultTwoMachines() {
	const fs::path root = freshDir("e2e");
	const fs::path cloudA = root / "icloud", cloudB = root / "gdrive", usb = root / "usb";
	fs::create_directories(cloudA);
	fs::create_directories(cloudB);
	const fs::path src = root / "src";
	const std::string big = crypto::randomBytes(static_cast<size_t>(Vault::BLOB_MAX) + 12345); // two blobs
	writeAll(src / "photos" / "big.bin", big);
	writeAll(src / "notes.txt", "secret notes");
	writeAll(src / fs::u8path(u8"тексты") / fs::u8path(u8"файл.txt"), "unicode");
	writeAll(src / "empty.txt", "");

	Vault::InitOptions opt;
	opt.password = "pw1";
	opt.kdf = FAST;
	opt.replicas = 2;
	opt.keyFile = usb / "cryptone.key";
	{
		Vault v = Vault::create(root / "machine1", opt);
		CHECK(fs::exists(usb / "cryptone.key"));
		CHECK(v.header().slots().size() == 2);
		CHECK(throws<Error>([&] { v.add(src, ""); })); // no backends yet
		v.addBackend("icloud", cloudA);
		v.addBackend("gdrive", cloudB);
		auto r = v.add(src, "/data");
		CHECK(r.files == 4);
		CHECK(r.underReplicated == 0);
		CHECK(v.catalog().lookup(u8"/data/тексты/файл.txt"));
		CHECK(v.catalog().lookup("/data/photos/big.bin")->size == big.size());
		CHECK(v.catalog().latestVersion(v.catalog().lookup("/data/photos/big.bin")->id)->blobs.size() == 2);
	}
	const fs::path vaultA = cloudA / "CryptOne";
	CHECK(fs::is_directory(vaultA));

	// nothing in the backends is plain text: no names, no contents
	for (const auto& e : fs::recursive_directory_iterator(root / "icloud")) {
		const std::string name = e.path().filename().u8string();
		CHECK(name.find("notes") == std::string::npos && name.find("big") == std::string::npos);
		if (e.is_regular_file()) {
			const std::string d = readAll(e.path());
			CHECK(d.find("secret notes") == std::string::npos);
			CHECK(d.find("notes.txt") == std::string::npos);
		}
	}

	// another machine, password only, from one backend
	{
		CHECK(throws<AuthError>([&] { Vault::openFrom(root / "machine2", cloudA, "icloud", { std::string("bad"), {} }); }));
		CHECK(!Vault::exists(root / "machine2"));
		Vault v = Vault::openFrom(root / "machine2", cloudA, "icloud", { std::string("pw1"), {} });
		fs::create_directories(root / "out");
		CHECK(v.get("/data", root / "out", false) == 4);
		CHECK(readAll(root / "out" / "data" / "photos" / "big.bin") == big);
		CHECK(readAll(root / "out" / "data" / "notes.txt") == "secret notes");
		CHECK(readAll(root / "out" / "data" / fs::u8path(u8"тексты") / fs::u8path(u8"файл.txt")) == "unicode");
		CHECK(fs::file_size(root / "out" / "data" / "empty.txt") == 0);
		CHECK(throws<Error>([&] { v.get("/data/notes.txt", root / "out" / "data" / "notes.txt", false); }));
	}

	// a damaged copy on one backend is skipped when another holds a good one
	{
		Vault v = Vault::open(root / "machine1", { std::nullopt, usb / "cryptone.key" });
		const auto blob = v.catalog().latestVersion(v.catalog().lookup("/data/notes.txt")->id)->blobs[0];
		const std::string hex = crypto::toHex(blob.id);
		const fs::path copyA = v.backends()[0].root / "blobs" / hex.substr(0, 2) / (hex + ".c1b");
		std::string d = readAll(copyA);
		d[d.size() - 3] ^= 1;
		writeAll(copyA, d);
		v.get("/data/notes.txt", root / "out2.txt", false);
		CHECK(readAll(root / "out2.txt") == "secret notes");

		// replacing a file keeps one version and deletes the old blobs
		writeAll(src / "notes.txt", "new notes");
		v.add(src / "notes.txt", "/data/notes.txt");
		CHECK(!fs::exists(copyA));
		CHECK(v.catalog().versions(v.catalog().lookup("/data/notes.txt")->id).size() == 1);

		// a newer catalog from machine1 reaches machine2 through the backend
		v.mkdir("/from-machine1");
	}
	{
		Vault v = Vault::open(root / "machine2", { std::string("pw1"), {} });
		CHECK(v.catalog().lookup("/from-machine1"));
		auto w = v.takeWarnings();
		CHECK(!w.empty());
		v.get("/data/notes.txt", root / "out3.txt", false);
		CHECK(readAll(root / "out3.txt") == "new notes");
	}

	// remove deletes blobs from every backend
	{
		Vault v = Vault::open(root / "machine1", { std::string("pw1"), {} });
		v.remove("/data", true);
		CHECK(!v.catalog().lookup("/data"));
		size_t blobs = 0;
		for (const fs::path& c : { cloudA, cloudB })
			for (const auto& e : fs::recursive_directory_iterator(c))
				if (e.path().extension() == ".c1b")
					blobs++;
		CHECK(blobs == 0);
		CHECK(throws<Error>([&] { v.remove("/", true); }));
	}
}

static void testVaultSlotsAndReplicas() {
	const fs::path root = freshDir("slots");
	fs::create_directories(root / "disk");
	Vault::InitOptions opt;
	opt.password = "first";
	opt.kdf = FAST;
	opt.replicas = 3;
	{
		Vault v = Vault::create(root / "v", opt);
		v.addBackend("disk", root / "disk");
		CHECK(throws<Error>([&] { v.addBackend("disk", root / "disk"); }));
		CHECK(throws<Error>([&] { v.addBackend("again", root / "disk"); }));
		writeAll(root / "a.txt", "a");
		auto r = v.add(root / "a.txt", "");
		CHECK(r.underReplicated == 1); // 3 wanted, 1 backend
		CHECK(!v.takeWarnings().empty());

		const std::string id = v.addPasswordSlot("second", "backup", FAST);
		v.removeSlot(crypto::toHex(v.header().slots()[0].id)); // drop "first"
		CHECK(v.header().slots().size() == 1);
		CHECK(throws<Error>([&] { v.removeSlot(id); }));
		v.setReplicas("/a.txt", 1);
		CHECK(v.catalog().effectiveReplicas(v.catalog().lookup("/a.txt")->id) == 1);
	}
	CHECK(throws<AuthError>([&] { Vault::open(root / "v", { std::string("first"), {} }); }));
	Vault v = Vault::open(root / "v", { std::string("second"), {} });
	CHECK(v.catalog().lookup("/a.txt"));

	// a backend that is not mounted: reads fail cleanly, writes warn
	fs::rename(root / "disk", root / "disk-unplugged");
	CHECK(throws<Error>([&] { v.get("/a.txt", root / "a-out.txt", false); }));
	CHECK(throws<Error>([&] { v.add(root / "a.txt", "/b.txt"); }));
	v.mkdir("/offline-change");
	CHECK(!v.takeWarnings().empty());
	fs::rename(root / "disk-unplugged", root / "disk");
	v.get("/a.txt", root / "a-out.txt", false);
	CHECK(readAll(root / "a-out.txt") == "a");

	CHECK(v.removeBackend("disk") == 1);
	CHECK(throws<NotFound>([&] { v.removeBackend("disk"); }));
}

int main() {
	try {
		crypto::init();
		testBlobRoundTrip();
		testBlobLimitAndTamper();
		testKeySlots();
		testCatalog();
		testVaultTwoMachines();
		testVaultSlotsAndReplicas();
	}
	catch (const std::exception& e) {
		std::cerr << "unexpected exception: " << e.what() << std::endl;
		return 1;
	}
	if (failures) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "all vault tests passed" << std::endl;
	return 0;
}
