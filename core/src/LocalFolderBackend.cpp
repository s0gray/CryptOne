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

#include "cryptone/Backend.h"
#include "cryptone/Crypto.h"
#include "cryptone/Error.h"

#include <algorithm>

namespace fs = std::filesystem;

namespace cryptone {

void Backend::checkKey(const std::string& key) {
	bool ok = !key.empty() && key.size() <= 200 && key.front() != '/' && key.back() != '/';
	for (char c : key)
		ok = ok && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/');
	ok = ok && key.find("..") == std::string::npos && key.find("//") == std::string::npos;
	if (!ok)
		throw Error("bad backend key: " + key);
}

LocalFolderBackend::LocalFolderBackend(fs::path root) : root_(std::move(root)) {}

std::string LocalFolderBackend::describe() const {
	return root_.u8string();
}

fs::path LocalFolderBackend::pathOf(const std::string& key) const {
	checkKey(key);
	return root_ / fs::u8path(key);
}

void LocalFolderBackend::put(const std::string& key, const fs::path& source) {
	const fs::path dest = pathOf(key);
	fs::create_directories(dest.parent_path());
	// copy under a temporary name, then rename, so a reader never sees half an object
	const fs::path tmp = dest.parent_path() / (dest.filename().u8string() + ".tmp-" + crypto::toHex(crypto::randomBytes(4)));
	std::error_code ec;
	fs::copy_file(source, tmp, fs::copy_options::overwrite_existing, ec);
	if (!ec)
		fs::rename(tmp, dest, ec);
	if (ec) {
		std::error_code ignore;
		fs::remove(tmp, ignore);
		throw Error("cannot write " + dest.u8string() + ": " + ec.message());
	}
}

void LocalFolderBackend::get(const std::string& key, const fs::path& dest) {
	const fs::path src = pathOf(key);
	if (!fs::is_regular_file(src))
		throw NotFound("missing in backend " + describe() + ": " + key);
	std::error_code ec;
	fs::copy_file(src, dest, fs::copy_options::overwrite_existing, ec);
	if (ec)
		throw Error("cannot read " + src.u8string() + ": " + ec.message());
}

std::vector<std::string> LocalFolderBackend::list(const std::string& prefix) {
	std::vector<std::string> out;
	std::error_code ec;
	if (!fs::is_directory(root_, ec))
		return out;
	for (auto it = fs::recursive_directory_iterator(root_, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
		if (!it->is_regular_file(ec))
			continue;
		std::string key = it->path().lexically_relative(root_).generic_u8string();
		if (key.find(".tmp-") != std::string::npos)
			continue;
		if (key.compare(0, prefix.size(), prefix) == 0)
			out.push_back(key);
	}
	std::sort(out.begin(), out.end());
	return out;
}

void LocalFolderBackend::remove(const std::string& key) {
	const fs::path p = pathOf(key);
	std::error_code ec;
	fs::remove(p, ec);
	if (ec)
		throw Error("cannot delete " + p.u8string() + ": " + ec.message());
	// drop the blob fan-out folder once it is empty (fails harmlessly if it is not)
	if (key.find('/') != std::string::npos)
		fs::remove(p.parent_path(), ec);
}

BackendHealth LocalFolderBackend::health() {
	BackendHealth h;
	std::error_code ec;
	if (!fs::is_directory(root_, ec)) {
		h.message = "folder not found (disk not mounted or sync client not running?)";
		return h;
	}
	const fs::space_info si = fs::space(root_, ec);
	if (ec) {
		h.message = ec.message();
		return h;
	}
	h.available = true;
	h.freeBytes = si.available;
	h.totalBytes = si.capacity;
	return h;
}

} // namespace cryptone
