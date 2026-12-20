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

#include "cryptone/Catalog.h"
#include "cryptone/Error.h"

#include <sqlite3.h>

#include <cstring>
#include <ctime>

namespace cryptone {

namespace {

const int CATALOG_FORMAT = 1;

const char* SCHEMA = R"SQL(
CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE nodes(
	id INTEGER PRIMARY KEY,
	parent INTEGER REFERENCES nodes(id),
	name TEXT NOT NULL,
	is_dir INTEGER NOT NULL,
	replicas INTEGER,
	modified INTEGER NOT NULL,
	UNIQUE(parent, name));
CREATE TABLE versions(
	id INTEGER PRIMARY KEY,
	node INTEGER NOT NULL REFERENCES nodes(id),
	size INTEGER NOT NULL,
	hash BLOB NOT NULL,
	created INTEGER NOT NULL);
CREATE INDEX versions_node ON versions(node);
CREATE TABLE blobs(
	id BLOB PRIMARY KEY,
	version INTEGER NOT NULL REFERENCES versions(id),
	seq INTEGER NOT NULL,
	plain_size INTEGER NOT NULL,
	cipher_size INTEGER NOT NULL,
	UNIQUE(version, seq));
CREATE TABLE locations(
	blob BLOB NOT NULL REFERENCES blobs(id),
	backend TEXT NOT NULL,
	PRIMARY KEY(blob, backend));
)SQL";

int64_t now() { return static_cast<int64_t>(std::time(nullptr)); }

// prepared statement with bind-by-position helpers
class Stmt {
public:
	Stmt(sqlite3* db, const char* sql) : db_(db) {
		if (sqlite3_prepare_v2(db, sql, -1, &st_, nullptr) != SQLITE_OK)
			throw Error(std::string("catalog: ") + sqlite3_errmsg(db));
	}
	~Stmt() { sqlite3_finalize(st_); }
	Stmt(const Stmt&) = delete;
	Stmt& operator=(const Stmt&) = delete;

	Stmt& bind(int i, int64_t v) { check(sqlite3_bind_int64(st_, i, v)); return *this; }
	Stmt& bind(int i, const std::string& v) { check(sqlite3_bind_text(st_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT)); return *this; }
	Stmt& bindBlob(int i, const std::string& v) { check(sqlite3_bind_blob(st_, i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT)); return *this; }
	Stmt& bindNull(int i) { check(sqlite3_bind_null(st_, i)); return *this; }
	Stmt& bindOpt(int i, const std::optional<int>& v) { return v ? bind(i, static_cast<int64_t>(*v)) : bindNull(i); }

	bool step() {
		const int rc = sqlite3_step(st_);
		if (rc == SQLITE_ROW) return true;
		if (rc == SQLITE_DONE) return false;
		throw Error(std::string("catalog: ") + sqlite3_errmsg(db_));
	}
	void run() { step(); }

	int64_t i64(int c) const { return sqlite3_column_int64(st_, c); }
	bool isNull(int c) const { return sqlite3_column_type(st_, c) == SQLITE_NULL; }
	std::string text(int c) const {
		const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(st_, c));
		return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(st_, c))) : std::string();
	}
	std::string blob(int c) const {
		const auto* p = static_cast<const char*>(sqlite3_column_blob(st_, c));
		return p ? std::string(p, static_cast<size_t>(sqlite3_column_bytes(st_, c))) : std::string();
	}

private:
	void check(int rc) {
		if (rc != SQLITE_OK)
			throw Error(std::string("catalog: ") + sqlite3_errmsg(db_));
	}
	sqlite3* db_;
	sqlite3_stmt* st_ = nullptr;
};

const char* NODE_COLUMNS =
	"SELECT n.id, n.parent, n.name, n.is_dir, n.replicas, n.modified, "
	"COALESCE((SELECT size FROM versions v WHERE v.node = n.id ORDER BY v.id DESC LIMIT 1), 0) FROM nodes n ";

Node readNode(const Stmt& s) {
	Node n;
	n.id = s.i64(0);
	n.parent = s.isNull(1) ? 0 : s.i64(1);
	n.name = s.text(2);
	n.isDir = s.i64(3) != 0;
	if (!s.isNull(4))
		n.replicas = static_cast<int>(s.i64(4));
	n.modified = s.i64(5);
	n.size = static_cast<uint64_t>(s.i64(6));
	return n;
}

sqlite3* openMemory() {
	sqlite3* db = nullptr;
	if (sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
		sqlite3_close(db);
		throw Error("catalog: cannot open SQLite");
	}
	return db;
}

void checkReplicas(const std::optional<int>& r) {
	if (r && (*r < 1 || *r > Catalog::MAX_REPLICAS))
		throw Error("replicas must be between 1 and " + std::to_string(Catalog::MAX_REPLICAS));
}

} // namespace

Catalog::Catalog(sqlite3* db) : db_(db) {
	exec("PRAGMA foreign_keys = ON;");
}

Catalog::Catalog(Catalog&& o) noexcept : db_(o.db_) { o.db_ = nullptr; }

Catalog& Catalog::operator=(Catalog&& o) noexcept {
	if (this != &o) {
		if (db_) sqlite3_close(db_);
		db_ = o.db_;
		o.db_ = nullptr;
	}
	return *this;
}

Catalog::~Catalog() {
	if (db_)
		sqlite3_close(db_);
}

void Catalog::exec(const char* sql) const {
	char* err = nullptr;
	if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
		const std::string msg = err ? err : "unknown error";
		sqlite3_free(err);
		throw Error("catalog: " + msg);
	}
}

Catalog Catalog::create(int rootReplicas) {
	checkReplicas(rootReplicas);
	Catalog c(openMemory());
	c.exec(SCHEMA);
	Stmt(c.db_, "INSERT INTO meta(key, value) VALUES('format', ?)").bind(1, std::to_string(CATALOG_FORMAT)).run();
	Stmt(c.db_, "INSERT INTO meta(key, value) VALUES('generation', '0')").run();
	Stmt(c.db_, "INSERT INTO nodes(id, parent, name, is_dir, replicas, modified) VALUES(1, NULL, '', 1, ?, ?)")
		.bind(1, static_cast<int64_t>(rootReplicas)).bind(2, now()).run();
	return c;
}

Catalog Catalog::load(const std::string& image) {
	sqlite3* db = openMemory();
	auto* buf = static_cast<unsigned char*>(sqlite3_malloc64(image.size()));
	if (!buf) {
		sqlite3_close(db);
		throw Error("catalog: out of memory");
	}
	std::memcpy(buf, image.data(), image.size());
	if (sqlite3_deserialize(db, "main", buf, image.size(), image.size(),
		SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) != SQLITE_OK) {
		sqlite3_close(db);
		throw Error("catalog: cannot load snapshot");
	}
	Catalog c(db);
	Stmt s(c.db_, "SELECT value FROM meta WHERE key = 'format'");
	if (!s.step() || s.text(0) != std::to_string(CATALOG_FORMAT))
		throw Error("catalog: unsupported format");
	return c;
}

std::string Catalog::serialize() const {
	sqlite3_int64 size = 0;
	unsigned char* p = sqlite3_serialize(db_, "main", &size, 0);
	if (!p)
		throw Error("catalog: cannot serialize");
	std::string out(reinterpret_cast<const char*>(p), static_cast<size_t>(size));
	sqlite3_free(p);
	return out;
}

uint64_t Catalog::generation() const {
	Stmt s(db_, "SELECT value FROM meta WHERE key = 'generation'");
	return s.step() ? std::stoull(s.text(0)) : 0;
}

void Catalog::setGeneration(uint64_t g) {
	Stmt(db_, "UPDATE meta SET value = ? WHERE key = 'generation'").bind(1, std::to_string(g)).run();
}

// ---- tree ----

std::vector<std::string> Catalog::splitPath(const std::string& path) {
	std::vector<std::string> parts;
	size_t i = 0;
	while (i <= path.size()) {
		size_t j = path.find('/', i);
		if (j == std::string::npos)
			j = path.size();
		const std::string name = path.substr(i, j - i);
		i = j + 1;
		if (name.empty())
			continue;
		if (name == "." || name == "..")
			throw Error("'.' and '..' are not allowed in vault paths: " + path);
		if (name.size() > 255)
			throw Error("name is too long: " + name);
		for (unsigned char ch : name)
			if (ch < 0x20 || ch == '\\' || ch == 0x7f)
				throw Error("name contains a control character or a backslash: " + path);
		parts.push_back(name);
	}
	return parts;
}

Node Catalog::get(int64_t id) const {
	Stmt s(db_, (std::string(NODE_COLUMNS) + "WHERE n.id = ?").c_str());
	s.bind(1, id);
	if (!s.step())
		throw NotFound("no such node");
	return readNode(s);
}

std::optional<Node> Catalog::child(int64_t dir, const std::string& name) const {
	Stmt s(db_, (std::string(NODE_COLUMNS) + "WHERE n.parent = ? AND n.name = ?").c_str());
	s.bind(1, dir).bind(2, name);
	if (!s.step())
		return std::nullopt;
	return readNode(s);
}

std::optional<Node> Catalog::lookup(const std::string& path) const {
	Node cur = get(ROOT);
	for (const std::string& name : splitPath(path)) {
		if (!cur.isDir)
			return std::nullopt;
		auto next = child(cur.id, name);
		if (!next)
			return std::nullopt;
		cur = *next;
	}
	return cur;
}

std::string Catalog::pathOf(int64_t id) const {
	std::string path;
	Node n = get(id);
	while (n.id != ROOT) {
		path = "/" + n.name + path;
		n = get(n.parent);
	}
	return path.empty() ? "/" : path;
}

std::vector<Node> Catalog::children(int64_t dir) const {
	Stmt s(db_, (std::string(NODE_COLUMNS) + "WHERE n.parent = ? ORDER BY n.is_dir DESC, n.name").c_str());
	s.bind(1, dir);
	std::vector<Node> out;
	while (s.step())
		out.push_back(readNode(s));
	return out;
}

static int64_t insertNode(sqlite3* db, int64_t parent, const std::string& name, bool isDir) {
	Stmt(db, "INSERT INTO nodes(parent, name, is_dir, replicas, modified) VALUES(?, ?, ?, NULL, ?)")
		.bind(1, parent).bind(2, name).bind(3, isDir ? 1 : 0).bind(4, now()).run();
	return sqlite3_last_insert_rowid(db);
}

int64_t Catalog::makeDir(int64_t parent, const std::string& name) {
	if (splitPath(name).size() != 1)
		throw Error("bad name: " + name);
	if (!get(parent).isDir)
		throw Error("not a folder: " + pathOf(parent));
	if (auto existing = child(parent, name)) {
		if (!existing->isDir)
			throw Error("a file is in the way: " + pathOf(existing->id));
		return existing->id;
	}
	return insertNode(db_, parent, name, true);
}

int64_t Catalog::makeDirs(const std::string& path) {
	int64_t cur = ROOT;
	for (const std::string& name : splitPath(path))
		cur = makeDir(cur, name);
	return cur;
}

int64_t Catalog::makeFile(int64_t parent, const std::string& name) {
	if (splitPath(name).size() != 1)
		throw Error("bad name: " + name);
	if (!get(parent).isDir)
		throw Error("not a folder: " + pathOf(parent));
	if (auto existing = child(parent, name)) {
		if (existing->isDir)
			throw Error("a folder is in the way: " + pathOf(existing->id));
		return existing->id;
	}
	return insertNode(db_, parent, name, false);
}

void Catalog::setReplicas(int64_t id, std::optional<int> replicas) {
	checkReplicas(replicas);
	if (id == ROOT && !replicas)
		throw Error("the root folder cannot inherit replicas");
	get(id);
	Stmt(db_, "UPDATE nodes SET replicas = ? WHERE id = ?").bindOpt(1, replicas).bind(2, id).run();
}

int Catalog::effectiveReplicas(int64_t id) const {
	Node n = get(id);
	while (!n.replicas && n.id != ROOT)
		n = get(n.parent);
	return n.replicas ? *n.replicas : DEFAULT_REPLICAS;
}

// ---- versions ----

int64_t Catalog::addVersion(int64_t file, uint64_t size, const std::string& hash, const std::vector<BlobRef>& blobs) {
	if (get(file).isDir)
		throw Error("not a file");
	const int64_t t = now();
	Stmt(db_, "INSERT INTO versions(node, size, hash, created) VALUES(?, ?, ?, ?)")
		.bind(1, file).bind(2, static_cast<int64_t>(size)).bindBlob(3, hash).bind(4, t).run();
	const int64_t version = sqlite3_last_insert_rowid(db_);
	int64_t seq = 0;
	for (const BlobRef& b : blobs) {
		Stmt(db_, "INSERT INTO blobs(id, version, seq, plain_size, cipher_size) VALUES(?, ?, ?, ?, ?)")
			.bindBlob(1, b.id).bind(2, version).bind(3, seq++)
			.bind(4, static_cast<int64_t>(b.plainSize)).bind(5, static_cast<int64_t>(b.cipherSize)).run();
	}
	Stmt(db_, "UPDATE nodes SET modified = ? WHERE id = ?").bind(1, t).bind(2, file).run();
	return version;
}

std::vector<BlobRef> Catalog::blobsOfVersion(int64_t version) const {
	Stmt s(db_, "SELECT id, plain_size, cipher_size FROM blobs WHERE version = ? ORDER BY seq");
	s.bind(1, version);
	std::vector<BlobRef> out;
	while (s.step())
		out.push_back({ s.blob(0), static_cast<uint64_t>(s.i64(1)), static_cast<uint64_t>(s.i64(2)), {} });
	return out;
}

std::vector<FileVersion> Catalog::versions(int64_t file) const {
	std::vector<FileVersion> out;
	{
		Stmt s(db_, "SELECT id, size, hash, created FROM versions WHERE node = ? ORDER BY id");
		s.bind(1, file);
		while (s.step()) {
			FileVersion v;
			v.id = s.i64(0);
			v.size = static_cast<uint64_t>(s.i64(1));
			v.hash = s.blob(2);
			v.created = s.i64(3);
			out.push_back(v);
		}
	}
	for (FileVersion& v : out)
		v.blobs = blobsOfVersion(v.id);
	return out;
}

std::optional<FileVersion> Catalog::latestVersion(int64_t file) const {
	auto all = versions(file);
	if (all.empty())
		return std::nullopt;
	return all.back();
}

void Catalog::deleteVersion(int64_t version, std::vector<BlobRef>& freed) {
	for (BlobRef& b : blobsOfVersion(version)) {
		b.locations = locations(b.id);
		freed.push_back(b);
	}
	Stmt(db_, "DELETE FROM locations WHERE blob IN (SELECT id FROM blobs WHERE version = ?)").bind(1, version).run();
	Stmt(db_, "DELETE FROM blobs WHERE version = ?").bind(1, version).run();
	Stmt(db_, "DELETE FROM versions WHERE id = ?").bind(1, version).run();
}

std::vector<BlobRef> Catalog::pruneVersions(int64_t file) {
	std::vector<BlobRef> freed;
	auto all = versions(file);
	for (size_t i = 0; i + 1 < all.size(); i++)
		deleteVersion(all[i].id, freed);
	return freed;
}

void Catalog::removeRec(int64_t id, std::vector<BlobRef>& freed) {
	for (const Node& c : children(id))
		removeRec(c.id, freed);
	for (const FileVersion& v : versions(id))
		deleteVersion(v.id, freed);
	Stmt(db_, "DELETE FROM nodes WHERE id = ?").bind(1, id).run();
}

std::vector<BlobRef> Catalog::remove(int64_t id) {
	if (id == ROOT)
		throw Error("cannot remove the root folder");
	get(id);
	std::vector<BlobRef> freed;
	removeRec(id, freed);
	return freed;
}

// ---- locations ----

void Catalog::addLocation(const std::string& blobId, const std::string& backendId) {
	Stmt(db_, "INSERT OR IGNORE INTO locations(blob, backend) VALUES(?, ?)").bindBlob(1, blobId).bind(2, backendId).run();
}

void Catalog::removeLocation(const std::string& blobId, const std::string& backendId) {
	Stmt(db_, "DELETE FROM locations WHERE blob = ? AND backend = ?").bindBlob(1, blobId).bind(2, backendId).run();
}

std::vector<std::string> Catalog::locations(const std::string& blobId) const {
	Stmt s(db_, "SELECT backend FROM locations WHERE blob = ? ORDER BY rowid");
	s.bindBlob(1, blobId);
	std::vector<std::string> out;
	while (s.step())
		out.push_back(s.text(0));
	return out;
}

uint64_t Catalog::countFiles() const {
	Stmt s(db_, "SELECT COUNT(*) FROM nodes WHERE is_dir = 0");
	s.step();
	return static_cast<uint64_t>(s.i64(0));
}

uint64_t Catalog::countBlobs() const {
	Stmt s(db_, "SELECT COUNT(*) FROM blobs");
	s.step();
	return static_cast<uint64_t>(s.i64(0));
}

// ---- transactions ----

Catalog::Transaction::Transaction(Catalog& c) : c_(c) {
	c_.exec("BEGIN");
}

Catalog::Transaction::~Transaction() {
	if (!done_) {
		try { c_.exec("ROLLBACK"); }
		catch (...) {}
	}
}

void Catalog::Transaction::commit() {
	c_.exec("COMMIT");
	done_ = true;
}

} // namespace cryptone
