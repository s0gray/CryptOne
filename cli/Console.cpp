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

#include "Console.h"

#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace console {

#ifdef _WIN32

static std::string toUtf8(const wchar_t* w) {
	const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
	std::string s(n > 0 ? n - 1 : 0, '\0');
	if (n > 1)
		WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
	return s;
}

std::vector<std::string> utf8Args(int, char**) {
	int n = 0;
	wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n);
	std::vector<std::string> args;
	for (int i = 0; i < n; i++)
		args.push_back(toUtf8(w[i]));
	LocalFree(w);
	return args;
}

void setup() {
	SetConsoleOutputCP(CP_UTF8);
}

std::string readPassword(const std::string& prompt) {
	std::cerr << prompt << std::flush;
	HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode = 0;
	const bool console = GetConsoleMode(h, &mode) != 0;
	if (console)
		SetConsoleMode(h, mode & ~ENABLE_ECHO_INPUT);
	std::wstring line;
	if (console) {
		wchar_t buf[512];
		DWORD read = 0;
		if (ReadConsoleW(h, buf, 511, &read, nullptr)) {
			line.assign(buf, read);
			SecureZeroMemory(buf, sizeof(buf));
		}
		SetConsoleMode(h, mode);
		while (!line.empty() && (line.back() == L'\n' || line.back() == L'\r'))
			line.pop_back();
		std::cerr << std::endl;
		std::string s = toUtf8(line.c_str());
		SecureZeroMemory(&line[0], line.size() * sizeof(wchar_t));
		return s;
	}
	std::string s;
	std::getline(std::cin, s);
	if (!s.empty() && s.back() == '\r')
		s.pop_back();
	return s;
}

#else

std::vector<std::string> utf8Args(int argc, char** argv) {
	return std::vector<std::string>(argv, argv + argc);
}

void setup() {}

std::string readPassword(const std::string& prompt) {
	std::cerr << prompt << std::flush;
	termios old{};
	const bool tty = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old) == 0;
	if (tty) {
		termios noEcho = old;
		noEcho.c_lflag &= ~static_cast<tcflag_t>(ECHO);
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &noEcho);
	}
	std::string s;
	std::getline(std::cin, s);
	if (tty) {
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
		std::cerr << std::endl;
	}
	return s;
}

#endif

} // namespace console
