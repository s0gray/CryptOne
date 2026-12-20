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

#include <stdexcept>
#include <string>

namespace cryptone {

// Any failure of the vault core. The message is meant for the user.
class Error : public std::runtime_error {
public:
	using std::runtime_error::runtime_error;
};

// Wrong password or key file, or data whose MAC does not verify.
class AuthError : public Error {
public:
	using Error::Error;
};

// A path, slot, backend or blob that does not exist.
class NotFound : public Error {
public:
	using Error::Error;
};

} // namespace cryptone
