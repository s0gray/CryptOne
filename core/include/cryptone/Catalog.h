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

// Catalog of the vault: the tree of folders and files, file versions, the blobs
// of each version and the backends that hold a copy of each blob.
//
// It is an SQLite database kept in memory. On disk and in backends it exists
// only as an encrypted snapshot (see Vault), so file names never leave the
// process in plain text.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace cryptone {

struct Node {
	int64_t id = 0;
	int64_t parent = 0; // 0 for the root
	std::string name;   // empty for the root
	bool isDir = false;
	std::optional<int> replicas; // empty = inherited from the parent
	int64_t modified = 0;        // unix seconds
	uint64_t size = 0;           // latest version, files only
};

struct BlobRef {
	std::string id; // 16 bytes
	uint64_t plainSize = 0;
	uint64_t cipherSize = 0;
	std::vector<std::string> locations; // backend ids; filled only in the result of remove/pruneVersions
};

struct FileVersion {
	int64_t id = 0;
	uint64_t size = 0;
	std::string hash; // BLAKE2b-256 of the plaintext
	int64_t created = 0;
	std::vector<BlobRef> blobs; // in file order
};

class Catalog {
public:
	static constexpr int64_t ROOT = 1;
	static constexpr int DEFAULT_REPLICAS = 2;
	static constexpr int MAX_REPLICAS = 16;

	static Catalog create(int rootReplicas = DEFAULT_REPLICAS);
	static Catalog load(const std::string& sqliteImage); // from serialize()
	std::string serialize() const;

	Catalog(Catalog&&) noexcept;
	Catalog& operator=(Catalog&&) noexcept;
	~Catalog();

	// generation counter, raised on each save; the newest snapshot wins
	uint64_t generation() const;
	void setGeneration(uint64_t g);

	// --- tree ---
	// paths are "/a/b/c"; "/" or "" is the root
	static std::vector<std::string> splitPath(const std::string& path); // validates names
	std::optional<Node> lookup(const std::string& path) const;
	Node get(int64_t id) const;
	std::string pathOf(int64_t id) const;
	std::vector<Node> children(int64_t dir) const;
	std::optional<Node> child(int64_t dir, const std::string& name) const;
	int64_t makeDir(int64_t parent, const std::string& name);
	int64_t makeDirs(const std::string& path); // like mkdir -p; fails if a file is in the way
	int64_t makeFile(int64_t parent, const std::string& name);

	void setReplicas(int64_t id, std::optional<int> replicas);
	int effectiveReplicas(int64_t id) const;

	// Removes a node and everything under it; returns the blobs that are no longer used.
	std::vector<BlobRef> remove(int64_t id);

	// --- versions ---
	int64_t addVersion(int64_t file, uint64_t size, const std::string& hash, const std::vector<BlobRef>& blobs);
	std::optional<FileVersion> latestVersion(int64_t file) const;
	std::vector<FileVersion> versions(int64_t file) const;
	// Removes every version but the newest; returns their blobs.
	std::vector<BlobRef> pruneVersions(int64_t file);

	// --- blob locations (backend ids) ---
	void addLocation(const std::string& blobId, const std::string& backendId);
	void removeLocation(const std::string& blobId, const std::string& backendId);
	std::vector<std::string> locations(const std::string& blobId) const;

	// counts for status output
	uint64_t countFiles() const;
	uint64_t countBlobs() const;

	// RAII transaction: rolls back unless commit() is called
	class Transaction {
	public:
		explicit Transaction(Catalog& c);
		~Transaction();
		void commit();
		Transaction(const Transaction&) = delete;
		Transaction& operator=(const Transaction&) = delete;
	private:
		Catalog& c_;
		bool done_ = false;
	};

private:
	explicit Catalog(sqlite3* db);
	void exec(const char* sql) const;
	std::vector<BlobRef> blobsOfVersion(int64_t version) const;
	void deleteVersion(int64_t version, std::vector<BlobRef>& freed);
	void removeRec(int64_t id, std::vector<BlobRef>& freed);

	sqlite3* db_ = nullptr;
};

} // namespace cryptone
