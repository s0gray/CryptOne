# CryptOne: using `cryptone`

`cryptone` is a console tool. It encrypts files and folders and stores encrypted copies on several "backends": a USB disk, a network share, or the sync folder of a cloud (iCloud Drive, Google Drive, OneDrive).

## How files reach another machine

`cryptone` itself sends nothing over the network: there is no rsync and no server of its own. It only writes encrypted files into an ordinary folder. If that folder is a cloud sync folder, the cloud's own client (iCloud, Google Drive, OneDrive) uploads it, and the same client downloads it on the second machine. There, `cryptone` opens the vault from that folder with the password and decrypts the files.

```
machine 1: cryptone add  ->  ~/iCloudDrive/CryptOne/<id>/...  (ciphertext only)
                                   | the iCloud client syncs it
machine 2: cryptone open ~/iCloudDrive  ->  cryptone get ...
```

A USB disk works the same way, except that you carry the disk to the other machine yourself.

Only opaque blobs reach the cloud: no file names, no folder structure, no contents.

## Building

Linux:
```
sudo apt-get install cmake pkg-config libsodium-dev libsqlite3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
sudo cmake --install build        # installs cryptone into /usr/local/bin
```
macOS: `brew install cmake pkg-config libsodium`, then the same.
Windows: see Building in the README (Visual Studio + vcpkg).

## Machine 1: create a vault

```
cryptone init                                 # asks for a new password twice
cryptone backend add icloud ~/iCloudDrive     # a cloud sync folder
cryptone backend add usb /media/usb           # a second place for copies
cryptone backend ls                           # reachable? how much space?
```

Cloud folder paths (examples):
- iCloud Drive: macOS `~/Library/Mobile Documents/com~apple~CloudDocs`, Windows `C:\Users\<name>\iCloudDrive`
- Google Drive: Windows `G:\My Drive`, macOS `~/Library/CloudStorage/GoogleDrive-<email>/My Drive`
- OneDrive: Windows `C:\Users\<name>\OneDrive`, macOS `~/Library/CloudStorage/OneDrive-Personal`

The vault is stored in a subfolder `CryptOne/<vault id>` of the folder you give.

## Working with files

```
cryptone add ~/Documents/taxes /taxes         # encrypt a folder into the vault
cryptone add ~/photo.jpg /photos              # into /photos if it is a folder
cryptone ls / -r                              # what is in the vault
cryptone get /taxes/2026.pdf ~/Desktop        # decrypt one file
cryptone get /taxes ~/restore                 # decrypt a whole folder
cryptone rm /taxes/old -r                     # remove (also from the backends)
cryptone mkdir /archive
```

`get` does not overwrite existing files unless you add `--force`.

## How many copies to keep

```
cryptone replicas /taxes 3        # for the folder and everything in it
cryptone replicas /taxes inherit  # take the value from the parent again
```

The default is 2 copies (set with `cryptone init --replicas N`). In `ls`, `r2` means "2 copies wanted", `r2*` means the value is inherited, and `[1 of 2 copies]` means there are fewer copies than wanted. Each copy goes to a different backend, so 2 copies need 2 backends.

## Machine 2: open the same vault

Wait until the cloud client has downloaded the folder, then:

```
cryptone open ~/iCloudDrive --name icloud     # asks for the password
cryptone ls / -r
cryptone get /taxes ~/restore
```

If other backends of the vault are reachable on this machine, add them too with the same folder: `cryptone backend add usb /media/usb`. Files are then read from whichever has a good copy.

Every command checks the backends for a newer catalog (for example after files were added on machine 1) and picks it up.

## Password and USB key file

```
cryptone slot add-keyfile /media/usb/cryptone.key   # creates the key file
cryptone --keyfile /media/usb/cryptone.key ls      # unlock with the key file
cryptone slot add-password --label backup           # one more password
cryptone slot ls
cryptone slot rm <slot id>
```

Any slot opens the vault. Adding or removing a slot does not re-encrypt data. The last slot cannot be removed.

If every password and key file is lost, the data cannot be recovered.

For scripts the password can come from `CRYPTONE_PASSWORD` (and a new password from `CRYPTONE_NEW_PASSWORD`).

## Where things are

- Local vault: `~/.cryptone` (or `--vault DIR`, or `$CRYPTONE_VAULT`). It holds the header with key slots, the encrypted catalog and this machine's list of backends.
- In each backend: `CryptOne/<id>/vault.c1h` (key slots), `catalog.c1c` (encrypted catalog), `blobs/` (encrypted pieces of files, up to 8 MiB each).

## Limits of this version (phase 1)

- Only one machine should write at a time: if two machines make changes, the one that saved last wins.
- Adding a backend or raising `replicas` does not copy files that are already in the vault. The replicator in phase 2 will do that.
- Only the latest version of each file is kept.
- Every command asks for the password.
