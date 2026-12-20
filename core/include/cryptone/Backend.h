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

// Storage backend: a place that keeps opaque encrypted objects under string keys.
// The core never hands a backend plain data or file names.
//
// Keys are relative paths of lowercase letters, digits, '.', '_', '-' and '/',
// e.g. "vault.c1h", "catalog.c1c", "blobs/3f/3f9a...c1b".

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace cryptone {

struct BackendHealth {
	bool available = false;
	uint64_t freeBytes = 0;
	uint64_t totalBytes = 0;
	std::string message; // why it is not available
};

class Backend {
public:
	virtual ~Backend() = default;

	virtual std::string type() const = 0;
	// where it stores data, for the user
	virtual std::string describe() const = 0;

	// stores the file under key, replacing an older object atomically
	virtual void put(const std::string& key, const std::filesystem::path& source) = 0;
	// fetches the object to dest; throws NotFound if it is missing
	virtual void get(const std::string& key, const std::filesystem::path& dest) = 0;
	// keys that start with prefix
	virtual std::vector<std::string> list(const std::string& prefix) = 0;
	// deleting a missing object is not an error
	virtual void remove(const std::string& key) = 0;
	virtual BackendHealth health() = 0;

	static void checkKey(const std::string& key); // throws on keys outside the allowed set
};

// A folder on a local or mounted disk: a USB stick, a network share, or the sync
// folder of iCloud Drive, Google Drive or OneDrive (their clients upload it).
class LocalFolderBackend : public Backend {
public:
	explicit LocalFolderBackend(std::filesystem::path root);

	std::string type() const override { return "local"; }
	std::string describe() const override;
	void put(const std::string& key, const std::filesystem::path& source) override;
	void get(const std::string& key, const std::filesystem::path& dest) override;
	std::vector<std::string> list(const std::string& prefix) override;
	void remove(const std::string& key) override;
	BackendHealth health() override;

	const std::filesystem::path& root() const { return root_; }

private:
	std::filesystem::path pathOf(const std::string& key) const;
	std::filesystem::path root_;
};

} // namespace cryptone
