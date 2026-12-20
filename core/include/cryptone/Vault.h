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

// A vault: the header with key slots, the encrypted catalog and the backends.
//
// Local vault folder (default ~/.cryptone):
//   vault.c1h      header with key slots (see KeySlots.h)
//   catalog.c1c    encrypted catalog snapshot
//   backends.conf  backends of this machine: name, type, id, folder (paths differ per machine)
//   tmp/           encrypted blobs on their way to or from a backend
//
// Each backend keeps the vault under <folder>/CryptOne/<vault id>/:
//   backend.id     random id the catalog uses to record which blobs are here
//   vault.c1h, catalog.c1c   copies, so the vault opens from this backend alone
//   blobs/xx/<blob id>.c1b
//
// Catalog snapshot: "C1CT" | version 1 | vault id (16) | generation (8)
//   | XChaCha20-Poly1305(catalog key, SQLite image), with the prefix as AD.
//
// Keys: master key (random, 32 bytes) -> subkeys via crypto_kdf:
//   1 "C1header" header MAC, 2 "C1catalg" catalog, 3 "C1blobky" blob root key;
//   key of a blob = BLAKE2b(blob root key, blob id).

#include "cryptone/Backend.h"
#include "cryptone/Catalog.h"
#include "cryptone/Crypto.h"
#include "cryptone/KeySlots.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cryptone {

struct Credentials {
	std::optional<std::string> password;
	std::optional<std::filesystem::path> keyFile; // tried first when given
};

struct BackendEntry {
	std::string name;
	std::string type; // "local"
	std::string id;   // hex, also stored in the backend as backend.id
	std::filesystem::path root; // .../CryptOne/<vault id>
};

using Progress = std::function<void(const std::string&)>;

class Vault {
public:
	static constexpr uint64_t BLOB_MAX = 8ULL * 1024 * 1024; // plaintext bytes per blob

	struct InitOptions {
		std::string password;                        // may be empty if keyFile is set
		std::optional<std::filesystem::path> keyFile; // created if it does not exist
		crypto::KdfParams kdf = crypto::KdfParams::moderate();
		int replicas = Catalog::DEFAULT_REPLICAS;
	};

	// CRYPTONE_VAULT, or ~/.cryptone
	static std::filesystem::path defaultDir();
	static bool exists(const std::filesystem::path& dir);

	static Vault create(const std::filesystem::path& dir, const InitOptions& opt);
	// Unlocks the local vault. If a reachable backend holds a newer catalog
	// (written on another machine), that catalog is loaded.
	static Vault open(const std::filesystem::path& dir, const Credentials& cred);
	// Sets up the local vault on a new machine from a backend folder that already holds it.
	static Vault openFrom(const std::filesystem::path& dir, const std::filesystem::path& backendFolder,
		const std::string& backendName, const Credentials& cred);

	Vault(Vault&&) = default;
	Vault& operator=(Vault&&) = default;

	const VaultHeader& header() const { return header_; }
	Catalog& catalog() { return catalog_; }
	const std::filesystem::path& dir() const { return dir_; }

	// --- backends ---
	const std::vector<BackendEntry>& backends() const { return backends_; }
	const BackendEntry& addBackend(const std::string& name, const std::filesystem::path& folder);
	// forgets the backend on this machine; its data stays. Returns the number of
	// blobs that had a copy there.
	uint64_t removeBackend(const std::string& name);
	std::unique_ptr<Backend> connect(const BackendEntry& e) const;

	// --- files ---
	struct AddReport {
		uint64_t files = 0;
		uint64_t bytes = 0;
		uint64_t underReplicated = 0; // files with fewer copies than their replicas
	};
	// Adds a file or a folder (recursively). dest is a vault path; empty means
	// the root. Like cp: into dest if it is a folder, else as dest.
	AddReport add(const std::filesystem::path& source, const std::string& dest, const Progress& progress = nullptr);
	// Restores a file or folder. Like cp: into dest if it is an existing folder.
	// Refuses to overwrite existing files unless overwrite is set.
	uint64_t get(const std::string& vaultPath, const std::filesystem::path& dest, bool overwrite,
		const Progress& progress = nullptr);
	void remove(const std::string& vaultPath, bool recursive);
	void mkdir(const std::string& vaultPath);
	void setReplicas(const std::string& vaultPath, std::optional<int> replicas);

	// --- key slots ---
	std::string addPasswordSlot(const std::string& password, const std::string& label, const crypto::KdfParams& kdf);
	// uses the key file if it exists, otherwise creates it
	std::string addKeyFileSlot(const std::filesystem::path& keyFile, const std::string& label);
	void removeSlot(const std::string& slotIdHex);

	// Writes header and catalog locally and to every reachable backend, then
	// deletes blobs that are no longer used. Called by every change above.
	void save();

	// things the user should know about the last operation (backend offline, ...)
	std::vector<std::string> takeWarnings();

private:
	Vault(std::filesystem::path dir, VaultHeader header, SecretKey master);

	std::string encodeCatalog() const;
	Catalog decodeCatalog(const std::string& data, uint64_t* generation = nullptr) const;
	static uint64_t peekGeneration(const std::string& data);
	void loadBackends();
	void saveBackends() const;
	const BackendEntry* backendById(const std::string& id) const;
	static std::string blobKey(const std::string& blobId);

	void addFile(const std::filesystem::path& source, int64_t parent, const std::string& name,
		std::vector<std::pair<const BackendEntry*, std::unique_ptr<Backend>>>& targets, AddReport& report,
		const Progress& progress);
	void getFile(const Node& node, const std::filesystem::path& dest, bool overwrite, const Progress& progress);
	void pushTo(const BackendEntry& e, Backend& b);
	void warn(const std::string& w) { warnings_.push_back(w); }

	std::filesystem::path dir_;
	VaultHeader header_;
	SecretKey master_;
	SecretKey catalogKey_;
	SecretKey blobRootKey_;
	Catalog catalog_;
	std::vector<BackendEntry> backends_;
	std::vector<BlobRef> pendingDeletes_;
	std::vector<std::string> warnings_;
};

} // namespace cryptone
