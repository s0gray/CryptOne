
# CryptOne

Simple command line tool for folder encryption/decryption and uploading/downloading to cloud.
Generation of private key on external storage (USB stick)

Supported OS: Windows and Linux

Supported Cloud: Apple iCloud, Google Drive, Microsoft One Drive


# Quick start

1. Create 'CryptOne.ini' file (see example below) in some folder
2. Create subfolder which you want to put encrypted to clouds
3. Insert USB stick
4. Generate key:  _CryptOne generate-key_
5. Encrypt folder to file: _CryptOne encrypt subfolder_
6. Upload encrypted archive to cloud #0  _CryptOne up 0_
7. Upload encrypted archive to cloud #1 _CryptOne up 1_
8. Later download archive from file from cloud #0 by _CryptOne down 0_
9. Decrypt file (having USB stick in) _CryptOne decrypt_


## Example config file _CryptOne.ini_ ##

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

CryptOne is a cross-platform C++17 console tool (Windows, Linux, macOS), built with CMake.
It needs [libsodium](https://github.com/jedisct1/libsodium) and the `tar` command (built into Windows 10 and later).

### Linux ###

```
sudo apt-get install cmake pkg-config libsodium-dev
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
vcpkg install libsodium:x64-windows
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg root>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
ctest --test-dir build -C Release
```

Visual Studio can also open the folder directly as a CMake project.

## Key file ##

Since 1.1.0 the key on the USB stick is protected with Argon2id, and a wrong password is reported instead of producing a wrong key.
Key files made by 1.0.x still work. Run `CryptOne upgrade-key` once to re-protect an old key file; the key itself does not change, so existing encrypted archives stay readable. The old file is kept next to it as `key0001.ekey.v1.bak`.
