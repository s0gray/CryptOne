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

// cryptone: command line interface of the CryptOne vault.

#include "Console.h"

#include "cryptone/Error.h"
#include "cryptone/Vault.h"

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using namespace cryptone;

namespace {

const char* VERSION = "2.0.0-dev (phase 1)";

const char* USAGE = R"(CryptOne vault: encrypted files, copies on several clouds and disks.

usage: cryptone [--vault DIR] [--keyfile FILE] COMMAND ...

Setting up:
  init [--replicas N] [--kdf PROFILE] [--keyfile FILE] [--no-password]
                              create a vault (default replicas 2, kdf moderate)
  open FOLDER [--name NAME]   set up this machine from a backend folder that
                              already holds the vault (e.g. on another computer)
  unlock                      check the password or key file and show the vault
  backend add NAME FOLDER     store copies in FOLDER (USB disk, iCloud Drive,
                              Google Drive or OneDrive sync folder, ...)
  backend ls                  backends and whether they are reachable
  backend rm NAME             forget a backend on this machine (data stays)

Files:
  add LOCAL [VAULT_PATH]      encrypt a file or folder into the vault
  ls [VAULT_PATH] [-r]        list a folder (r2 = 2 copies wanted, r2* = inherited)
  get VAULT_PATH [LOCAL] [--force]
                              decrypt a file or folder out of the vault
  rm VAULT_PATH [-r]          remove from the vault and from the backends
  mkdir VAULT_PATH            create a folder
  replicas VAULT_PATH [N|inherit]
                              show or set how many copies to keep

Ways to unlock (key slots):
  slot ls
  slot add-password [--label TEXT] [--kdf PROFILE]
  slot add-keyfile FILE [--label TEXT]   FILE is created if it does not exist
  slot rm SLOT_ID

The vault lives in --vault DIR, $CRYPTONE_VAULT or ~/.cryptone.
Every command asks for the password, or uses --keyfile FILE. For scripts the
password can come from $CRYPTONE_PASSWORD (and $CRYPTONE_NEW_PASSWORD for new ones).
KDF profiles: interactive, moderate, sensitive.
)";

struct Args {
	std::vector<std::string> pos;
	std::map<std::string, std::string> opt;
	std::set<std::string> flags;

	bool has(const std::string& f) const { return flags.count(f) > 0; }
	std::string get(const std::string& k, const std::string& def = "") const {
		auto it = opt.find(k);
		return it == opt.end() ? def : it->second;
	}
	bool hasOpt(const std::string& k) const { return opt.count(k) > 0; }
};

// options that take a value; everything else starting with '-' is a flag
const std::set<std::string> VALUE_OPTIONS = { "--vault", "--keyfile", "--replicas", "--kdf", "--name", "--label" };
const std::set<std::string> FLAGS = { "-r", "--force", "--no-password", "-h", "--help", "--version" };

Args parse(const std::vector<std::string>& argv) {
	Args a;
	bool onlyPositional = false;
	for (size_t i = 1; i < argv.size(); i++) {
		const std::string& s = argv[i];
		if (onlyPositional || s.size() < 2 || s[0] != '-') {
			a.pos.push_back(s);
		}
		else if (s == "--") {
			onlyPositional = true;
		}
		else if (VALUE_OPTIONS.count(s)) {
			if (i + 1 >= argv.size())
				throw Error(s + " needs a value");
			a.opt[s] = argv[++i];
		}
		else if (FLAGS.count(s)) {
			a.flags.insert(s);
		}
		else {
			throw Error("unknown option " + s + " (see 'cryptone help')");
		}
	}
	return a;
}

fs::path vaultDir(const Args& a) {
	return a.hasOpt("--vault") ? fs::u8path(a.get("--vault")) : Vault::defaultDir();
}

std::string envOr(const char* name) {
	const char* v = std::getenv(name);
	return v ? v : "";
}

Credentials credentials(const Args& a) {
	Credentials c;
	if (a.hasOpt("--keyfile")) {
		c.keyFile = fs::u8path(a.get("--keyfile"));
		return c;
	}
	const std::string env = envOr("CRYPTONE_PASSWORD");
	c.password = !env.empty() ? env : console::readPassword("Password: ");
	return c;
}

std::string newPassword() {
	const std::string env = envOr("CRYPTONE_NEW_PASSWORD");
	if (!env.empty())
		return env;
	const std::string a = console::readPassword("New password: ");
	if (a.empty())
		throw Error("password must not be empty");
	if (a.size() < 8)
		std::cerr << "warning: a password shorter than 8 characters is easy to guess" << std::endl;
	if (console::readPassword("Repeat password: ") != a)
		throw Error("passwords do not match");
	return a;
}

int parseReplicas(const std::string& s) {
	try {
		size_t used = 0;
		const int n = std::stoi(s, &used);
		if (used == s.size())
			return n;
	}
	catch (...) {
	}
	throw Error("replicas must be a number: " + s);
}

std::string humanSize(uint64_t n) {
	const char* units[] = { "B", "KB", "MB", "GB", "TB" };
	double v = static_cast<double>(n);
	int u = 0;
	while (v >= 1024 && u < 4) {
		v /= 1024;
		u++;
	}
	std::ostringstream ss;
	ss.setf(std::ios::fixed);
	ss.precision(u == 0 ? 0 : 1);
	ss << v << " " << units[u];
	return ss.str();
}

std::string timeStr(int64_t t) {
	const std::time_t tt = static_cast<std::time_t>(t);
	char buf[32] = "";
	if (const std::tm* tm = std::localtime(&tt))
		std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", tm);
	return buf;
}

void printWarnings(Vault& v) {
	for (const std::string& w : v.takeWarnings())
		std::cerr << "warning: " << w << std::endl;
}

void need(const Args& a, size_t min, size_t max, const char* usage) {
	if (a.pos.size() < min || a.pos.size() > max)
		throw Error(std::string("usage: cryptone ") + usage);
}

// fewest copies that any blob of the file's latest version has
size_t copiesOf(Catalog& c, const Node& n) {
	auto v = c.latestVersion(n.id);
	if (!v)
		return 0;
	size_t least = SIZE_MAX;
	for (const BlobRef& b : v->blobs) {
		const size_t k = c.locations(b.id).size();
		least = k < least ? k : least;
	}
	return least == SIZE_MAX ? 0 : least;
}

void listDir(Catalog& c, const Node& dir, const std::string& prefix, bool recursive) {
	for (const Node& n : c.children(dir.id)) {
		const int want = c.effectiveReplicas(n.id);
		std::cout << (n.isDir ? "d " : "f ");
		std::string rep = "r" + std::to_string(want) + (n.replicas ? " " : "*");
		std::cout << rep << "  ";
		std::string size = n.isDir ? "-" : humanSize(n.size);
		std::cout << std::string(size.size() < 10 ? 10 - size.size() : 0, ' ') << size << "  ";
		std::cout << timeStr(n.modified) << "  " << prefix << n.name << (n.isDir ? "/" : "");
		if (!n.isDir) {
			const size_t have = copiesOf(c, n);
			if (have < static_cast<size_t>(want))
				std::cout << "  [" << have << " of " << want << " copies]";
		}
		std::cout << "\n";
		if (recursive && n.isDir)
			listDir(c, n, prefix + n.name + "/", true);
	}
}

int run(const std::vector<std::string>& argv) {
	const Args a = parse(argv);
	if (a.has("--version")) {
		std::cout << "cryptone " << VERSION << std::endl;
		return 0;
	}
	if (a.pos.empty() || a.pos[0] == "help" || a.has("-h") || a.has("--help")) {
		std::cout << USAGE;
		return a.pos.empty() && !a.has("-h") && !a.has("--help") ? 1 : 0;
	}
	const std::string cmd = a.pos[0];
	const fs::path dir = vaultDir(a);
	auto progress = [](const std::string& p) { std::cout << "  " << p << std::endl; };

	if (cmd == "init") {
		need(a, 1, 1, "init [--replicas N] [--kdf PROFILE] [--keyfile FILE] [--no-password]");
		Vault::InitOptions opt;
		opt.kdf = crypto::KdfParams::byName(a.get("--kdf", "moderate"));
		if (a.hasOpt("--replicas"))
			opt.replicas = parseReplicas(a.get("--replicas"));
		if (a.hasOpt("--keyfile"))
			opt.keyFile = fs::u8path(a.get("--keyfile"));
		if (a.has("--no-password") && !opt.keyFile)
			throw Error("--no-password needs --keyfile");
		if (Vault::exists(dir))
			throw Error("a vault already exists in " + dir.u8string());
		if (!a.has("--no-password"))
			opt.password = newPassword();
		Vault v = Vault::create(dir, opt);
		std::cout << "Created vault " << v.header().vaultIdHex() << " in " << dir.u8string() << "\n";
		if (opt.keyFile)
			std::cout << "Key file: " << opt.keyFile->u8string() << " (keep it safe, e.g. on a USB stick)\n";
		std::cout << "Next: cryptone backend add NAME FOLDER" << std::endl;
		printWarnings(v);
		return 0;
	}

	if (cmd == "open") {
		need(a, 2, 2, "open FOLDER [--name NAME]");
		if (Vault::exists(dir))
			throw Error("a vault already exists in " + dir.u8string());
		Credentials cred = credentials(a);
		Vault v = Vault::openFrom(dir, fs::u8path(a.pos[1]), a.get("--name", "origin"), cred);
		std::cout << "Opened vault " << v.header().vaultIdHex() << " (" << v.catalog().countFiles()
			<< " files) into " << dir.u8string() << "\n";
		std::cout << "Add the other backends of the vault on this machine with 'cryptone backend add'." << std::endl;
		printWarnings(v);
		return 0;
	}

	Vault v = Vault::open(dir, credentials(a));
	printWarnings(v);
	Catalog& c = v.catalog();

	if (cmd == "unlock") {
		need(a, 1, 1, "unlock");
		std::cout << "Vault " << v.header().vaultIdHex() << " unlocked\n"
			<< "  folder:   " << dir.u8string() << "\n"
			<< "  files:    " << c.countFiles() << " (" << c.countBlobs() << " blobs)\n"
			<< "  replicas: " << c.effectiveReplicas(Catalog::ROOT) << " by default\n"
			<< "  slots:    " << v.header().slots().size() << "\n"
			<< "  backends: " << v.backends().size() << "\n"
			<< "The key is not kept after the command ends; each command unlocks again." << std::endl;
	}
	else if (cmd == "backend") {
		const std::string sub = a.pos.size() > 1 ? a.pos[1] : "ls";
		if (sub == "add") {
			need(a, 4, 4, "backend add NAME FOLDER");
			const BackendEntry& e = v.addBackend(a.pos[2], fs::u8path(a.pos[3]));
			std::cout << "Added backend " << e.name << ": " << e.root.u8string() << std::endl;
		}
		else if (sub == "ls") {
			if (v.backends().empty())
				std::cout << "No backends. Add one with: cryptone backend add NAME FOLDER" << std::endl;
			for (const BackendEntry& e : v.backends()) {
				const BackendHealth h = v.connect(e)->health();
				std::cout << e.name << "  " << e.type << "  " << e.root.u8string() << "\n    ";
				if (h.available)
					std::cout << "ok, " << humanSize(h.freeBytes) << " free of " << humanSize(h.totalBytes);
				else
					std::cout << "NOT REACHABLE: " << h.message;
				std::cout << std::endl;
			}
		}
		else if (sub == "rm") {
			need(a, 3, 3, "backend rm NAME");
			const uint64_t n = v.removeBackend(a.pos[2]);
			std::cout << "Removed backend " << a.pos[2] << " from this machine; its files were not deleted.\n";
			if (n)
				std::cout << n << " blob copies were on it; files may now have fewer copies than wanted." << std::endl;
		}
		else {
			throw Error("usage: cryptone backend add|ls|rm");
		}
	}
	else if (cmd == "add") {
		need(a, 2, 3, "add LOCAL [VAULT_PATH]");
		const auto r = v.add(fs::u8path(a.pos[1]), a.pos.size() > 2 ? a.pos[2] : "", progress);
		std::cout << "Added " << r.files << " file(s), " << humanSize(r.bytes) << std::endl;
	}
	else if (cmd == "ls") {
		need(a, 1, 2, "ls [VAULT_PATH] [-r]");
		const std::string path = a.pos.size() > 1 ? a.pos[1] : "/";
		auto n = c.lookup(path);
		if (!n)
			throw NotFound("not in the vault: " + path);
		if (n->isDir)
			listDir(c, *n, "", a.has("-r"));
		else
			std::cout << "f r" << c.effectiveReplicas(n->id) << "  " << humanSize(n->size) << "  "
				<< timeStr(n->modified) << "  " << c.pathOf(n->id) << std::endl;
	}
	else if (cmd == "get") {
		need(a, 2, 3, "get VAULT_PATH [LOCAL] [--force]");
		const fs::path dest = a.pos.size() > 2 ? fs::u8path(a.pos[2]) : fs::current_path();
		const uint64_t n = v.get(a.pos[1], dest, a.has("--force"), progress);
		std::cout << "Restored " << n << " file(s)" << std::endl;
	}
	else if (cmd == "rm") {
		need(a, 2, 2, "rm VAULT_PATH [-r]");
		v.remove(a.pos[1], a.has("-r"));
		std::cout << "Removed " << a.pos[1] << std::endl;
	}
	else if (cmd == "mkdir") {
		need(a, 2, 2, "mkdir VAULT_PATH");
		v.mkdir(a.pos[1]);
	}
	else if (cmd == "replicas") {
		need(a, 2, 3, "replicas VAULT_PATH [N|inherit]");
		if (a.pos.size() == 3) {
			std::optional<int> r;
			if (a.pos[2] != "inherit")
				r = parseReplicas(a.pos[2]);
			v.setReplicas(a.pos[1], r);
		}
		auto n = c.lookup(a.pos[1]);
		if (!n)
			throw NotFound("not in the vault: " + a.pos[1]);
		std::cout << c.pathOf(n->id) << ": " << c.effectiveReplicas(n->id) << " copies"
			<< (n->replicas ? "" : " (inherited)") << std::endl;
		if (a.pos.size() == 3)
			std::cout << "Files added from now on get this many copies; existing files are re-replicated "
				"once the replicator arrives (next version)." << std::endl;
	}
	else if (cmd == "slot") {
		const std::string sub = a.pos.size() > 1 ? a.pos[1] : "ls";
		if (sub == "ls") {
			for (const KeySlot& s : v.header().slots()) {
				std::cout << crypto::toHex(s.id) << "  " << slotTypeName(s.type) << "  " << s.label;
				if (s.type == SlotType::Password)
					std::cout << "  (Argon2id, " << s.kdf.mem / (1024 * 1024) << " MiB, " << s.kdf.ops << " passes)";
				std::cout << "\n";
			}
		}
		else if (sub == "add-password") {
			need(a, 2, 2, "slot add-password [--label TEXT] [--kdf PROFILE]");
			const std::string id = v.addPasswordSlot(newPassword(), a.get("--label", "password"),
				crypto::KdfParams::byName(a.get("--kdf", "moderate")));
			std::cout << "Added password slot " << id << std::endl;
		}
		else if (sub == "add-keyfile") {
			need(a, 3, 3, "slot add-keyfile FILE [--label TEXT]");
			const std::string id = v.addKeyFileSlot(fs::u8path(a.pos[2]), a.get("--label", "key file"));
			std::cout << "Added key file slot " << id << " (" << a.pos[2] << ")" << std::endl;
		}
		else if (sub == "rm") {
			need(a, 3, 3, "slot rm SLOT_ID");
			v.removeSlot(a.pos[2]);
			std::cout << "Removed slot " << a.pos[2] << std::endl;
		}
		else {
			throw Error("usage: cryptone slot ls|add-password|add-keyfile|rm");
		}
	}
	else {
		throw Error("unknown command '" + cmd + "' (see 'cryptone help')");
	}
	printWarnings(v);
	return 0;
}

} // namespace

int main(int argc, char** argv) {
	console::setup();
	try {
		return run(console::utf8Args(argc, argv));
	}
	catch (const AuthError& e) {
		std::cerr << "error: " << e.what() << std::endl;
		return 3;
	}
	catch (const NotFound& e) {
		std::cerr << "error: " << e.what() << std::endl;
		return 4;
	}
	catch (const std::exception& e) {
		std::cerr << "error: " << e.what() << std::endl;
		return 2;
	}
}
