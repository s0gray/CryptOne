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

#include "CryptOne.h"

#include "Log.h"
#include "FileTools.h"
#include "Tools.h"

#include "KeyFile.h"

#include <sodium.h>

#include <cstring>
#include <filesystem>
#include <iostream>

#ifdef WIN32
    #include <conio.h>
#else
    #include <unistd.h>
#endif

#define NONCE_SIZE      24


CryptOne::CryptOne() {    
    mExternalStoragePresent = false;

}

CryptOne::~CryptOne() {
}

RetCode CryptOne::initialize() {
    ASSERTME(cryptoGate.selfTest() );

    RetCode ret = loadConfig(); // not mandatory
    RetCode ret1 = eFatal;
    if (ret == eOk) {
        LOGGER("Loaded config file");
        ret1 = configFile.getValue(KEY_FOLDER_KEY, mKeyFolder);
        configFile.getCloudFolders(mCloudFolders);

        for(size_t i = 0; i< mCloudFolders.size(); i++) {
           LOGGER("Configured cloud folder: [%u] [%s]", i, mCloudFolders.at(i).c_str() ); //it->c_str());
        }
    }
    else {
        LOGGER("Not loaded config file");
    }

    if (ret1 == eOk) {
        mKeyFolder = Tools::decodeFolder(mKeyFolder);
        mExternalStoragePresent = FileTools::isFolderPresent(mKeyFolder.c_str());
        if (!mExternalStoragePresent) {
            LOGGER("Configured keyFolder [%s] not found", mKeyFolder.c_str());
        }
    }
    else {
        // keyFolder was not found in config file or config file was not loaded at all
        RetCode ret2 = FileTools::getKeyFolder(mKeyFolder);
        if (ret2 == eNotFound) {
            LOGGER("No removable drives found..");
            mExternalStoragePresent = false;

            //return ret2;
        }
        else {
            mExternalStoragePresent = true;
        }
    }
    LOGGER("Using keyFolder: [%s] ExternalStoragePresent : %u" , mKeyFolder.c_str(), mExternalStoragePresent);
    return eOk;
}

RetCode CryptOne::loadConfig() {
    return (configFile.load() == 0) ? eOk : eFatal;
}

RetCode CryptOne::loadConfig(const char* folder) {
    return (configFile.load(folder) == 0) ? eOk : eFatal;
}

// load, ask password, decrypt
RetCode CryptOne::loadEncryptedKeyFromFile(const std::string& fileName, std::string& key) {
    std::string fileData;
    RetCode ret = FileTools::loadFileA(fileName, fileData);
    if (ret != eOk) {
        LOGGER("Can not load encrypted key from file [%s]", fileName.c_str());
        return ret;
    }

    std::string password = enterPassword("Please enter password for encryption of key: ");
    bool isLegacy = false;
    ret = KeyFile::unwrap(fileData, password, key, isLegacy);
    sodium_memzero(&password[0], password.size());
    if (ret == eBadArg) {
        LOGGER("Wrong password or damaged key file [%s]", fileName.c_str());
        return ret;
    }
    if (ret != eOk) {
        LOGGER("Unsupported or damaged key file [%s]", fileName.c_str());
        return ret;
    }
    if (isLegacy) {
        LOGGER("Key file uses the old weak password format. Run 'CryptOne upgrade-key' to protect it with Argon2id.");
    }
    return eOk;
}



std::string CryptOne::getKeyFilePath(const std::string& fileName) const {
    if (mKeyFolder.empty())
        return fileName;
    return (std::filesystem::path(mKeyFolder) / fileName).string();
}

/**
*   Generates a random secret key and stores it on the key folder,
*   protected by a password (see KeyFile.h for the format)
*/
RetCode CryptOne::generateKeyWithPass(const std::string& fileName) {
    const std::string outputFileName = getKeyFilePath(fileName);
    if (FileTools::isFilePresent(outputFileName)) {
        LOGGER("Key file [%s] already exists, not overwriting it", outputFileName.c_str());
        return eFatal;
    }

    std::string secret;
    ASSERTME(cryptoGate.generateSecretKey(secret));

    std::string password1 = enterPassword("Please enter password for encryption of the key: ");
    std::string password2 = enterPassword("For safety please re-enter password for encryption of the key: ");
    if (password1.compare(password2) != 0) {
        std::cout << "Passwords are different.. exiting" << std::endl;
        return eFatal;
    }

    std::string output;
    RetCode ret = KeyFile::wrap(secret, password1, output);
    sodium_memzero(&secret[0], secret.size());
    sodium_memzero(&password1[0], password1.size());
    sodium_memzero(&password2[0], password2.size());
    if (ret != eOk) {
        LOGGER("Can not protect key with password");
        return ret;
    }

    ret = FileTools::writeFileA(outputFileName, output);
    if (ret == eOk) {
        LOGGER("Written key to [%s]", outputFileName.c_str());
    }
    else {
        LOGGER("Can not write key to [%s]", outputFileName.c_str());
    }
    return ret;
}

/**
*   Re-protects an existing key file with the current format (Argon2id).
*   The secret key itself does not change, so existing encrypted data stays readable.
*/
RetCode CryptOne::upgradeKeyFile(const std::string& fileName) {
    const std::string path = getKeyFilePath(fileName);
    std::string fileData;
    if (FileTools::loadFileA(path, fileData) != eOk) {
        LOGGER("Can not load key file [%s]", path.c_str());
        return eNotFound;
    }

    std::string password = enterPassword("Please enter current password of the key: ");
    std::string secret;
    bool isLegacy = false;
    RetCode ret = KeyFile::unwrap(fileData, password, secret, isLegacy);
    if (ret != eOk) {
        LOGGER("Wrong password or damaged key file [%s]", path.c_str());
        return ret;
    }
    if (!isLegacy) {
        LOGGER("Key file [%s] already uses the current format", path.c_str());
        return eOk;
    }

    std::string output;
    ret = KeyFile::wrap(secret, password, output);
    sodium_memzero(&secret[0], secret.size());
    sodium_memzero(&password[0], password.size());
    ASSERTME(ret);

    const std::string backup = path + ".v1.bak";
    ASSERTME(FileTools::writeFileA(backup, fileData));
    ASSERTME(FileTools::writeFileA(path, output));
    LOGGER("Key file upgraded. Old file kept as [%s]; delete it once you have checked that decryption works.", backup.c_str());
    return eOk;
}


RetCode CryptOne::generateKey(const char* outputFileName) {
    std::string secret;
    ASSERTME(cryptoGate.generateSecretKey(secret));
    ASSERTME( FileTools::writeFileA(outputFileName, secret));

    return eOk;
}

RetCode CryptOne::encryptFileWithPassKey(
                                        const std::string& inputFile, 
                                        const std::string& keyFileName, 
                                        const std::string& outputFileName) {
    std::string plain;

    ASSERTME(FileTools::loadFileA(inputFile, plain));
    LOGGER("Loaded %u kBytes from [%s]", plain.size() / 1024, inputFile.c_str());

    std::string keyFile = getKeyFilePath(keyFileName);
    std::string plainKey;
    ASSERTME( loadEncryptedKeyFromFile(keyFile, plainKey));

    size_t encryptedSize = plain.size() + 64;
    std::string encrypted;

    CryptHeader header;
    header.plainDataSize = plain.size();
    std::string nonce;

    ASSERTME(cryptoGate.encryptDataSymmetric(plain, encrypted, nonce, plainKey) );
    memcpy(header.nonce, nonce.c_str(), nonce.size());

    std::string outFileData;
    outFileData.assign((const char*)&header, sizeof(header));
    outFileData += encrypted;

    ASSERTME(FileTools::writeFileA(outputFileName, outFileData) );
    LOGGER("Stored %u kBytes to [%s]", outFileData.size() / 1024, outputFileName.c_str());
    return eOk;
}


RetCode CryptOne::encryptFile(const char* inputFile, const char* keyFile, const char* outputFileName) {
    std::string data;
    ASSERTME(FileTools::loadFileA(inputFile, data) );
 //   LOGGER("Loaded %u bytes from [%s]", data.size(), inputFile);

    std::string secret;
    ASSERTME(FileTools::loadFileA(keyFile, secret) );

    std::string encrypted, nonce;
    ASSERTME(cryptoGate.encryptDataSymmetric(data, encrypted, nonce, secret) );

    CryptHeader header;
    header.plainDataSize = data.size();
    memcpy(&header.nonce, nonce.c_str(), NONCE_SIZE);

    std::string outFileData;
    outFileData.assign((const char*)&header, sizeof(header));
    outFileData += encrypted;

    ASSERTME(FileTools::writeFileA(outputFileName, outFileData));

 //   LOGGER("Stored %u bytes to [%s]", outFileData.size(), outputFileName);
    return eOk;
}

RetCode CryptOne::decryptFileWithPassKey(const std::string& inputFile,
                                const std::string& keyFile, 
                                const std::string& outputFileName) {

  //  LOGGER("[%s] [%s] [%s]", inputFile.c_str(), keyFile.c_str(), outputFileName.c_str());

    std::string data;
    ASSERTME(FileTools::loadFileA(inputFile, data) );
 //   LOGGER("Loaded %u bytes from [%s]", data.size(), inputFile.c_str());

    if (data.size() < sizeof(CryptHeader)) {
        LOGGER("Too small input file");// , data.size());
        return eBadFile;
    }
    std::string plainKey;
    ASSERTME( loadEncryptedKeyFromFile(getKeyFilePath(keyFile), plainKey) );

    CryptHeader* header = (CryptHeader*)data.c_str();
    const byte* encrypted = (const byte*)data.c_str() + sizeof(CryptHeader);
    size_t encryptedSize = data.size() - sizeof(CryptHeader);

    std::string decrypted;
    size_t decryptedSize = header->plainDataSize;

    ASSERTME(cryptoGate.decryptDataSymmetric(decrypted,
        std::string((const char*)encrypted, encryptedSize),
        std::string((const char*)header->nonce, NONCE_SIZE),
        plainKey,
        decryptedSize));

    ASSERTME(FileTools::writeFileA(outputFileName, decrypted));

    return eOk;
}

RetCode  CryptOne::decryptFile(const char* inputFile, const char* keyFile, const char* outputFileName) {
    std::string data;
    ASSERTME(FileTools::loadFileA(inputFile, data) );

 //   LOGGER("Loaded %u bytes from [%s]", data.size(), inputFile);

    if (data.size() < sizeof(CryptHeader)) {
        LOGGER("Too small input file");
        return eBadFile;
    }

    std::string secret;
    ASSERTME(FileTools::loadFileA(keyFile, secret) );

    CryptHeader* header = (CryptHeader*)data.c_str();
    const byte* encrypted = (const byte*)data.c_str() + sizeof(CryptHeader);
    size_t encryptedSize = data.size() - sizeof(CryptHeader);

    std::string decrypted;
    size_t decryptedSize = header->plainDataSize;

    ASSERTME(cryptoGate.decryptDataSymmetric(decrypted,
                std::string((const char*)encrypted, encryptedSize),
                std::string((const char*)header->nonce, NONCE_SIZE),
                secret,
                decryptedSize
    ));

    ASSERTME(FileTools::writeFileA(outputFileName, decrypted));
    return eOk;
}

std::string CryptOne::enterPassword(const char* promt) {
#ifdef WIN32
    std::cout << promt;
    std::string pass = "";
    char ch;
    ch = GETCH();
    while (ch != 13) {//character 13 is enter
        pass.push_back(ch);
        std::cout << '*';
        ch = GETCH();
    }
    std::cout << "\n";
    return pass;
#else
    char* password = getpass(promt);
    return password;
#endif
}

 std::string CryptOne::getCloudFolder(int index) {     
     if (index<0 || index >= mCloudFolders.size())
         return "";

     return mCloudFolders.at(index);
}
