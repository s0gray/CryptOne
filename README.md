# CryptOne

Encrypted vault for your files that keeps copies on several clouds and disks, so losing any one of them loses nothing.

* A tree of folders and files; each folder or file says how many copies to keep (`replicas`, inherited downwards).
* Backends: a USB disk, a network share, or the sync folder of iCloud Drive, Google Drive or OneDrive.
* Everything that reaches a backend is encrypted, file names and folder structure included.
* The vault opens with a password (Argon2id) or a key file on a USB stick; more ways to unlock can be added without re-encrypting data.

Works on Windows, Linux and macOS (C++17, console only for now).

## Vault quick start (`cryptone`, new in 2.0) ##

```
cryptone init                                   # asks for a new password
cryptone backend add icloud ~/Library/Mobile\ Documents/com~apple~CloudDocs
cryptone backend add usb /media/usb
cryptone add ~/Documents/taxes /taxes           # encrypt a folder into the vault
cryptone ls / -r
cryptone get /taxes/2026.pdf ~/Desktop          # decrypt a file out of it
cryptone rm /taxes/old -r
cryptone replicas /taxes 3                      # keep 3 copies of this folder
cryptone slot add-keyfile /media/usb/cryptone.key   # unlock with a USB key file too
```

On another computer, with the same cloud folder synced:

```
cryptone open ~/iCloudDrive                     # asks for the password
cryptone get /taxes ~/restore
```

`cryptone help` lists all commands. Guide in Russian: [docs/GUIDE.ru.md](docs/GUIDE.ru.md). The vault lives in `~/.cryptone` (or `--vault DIR`, `$CRYPTONE_VAULT`).

Current limits (phase 1): one writer at a time (the newest catalog wins); files already in the vault are not re-copied when you add a backend or raise `replicas` (the replicator comes in phase 2); one version per file.

### How it is stored ###

* A random 32-byte master key encrypts everything. Each key slot in `vault.c1h` holds the master key wrapped by one way of unlocking (password through Argon2id, or a key file), as in LUKS.
* The catalog (SQLite) lives only in memory; on disk and in backends it is an encrypted snapshot `catalog.c1c`.
* Files are split into blobs of up to 8 MiB, each encrypted with libsodium `secretstream` (XChaCha20-Poly1305) under its own key, and stored under a random id: `<folder>/CryptOne/<vault id>/blobs/xx/<id>.c1b`.
* Every backend gets a copy of the header and the catalog, so the vault opens from any single backend.

## Legacy tool (`CryptOne`, 1.x) ##

The original tool encrypts one folder into one archive and copies it to a cloud folder. It is still built as `CryptOne`.

### Quick start

1. Create 'CryptOne.ini' file (see example below) in some folder
2. Create subfolder which you want to put encrypted to clouds
3. Insert USB stick
4. Generate key:  _CryptOne generate-key_
5. Encrypt folder to file: _CryptOne encrypt subfolder_
6. Upload encrypted archive to cloud #0  _CryptOne up 0_
7. Upload encrypted archive to cloud #1 _CryptOne up 1_
8. Later download archive from file from cloud #0 by _CryptOne down 0_
9. Decrypt file (having USB stick in) _CryptOne decrypt_


### Example config file _CryptOne.ini_ ###

```text

# folders mapped to cloud storage
# to upload encrypted file

# iCloud folder
cloudFolder1=~\iCloudDrive

# Google Drive folder
cloudFolder2=G:\My Drive

# Microsoft OneDrive folder
cloudFolder3=~\OneDrive

# folder with private key
# normally should be USB folder
# if not set - automatically find removable drive
#keyFolder=d:\
```
## Building ##

CryptOne is built with CMake. It needs [libsodium](https://github.com/jedisct1/libsodium) and SQLite; the legacy tool also uses the `tar` command (built into Windows 10 and later).
`cmake --install build` installs `cryptone`; add `-DCRYPTONE_INSTALL_LEGACY=ON` to install the legacy `CryptOne` too.

### Linux ###

```
sudo apt-get install cmake pkg-config libsodium-dev libsqlite3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

### macOS ###

```
brew install cmake pkg-config libsodium
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

### Windows ###

With Visual Studio 2022 and [vcpkg](https://vcpkg.io):

```
vcpkg install libsodium:x64-windows sqlite3:x64-windows
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg root>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
ctest --test-dir build -C Release
```

Visual Studio can also open the folder directly as a CMake project.

### Legacy key file ###

Since 1.1.0 the key on the USB stick is protected with Argon2id, and a wrong password is reported instead of producing a wrong key.
Key files made by 1.0.x still work. Run `CryptOne upgrade-key` once to re-protect an old key file; the key itself does not change, so existing encrypted archives stay readable. The old file is kept next to it as `key0001.ekey.v1.bak`.
