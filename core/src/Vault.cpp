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

#include "cryptone/Vault.h"
#include "cryptone/Error.h"

#include "Bytes.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace cryptone {

namespace {

const char CATALOG_MAGIC[] = "C1CT";
const uint8_t CATALOG_VERSION = 1;
const size_t CATALOG_PREFIX = 4 + 1 + VaultHeader::VAULT_ID_SIZE + 8;

const char* HEADER_FILE = "vault.c1h";
const char* CATALOG_FILE = "catalog.c1c";
const char* BACKENDS_FILE = "backends.conf";
const char* BACKEND_ID_FILE = "backend.id";

std::string readFile(const fs::path& p) {
	std::ifstream in(p, std::ios::binary);
	if (!in)
		throw NotFound("cannot read " + p.u8string());
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

// write to a temporary name, then rename over the old file
void writeFileAtomic(const fs::path& p, const std::string& data) {
	const fs::path tmp = p.parent_path() / (p.filename().u8string() + ".tmp");
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		out.write(data.data(), static_cast<std::streamsize>(data.size()));
		out.flush();
		if (!out)
			throw Error("cannot write " + tmp.u8string());
	}
	std::error_code ec;
	fs::rename(tmp, p, ec);
	if (ec)
		throw Error("cannot write " + p.u8string() + ": " + ec.message());
}

void restrictPermissions(const fs::path& p) {
	std::error_code ec;
	fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
}

std::string tmpName() {
	return crypto::toHex(crypto::randomBytes(8));
}

// removes a temporary file when it goes out of scope
struct TempFile {
	fs::path path;
	~TempFile() {
		std::error_code ec;
		fs::remove(path, ec);
	}
};

std::string displayPath(const fs::path& p) {
	return p.u8string();
}

} // namespace

// ---- construction ----

Vault::Vault(fs::path dir, VaultHeader header, SecretKey master)
	: dir_(std::move(dir)), header_(std::move(header)), master_(std::move(master)),
	  catalogKey_(crypto::deriveSubkey(master_, 2, "C1catalg")),
	  blobRootKey_(crypto::deriveSubkey(master_, 3, "C1blobky")),
	  catalog_(Catalog::create()) {}

fs::path Vault::defaultDir() {
	if (const char* v = std::getenv("CRYPTONE_VAULT"); v && *v)
		return fs::u8path(v);
#ifdef _WIN32
	const char* home = std::getenv("USERPROFILE");
#else
	const char* home = std::getenv("HOME");
#endif
	if (!home || !*home)
		throw Error("cannot find the home folder; set CRYPTONE_VAULT or use --vault");
	return fs::u8path(home) / ".cryptone";
}

bool Vault::exists(const fs::path& dir) {
	return fs::exists(dir / HEADER_FILE);
}

static SecretKey unlock(const VaultHeader& header, const Credentials& cred) {
	if (cred.keyFile) {
		const SecretKey secret = keyfile::secretOf(readFile(*cred.keyFile));
		try {
			return header.unlockWithKeyFile(secret);
		}
		catch (const AuthError&) {
			if (!cred.password)
				throw;
		}
	}
	if (!cred.password)
		throw AuthError("no password or key file given");
	return header.unlockWithPassword(*cred.password);
}

Vault Vault::create(const fs::path& dir, const InitOptions& opt) {
	if (exists(dir))
		throw Error("a vault already exists in " + displayPath(dir));
	if (opt.password.empty() && !opt.keyFile)
		throw Error("a vault needs a password or a key file");

	VaultHeader header = VaultHeader::create();
	Vault v(dir, std::move(header), SecretKey::random());
	v.catalog_ = Catalog::create(opt.replicas);
	if (!opt.password.empty())
		v.header_.addPasswordSlot(v.master_, opt.password, "password", opt.kdf);
	fs::create_directories(dir / "tmp");
	if (opt.keyFile)
		v.addKeyFileSlot(*opt.keyFile, "key file"); // saves
	else
		v.save();
	v.saveBackends();
	return v;
}

Vault Vault::open(const fs::path& dir, const Credentials& cred) {
	if (!exists(dir))
		throw NotFound("no vault in " + displayPath(dir) + " (run 'cryptone init' or 'cryptone open')");
	VaultHeader header = VaultHeader::parse(readFile(dir / HEADER_FILE));
	SecretKey master = unlock(header, cred);
	header.verify(master);

	Vault v(dir, std::move(header), std::move(master));
	v.catalog_ = v.decodeCatalog(readFile(dir / CATALOG_FILE));
	v.loadBackends();
	fs::create_directories(dir / "tmp");

	// pick up a newer catalog written by another machine
	for (const BackendEntry& e : v.backends_) {
		auto b = v.connect(e);
		if (!b->health().available)
			continue;
		TempFile tmp{ dir / "tmp" / (tmpName() + ".c1c") };
		try {
			b->get(CATALOG_FILE, tmp.path);
			const std::string data = readFile(tmp.path);
			if (peekGeneration(data) <= v.catalog_.generation())
				continue;
			uint64_t gen = 0;
			Catalog newer = v.decodeCatalog(data, &gen);
			// the header may have new slots too; take it only if it is authentic
			TempFile tmpHeader{ dir / "tmp" / (tmpName() + ".c1h") };
			b->get(HEADER_FILE, tmpHeader.path);
			VaultHeader h = VaultHeader::parse(readFile(tmpHeader.path));
			h.verify(v.master_);
			if (h.vaultId() != v.header_.vaultId())
				throw AuthError("vault id mismatch");
			v.header_ = std::move(h);
			v.catalog_ = std::move(newer);
			writeFileAtomic(dir / HEADER_FILE, v.header_.serialize(v.master_));
			writeFileAtomic(dir / CATALOG_FILE, data);
			v.warn("loaded a newer catalog (generation " + std::to_string(gen) + ") from backend " + e.name);
		}
		catch (const NotFound&) {
		}
		catch (const Error& ex) {
			v.warn("backend " + e.name + ": ignoring its catalog: " + ex.what());
		}
	}
	return v;
}

static fs::path findVaultRoot(const fs::path& folder) {
	if (fs::exists(folder / HEADER_FILE))
		return folder;
	std::vector<fs::path> found;
	std::error_code ec;
	const fs::path base = folder / "CryptOne";
	if (fs::is_directory(base, ec)) {
		for (const auto& d : fs::directory_iterator(base, ec))
			if (fs::exists(d.path() / HEADER_FILE))
				found.push_back(d.path());
	}
	if (found.empty())
		throw NotFound("no CryptOne vault in " + displayPath(folder));
	if (found.size() > 1) {
		std::string msg = "several vaults in " + displayPath(folder) + "; give the full path of one:";
		for (const auto& f : found)
			msg += "\n  " + displayPath(f);
		throw Error(msg);
	}
	return found.front();
}

Vault Vault::openFrom(const fs::path& dir, const fs::path& backendFolder, const std::string& backendName,
	const Credentials& cred) {
	if (exists(dir))
		throw Error("a vault already exists in " + displayPath(dir));
	const fs::path root = findVaultRoot(backendFolder);
	VaultHeader header = VaultHeader::parse(readFile(root / HEADER_FILE));
	SecretKey master = unlock(header, cred);
	header.verify(master);
	if (root.filename().u8string() != header.vaultIdHex() && root != backendFolder)
		throw Error("vault folder name does not match its vault id");

	Vault v(dir, std::move(header), std::move(master));
	const std::string catalogData = readFile(root / CATALOG_FILE);
	v.catalog_ = v.decodeCatalog(catalogData);
	std::string id = readFile(root / BACKEND_ID_FILE);
	while (!id.empty() && (id.back() == '\n' || id.back() == '\r'))
		id.pop_back();
	crypto::fromHex(id); // validates
	v.backends_.push_back({ backendName, "local", id, root });

	fs::create_directories(dir / "tmp");
	writeFileAtomic(dir / HEADER_FILE, v.header_.serialize(v.master_));
	writeFileAtomic(dir / CATALOG_FILE, catalogData);
	v.saveBackends();
	return v;
}

std::vector<std::string> Vault::takeWarnings() {
	std::vector<std::string> w;
	w.swap(warnings_);
	return w;
}

// ---- catalog snapshot ----

std::string Vault::encodeCatalog() const {
	ByteWriter w;
	w.raw(std::string(CATALOG_MAGIC, 4));
	w.u8(CATALOG_VERSION);
	w.raw(header_.vaultId());
	w.u64(catalog_.generation());
	return w.data() + crypto::seal(catalogKey_, catalog_.serialize(), w.data());
}

uint64_t Vault::peekGeneration(const std::string& data) {
	ByteReader r(data);
	if (r.raw(4) != std::string(CATALOG_MAGIC, 4) || r.u8() != CATALOG_VERSION)
		throw Error("not a CryptOne catalog");
	r.raw(VaultHeader::VAULT_ID_SIZE);
	return r.u64();
}

Catalog Vault::decodeCatalog(const std::string& data, uint64_t* generation) const {
	const uint64_t gen = peekGeneration(data);
	if (data.compare(5, VaultHeader::VAULT_ID_SIZE, header_.vaultId()) != 0)
		throw AuthError("catalog belongs to another vault");
	const std::string prefix = data.substr(0, CATALOG_PREFIX);
	Catalog c = Catalog::load(crypto::open(catalogKey_, data.substr(CATALOG_PREFIX), prefix));
	if (c.generation() != gen)
		throw AuthError("catalog generation mismatch");
	if (generation)
		*generation = gen;
	return c;
}

// ---- backends ----

void Vault::loadBackends() {
	backends_.clear();
	std::ifstream in(dir_ / BACKENDS_FILE);
	std::string line;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line[0] == '#')
			continue;
		std::vector<std::string> f;
		size_t i = 0;
		for (int k = 0; k < 3; k++) {
			const size_t j = line.find('\t', i);
			if (j == std::string::npos)
				break;
			f.push_back(line.substr(i, j - i));
			i = j + 1;
		}
		if (f.size() != 3)
			throw Error("damaged " + displayPath(dir_ / BACKENDS_FILE));
		backends_.push_back({ f[0], f[1], f[2], fs::u8path(line.substr(i)) });
	}
}

void Vault::saveBackends() const {
	std::string s = "# CryptOne backends of this machine: name, type, id, folder (tab separated)\n";
	for (const BackendEntry& e : backends_)
		s += e.name + "\t" + e.type + "\t" + e.id + "\t" + e.root.u8string() + "\n";
	writeFileAtomic(dir_ / BACKENDS_FILE, s);
}

const BackendEntry* Vault::backendById(const std::string& id) const {
	for (const BackendEntry& e : backends_)
		if (e.id == id)
			return &e;
	return nullptr;
}

std::unique_ptr<Backend> Vault::connect(const BackendEntry& e) const {
	if (e.type != "local")
		throw Error("backend " + e.name + " has unsupported type " + e.type);
	return std::make_unique<LocalFolderBackend>(e.root);
}

const BackendEntry& Vault::addBackend(const std::string& name, const fs::path& folder) {
	if (name.empty() || name.find_first_of("\t\r\n") != std::string::npos)
		throw Error("bad backend name");
	for (const BackendEntry& e : backends_)
		if (e.name == name)
			throw Error("backend " + name + " already exists");
	if (!fs::is_directory(folder))
		throw NotFound("folder not found: " + displayPath(folder));

	// the folder may be the user's cloud folder or the vault folder inside it
	fs::path root = folder / "CryptOne" / header_.vaultIdHex();
	if (fs::exists(folder / BACKEND_ID_FILE) && folder.filename().u8string() == header_.vaultIdHex())
		root = folder;
	root = fs::absolute(root);

	std::string id;
	if (fs::exists(root / BACKEND_ID_FILE)) {
		// already holds this vault, e.g. added on another machine
		id = readFile(root / BACKEND_ID_FILE);
		while (!id.empty() && (id.back() == '\n' || id.back() == '\r'))
			id.pop_back();
		crypto::fromHex(id);
	}
	else {
		id = crypto::toHex(crypto::randomBytes(8));
		fs::create_directories(root);
		writeFileAtomic(root / BACKEND_ID_FILE, id + "\n");
	}
	if (backendById(id))
		throw Error("this folder is already a backend of the vault");

	backends_.push_back({ name, "local", id, root });
	saveBackends();
	auto b = connect(backends_.back());
	pushTo(backends_.back(), *b);
	return backends_.back();
}

uint64_t Vault::removeBackend(const std::string& name) {
	for (auto it = backends_.begin(); it != backends_.end(); ++it) {
		if (it->name != name)
			continue;
		// count blobs with a copy there (the catalog keeps the location: the copy
		// still exists and becomes reachable again if the backend is re-added)
		uint64_t count = 0;
		std::vector<int64_t> stack{ Catalog::ROOT };
		while (!stack.empty()) {
			const int64_t id = stack.back();
			stack.pop_back();
			for (const Node& c : catalog_.children(id)) {
				if (c.isDir) {
					stack.push_back(c.id);
					continue;
				}
				for (const FileVersion& v : catalog_.versions(c.id))
					for (const BlobRef& b : v.blobs)
						for (const std::string& loc : catalog_.locations(b.id))
							if (loc == it->id)
								count++;
			}
		}
		backends_.erase(it);
		saveBackends();
		return count;
	}
	throw NotFound("no backend " + name);
}

std::string Vault::blobKey(const std::string& blobId) {
	const std::string hex = crypto::toHex(blobId);
	return "blobs/" + hex.substr(0, 2) + "/" + hex + ".c1b";
}

void Vault::pushTo(const BackendEntry& e, Backend& b) {
	TempFile h{ dir_ / "tmp" / (tmpName() + ".c1h") };
	TempFile c{ dir_ / "tmp" / (tmpName() + ".c1c") };
	writeFileAtomic(h.path, header_.serialize(master_));
	writeFileAtomic(c.path, encodeCatalog());
	try {
		b.put(HEADER_FILE, h.path);
		b.put(CATALOG_FILE, c.path);
	}
	catch (const Error& ex) {
		warn("backend " + e.name + ": catalog not updated: " + ex.what());
	}
}

void Vault::save() {
	catalog_.setGeneration(catalog_.generation() + 1);
	fs::create_directories(dir_ / "tmp");
	writeFileAtomic(dir_ / HEADER_FILE, header_.serialize(master_));
	writeFileAtomic(dir_ / CATALOG_FILE, encodeCatalog());
	restrictPermissions(dir_ / HEADER_FILE);
	restrictPermissions(dir_ / CATALOG_FILE);

	std::vector<std::string> reachable;
	for (const BackendEntry& e : backends_) {
		auto b = connect(e);
		const BackendHealth h = b->health();
		if (!h.available) {
			warn("backend " + e.name + " is not reachable (" + h.message + "); its catalog copy is out of date");
			continue;
		}
		pushTo(e, *b);
		reachable.push_back(e.id);
	}

	// blobs of removed files and replaced versions, now that no saved catalog needs them
	std::vector<BlobRef> left;
	for (BlobRef& blob : pendingDeletes_) {
		std::vector<std::string> stillThere;
		for (const std::string& loc : blob.locations) {
			const BackendEntry* e = backendById(loc);
			bool done = false;
			if (e) {
				try {
					auto b = connect(*e);
					if (b->health().available) {
						b->remove(blobKey(blob.id));
						done = true;
					}
				}
				catch (const Error&) {
				}
			}
			if (!done)
				stillThere.push_back(loc);
		}
		if (!stillThere.empty()) {
			blob.locations = stillThere;
			left.push_back(blob);
		}
	}
	if (!left.empty())
		warn(std::to_string(left.size()) + " unused blob(s) could not be deleted from offline backends");
	pendingDeletes_.clear();
}

// ---- files ----

Vault::AddReport Vault::add(const fs::path& source, const std::string& dest, const Progress& progress) {
	std::error_code ec;
	const fs::file_status st = fs::symlink_status(source, ec);
	if (ec || !fs::exists(st))
		throw NotFound("not found: " + displayPath(source));
	std::string srcName = fs::absolute(source).lexically_normal().filename().u8string();
	if (srcName.empty())
		srcName = fs::absolute(source).lexically_normal().parent_path().filename().u8string();
	if (srcName.empty())
		throw Error("cannot add a whole drive; add a folder on it");

	// resolve the destination like cp
	int64_t parent = Catalog::ROOT;
	std::string name = srcName;
	if (!Catalog::splitPath(dest).empty()) {
		if (auto existing = catalog_.lookup(dest)) {
			if (existing->isDir) {
				parent = existing->id;
			}
			else {
				parent = existing->parent;
				name = existing->name;
			}
		}
		else {
			auto parts = Catalog::splitPath(dest);
			name = parts.back();
			parts.pop_back();
			std::string parentPath;
			for (const auto& p : parts)
				parentPath += "/" + p;
			parent = catalog_.makeDirs(parentPath);
		}
	}
	Catalog::splitPath(name); // validates the local name too

	// backends to write to, in configured order, checked once
	std::vector<std::pair<const BackendEntry*, std::unique_ptr<Backend>>> targets;
	for (const BackendEntry& e : backends_) {
		auto b = connect(e);
		const BackendHealth h = b->health();
		if (h.available)
			targets.emplace_back(&e, std::move(b));
		else
			warn("backend " + e.name + " is not reachable: " + h.message);
	}
	if (targets.empty())
		throw Error(backends_.empty() ? "no backends: add one with 'cryptone backend add NAME FOLDER'"
			: "no backend is reachable");

	AddReport report;
	// walk the source tree; save what was added even if something fails midway
	try {
		std::vector<std::pair<fs::path, int64_t>> dirs; // local folder, vault folder id
		if (fs::is_directory(st)) {
			dirs.emplace_back(source, catalog_.makeDir(parent, name));
		}
		else if (fs::is_regular_file(st)) {
			addFile(source, parent, name, targets, report, progress);
		}
		else {
			throw Error("not a regular file or folder: " + displayPath(source));
		}
		while (!dirs.empty()) {
			auto [local, dirId] = dirs.back();
			dirs.pop_back();
			for (const auto& entry : fs::directory_iterator(local)) {
				const fs::file_status es = entry.symlink_status();
				const std::string entryName = entry.path().filename().u8string();
				if (fs::is_symlink(es)) {
					warn("skipped symbolic link " + displayPath(entry.path()));
				}
				else if (fs::is_directory(es)) {
					dirs.emplace_back(entry.path(), catalog_.makeDir(dirId, entryName));
				}
				else if (fs::is_regular_file(es)) {
					addFile(entry.path(), dirId, entryName, targets, report, progress);
				}
				else {
					warn("skipped special file " + displayPath(entry.path()));
				}
			}
		}
	}
	catch (...) {
		try { save(); }
		catch (...) {}
		throw;
	}
	save();
	if (report.underReplicated)
		warn(std::to_string(report.underReplicated) + " file(s) have fewer copies than their replicas setting: "
			"add more backends (the replicator in a later version fills the gap)");
	return report;
}

void Vault::addFile(const fs::path& source, int64_t parent, const std::string& name,
	std::vector<std::pair<const BackendEntry*, std::unique_ptr<Backend>>>& targets, AddReport& report,
	const Progress& progress) {
	std::ifstream in(source, std::ios::binary);
	if (!in)
		throw Error("cannot read " + displayPath(source));
	const int64_t fileId = catalog_.makeFile(parent, name);
	const size_t want = static_cast<size_t>(catalog_.effectiveReplicas(fileId));
	const size_t copies = want < targets.size() ? want : targets.size();
	if (progress)
		progress(catalog_.pathOf(fileId));

	crypto::Hasher hasher;
	std::vector<BlobRef> blobs;
	std::vector<std::vector<std::string>> blobLocations;
	uint64_t total = 0;
	for (;;) {
		BlobRef ref;
		ref.id = crypto::randomBytes(crypto::BLOB_ID_SIZE);
		TempFile tmp{ dir_ / "tmp" / (crypto::toHex(ref.id) + ".c1b") };
		{
			std::ofstream out(tmp.path, std::ios::binary | std::ios::trunc);
			ref.plainSize = crypto::encryptBlob(blobRootKey_, ref.id, in, BLOB_MAX, out, &hasher);
			out.flush();
			if (!out)
				throw Error("cannot write " + displayPath(tmp.path));
		}
		ref.cipherSize = fs::file_size(tmp.path);
		std::vector<std::string> locs;
		std::string lastError;
		for (auto& t : targets) {
			if (locs.size() >= copies)
				break;
			try {
				t.second->put(blobKey(ref.id), tmp.path);
				locs.push_back(t.first->id);
			}
			catch (const Error& ex) {
				lastError = ex.what();
			}
		}
		if (locs.empty())
			throw Error("could not store " + displayPath(source) + ": " + lastError);
		total += ref.plainSize;
		blobs.push_back(ref);
		blobLocations.push_back(locs);
		if (ref.plainSize < BLOB_MAX || in.peek() == std::ifstream::traits_type::eof())
			break;
	}

	Catalog::Transaction tx(catalog_);
	catalog_.addVersion(fileId, total, hasher.final(), blobs);
	for (size_t i = 0; i < blobs.size(); i++)
		for (const std::string& loc : blobLocations[i])
			catalog_.addLocation(blobs[i].id, loc);
	// one version per file for now; older blobs go once the new catalog is saved
	for (BlobRef& old : catalog_.pruneVersions(fileId))
		pendingDeletes_.push_back(old);
	tx.commit();

	report.files++;
	report.bytes += total;
	bool under = false;
	for (const auto& l : blobLocations)
		under = under || l.size() < want;
	if (under)
		report.underReplicated++;
}

uint64_t Vault::get(const std::string& vaultPath, const fs::path& dest, bool overwrite, const Progress& progress) {
	auto node = catalog_.lookup(vaultPath);
	if (!node)
		throw NotFound("not in the vault: " + vaultPath);
	fs::path target = dest;
	if (fs::is_directory(dest))
		target = dest / fs::u8path(node->id == Catalog::ROOT ? std::string("vault") : node->name);

	uint64_t count = 0;
	std::vector<std::pair<Node, fs::path>> stack{ { *node, target } };
	while (!stack.empty()) {
		auto [n, path] = stack.back();
		stack.pop_back();
		if (n.isDir) {
			fs::create_directories(path);
			for (const Node& c : catalog_.children(n.id))
				stack.emplace_back(c, path / fs::u8path(c.name));
		}
		else {
			getFile(n, path, overwrite, progress);
			count++;
		}
	}
	return count;
}

void Vault::getFile(const Node& node, const fs::path& dest, bool overwrite, const Progress& progress) {
	if (fs::exists(dest) && !overwrite)
		throw Error("already exists (use --force to overwrite): " + displayPath(dest));
	auto version = catalog_.latestVersion(node.id);
	if (!version)
		throw Error("file has no content: " + catalog_.pathOf(node.id));
	if (progress)
		progress(catalog_.pathOf(node.id));
	if (dest.has_parent_path())
		fs::create_directories(dest.parent_path());

	const fs::path part = dest.parent_path() / (dest.filename().u8string() + ".cryptone-part");
	TempFile partFile{ part };
	crypto::Hasher hasher;
	uint64_t total = 0;
	{
		std::ofstream out(part, std::ios::binary | std::ios::trunc);
		if (!out)
			throw Error("cannot write " + displayPath(part));
		for (const BlobRef& blob : version->blobs) {
			const std::streampos start = out.tellp();
			bool ok = false;
			std::string errors;
			for (const std::string& loc : catalog_.locations(blob.id)) {
				const BackendEntry* e = backendById(loc);
				if (!e) {
					errors += "\n  backend " + loc + " is not set up on this machine";
					continue;
				}
				TempFile tmp{ dir_ / "tmp" / (tmpName() + ".c1b") };
				try {
					auto b = connect(*e);
					b->get(blobKey(blob.id), tmp.path);
					std::ifstream in(tmp.path, std::ios::binary);
					// decrypt into the output; on a bad copy, rewind and try the next one
					const uint64_t n = crypto::decryptBlob(blobRootKey_, blob.id, in, out, nullptr);
					if (n != blob.plainSize)
						throw AuthError("blob size does not match the catalog");
					ok = true;
					break;
				}
				catch (const Error& ex) {
					errors += "\n  " + e->name + ": " + ex.what();
					out.clear();
					out.seekp(start);
				}
			}
			if (!ok)
				throw Error("cannot read " + catalog_.pathOf(node.id) + ", no good copy:" + errors);
			total += blob.plainSize;
		}
		out.flush();
		if (!out)
			throw Error("cannot write " + displayPath(part));
	}
	// check the whole file against the hash in the catalog
	fs::resize_file(part, total);
	{
		std::ifstream in(part, std::ios::binary);
		std::vector<char> buf(1 << 16);
		while (in) {
			in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
			hasher.update(buf.data(), static_cast<size_t>(in.gcount()));
		}
	}
	if (total != version->size || hasher.final() != version->hash)
		throw AuthError("restored file does not match its hash: " + catalog_.pathOf(node.id));
	std::error_code ec;
	if (overwrite)
		fs::remove(dest, ec);
	fs::rename(part, dest, ec);
	if (ec)
		throw Error("cannot write " + displayPath(dest) + ": " + ec.message());
}

void Vault::remove(const std::string& vaultPath, bool recursive) {
	auto node = catalog_.lookup(vaultPath);
	if (!node)
		throw NotFound("not in the vault: " + vaultPath);
	if (node->id == Catalog::ROOT)
		throw Error("cannot remove the root folder");
	if (node->isDir && !recursive && !catalog_.children(node->id).empty())
		throw Error("folder is not empty (use -r): " + vaultPath);
	Catalog::Transaction tx(catalog_);
	for (BlobRef& b : catalog_.remove(node->id))
		pendingDeletes_.push_back(b);
	tx.commit();
	save();
}

void Vault::mkdir(const std::string& vaultPath) {
	if (Catalog::splitPath(vaultPath).empty())
		throw Error("give a folder path");
	catalog_.makeDirs(vaultPath);
	save();
}

void Vault::setReplicas(const std::string& vaultPath, std::optional<int> replicas) {
	auto node = catalog_.lookup(vaultPath);
	if (!node)
		throw NotFound("not in the vault: " + vaultPath);
	catalog_.setReplicas(node->id, replicas);
	save();
}

// ---- key slots ----

std::string Vault::addPasswordSlot(const std::string& password, const std::string& label, const crypto::KdfParams& kdf) {
	const std::string id = header_.addPasswordSlot(master_, password, label, kdf);
	save();
	return id;
}

std::string Vault::addKeyFileSlot(const fs::path& keyFile, const std::string& label) {
	std::string data;
	if (fs::exists(keyFile)) {
		data = readFile(keyFile);
	}
	else {
		data = keyfile::generate();
		if (keyFile.has_parent_path())
			fs::create_directories(keyFile.parent_path());
		writeFileAtomic(keyFile, data);
		restrictPermissions(keyFile);
	}
	const std::string id = header_.addKeyFileSlot(master_, keyfile::secretOf(data), label);
	save();
	return id;
}

void Vault::removeSlot(const std::string& slotIdHex) {
	header_.removeSlot(slotIdHex);
	save();
}

} // namespace cryptone
