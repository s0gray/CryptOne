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

#include "Process.h"

#ifdef WIN32
	#include <windows.h>
#else
	#include <spawn.h>
	#include <sys/wait.h>
	extern char** environ;
#endif

#ifdef WIN32
namespace {
	std::wstring toWide(const std::string& s) {
		if (s.empty()) return std::wstring();
		int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
		std::wstring w(n, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
		return w;
	}

	// quoting that CommandLineToArgvW / the MSVC runtime parse back to the same argument
	std::wstring quoteArg(const std::wstring& arg) {
		if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
			return arg;
		std::wstring out = L"\"";
		for (auto it = arg.begin();; ++it) {
			size_t backslashes = 0;
			while (it != arg.end() && *it == L'\\') { ++it; ++backslashes; }
			if (it == arg.end()) {
				out.append(backslashes * 2, L'\\');
				break;
			}
			if (*it == L'"') {
				out.append(backslashes * 2 + 1, L'\\');
				out.push_back(*it);
			}
			else {
				out.append(backslashes, L'\\');
				out.push_back(*it);
			}
		}
		out.push_back(L'"');
		return out;
	}
}

int Process::run(const std::vector<std::string>& args) {
	if (args.empty())
		return -1;

	std::wstring cmdLine;
	for (size_t i = 0; i < args.size(); i++) {
		if (i) cmdLine.push_back(L' ');
		cmdLine += quoteArg(toWide(args[i]));
	}

	STARTUPINFOW si = { sizeof(STARTUPINFOW) };
	PROCESS_INFORMATION pi = { 0 };
	if (!CreateProcessW(nullptr, &cmdLine[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
		return -1;

	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD code = (DWORD)-1;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return (int)code;
}
#else
int Process::run(const std::vector<std::string>& args) {
	if (args.empty())
		return -1;

	std::vector<char*> argv;
	for (const std::string& a : args)
		argv.push_back(const_cast<char*>(a.c_str()));
	argv.push_back(nullptr);

	pid_t pid;
	if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
		return -1;

	int status = 0;
	if (waitpid(pid, &status, 0) < 0)
		return -1;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
#endif
