# CryptOne: как пользоваться `cryptone`

`cryptone` — консольная утилита. Она шифрует файлы и папки и раскладывает зашифрованные копии по нескольким «бэкендам»: на USB-диск, сетевую папку или в папку синхронизации облака (iCloud Drive, Google Drive, OneDrive).

## Как файлы попадают на другую машину

Сам `cryptone` ничего не передаёт по сети: никакого rsync или своего сервера нет. Он только кладёт зашифрованные файлы в обычную папку. Если это папка облака, её загружает в облако родной клиент (iCloud, Google Drive, OneDrive), а на второй машине тот же клиент её скачивает. Дальше `cryptone` на второй машине открывает хранилище из этой папки по паролю и расшифровывает файлы.

```
машина 1: cryptone add  ->  ~/iCloudDrive/CryptOne/<id>/...  (только шифротекст)
                                   | клиент iCloud синхронизирует
машина 2: cryptone open ~/iCloudDrive  ->  cryptone get ...
```

С USB-диском всё так же, только «синхронизацию» вы делаете сами: переносите диск на другую машину.

В облако попадают только непрозрачные блобы. Имён файлов, структуры папок и содержимого там нет.

## Сборка

Linux:
```
sudo apt-get install cmake pkg-config libsodium-dev libsqlite3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
sudo cmake --install build        # ставит cryptone в /usr/local/bin
```
macOS: `brew install cmake pkg-config libsodium`, дальше так же.
Windows: см. раздел Building в README (Visual Studio + vcpkg).

## Машина 1: создать хранилище

```
cryptone init                                 # спросит новый пароль дважды
cryptone backend add icloud ~/iCloudDrive     # папка синхронизации облака
cryptone backend add usb /media/usb           # второе место для копий
cryptone backend ls                           # доступны ли и сколько места
```

Пути к папкам облаков (примеры):
- iCloud Drive: macOS `~/Library/Mobile Documents/com~apple~CloudDocs`, Windows `C:\Users\<имя>\iCloudDrive`
- Google Drive: Windows `G:\My Drive`, macOS `~/Library/CloudStorage/GoogleDrive-<почта>/My Drive`
- OneDrive: Windows `C:\Users\<имя>\OneDrive`, macOS `~/Library/CloudStorage/OneDrive-Personal`

Хранилище создаётся в подпапке `CryptOne/<id хранилища>` внутри указанной папки.

## Работа с файлами

```
cryptone add ~/Documents/taxes /taxes         # зашифровать папку в хранилище
cryptone add ~/photo.jpg /photos/             # файл в существующую папку
cryptone ls / -r                              # что лежит в хранилище
cryptone get /taxes/2026.pdf ~/Desktop        # расшифровать файл
cryptone get /taxes ~/restore                 # расшифровать папку целиком
cryptone rm /taxes/old -r                     # удалить (и копии в бэкендах)
cryptone mkdir /archive
```

`get` не перезаписывает существующие файлы, для этого есть `--force`.

## Сколько копий хранить

```
cryptone replicas /taxes 3        # для папки и всего, что внутри
cryptone replicas /taxes inherit  # снова брать значение от родителя
```

По умолчанию хранится 2 копии (задаётся `cryptone init --replicas N`). В `ls` пометка `r2` означает «нужно 2 копии», `r2*` — что значение унаследовано, а `[1 of 2 copies]` — что копий меньше, чем нужно. Каждая копия лежит на отдельном бэкенде, так что для двух копий нужны два бэкенда.

## Машина 2: открыть то же хранилище

Дождитесь, пока клиент облака скачает папку, затем:

```
cryptone open ~/iCloudDrive --name icloud     # спросит пароль
cryptone ls / -r
cryptone get /taxes ~/restore
```

Если на этой машине доступны и другие бэкенды хранилища, добавьте их тоже, указав ту же папку: `cryptone backend add usb /media/usb`. Тогда файлы будут читаться с любого из них.

Каждая команда проверяет, нет ли в бэкендах более нового каталога (например, если на машине 1 что-то добавили), и подхватывает его.

## Пароль и ключ на USB

```
cryptone slot add-keyfile /media/usb/cryptone.key   # создаст файл-ключ
cryptone --keyfile /media/usb/cryptone.key ls      # открыть ключом вместо пароля
cryptone slot add-password --label "запасной"       # ещё один пароль
cryptone slot ls
cryptone slot rm <id слота>
```

Хранилище открывается любым из слотов. Добавление или удаление слота не перешифровывает данные. Последний слот удалить нельзя.

Если потерять все пароли и файлы-ключи, данные восстановить невозможно.

Для скриптов пароль можно передать в `CRYPTONE_PASSWORD` (а новый пароль — в `CRYPTONE_NEW_PASSWORD`).

## Где что лежит

- Локальное хранилище: `~/.cryptone` (или `--vault ПАПКА`, или `$CRYPTONE_VAULT`). Там заголовок с ключевыми слотами, зашифрованный каталог и список бэкендов этой машины.
- В каждом бэкенде: `CryptOne/<id>/vault.c1h` (слоты), `catalog.c1c` (зашифрованный каталог), `blobs/` (зашифрованные куски файлов до 8 МБ).

## Ограничения текущей версии (фаза 1)

- Писать в хранилище одновременно может только одна машина: при правках на двух машинах останутся изменения той, что сохранила последней.
- Если добавить новый бэкенд или увеличить `replicas`, уже лежащие файлы сами не докопируются. Это сделает репликатор в фазе 2.
- Хранится только последняя версия каждого файла.
- Пароль спрашивается на каждую команду.
