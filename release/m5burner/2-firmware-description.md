**Bruce Pocket** turns the M5Stack Cardputer ADV into a pocket music player, notebook and file manager, and keeps the Bruce toolkit for Wi-Fi, BLE, IR and more. It is an unofficial fork of [Bruce](https://github.com/BruceDevices/firmware) 1.17.

## Features

**Music**
- Plays MP3 files from `/music` and its subfolders on the microSD card
- Made for large libraries: the track list is stored on the card, not in RAM
- In order, shuffle without repeats, repeat one, search by name
- Remembers the track, position and volume
- Pocket mode: after 15 seconds the screen turns off and the keys lock. The G0 button still works: 1 click play/pause, 2 clicks next, hold 1 second for previous

**Files**
- Copy, move, rename and delete files and folders, with delete confirmation
- Viewer for `.txt` and `.md`

**Notes**
- Write and edit `.txt` notes on the keyboard, saved in `/notes`
- English and Cyrillic input (Opt switches the layout)

**Phone**
- Scan the QR code on the screen to open the web page, over your Wi-Fi or the device's own hotspot
- Upload many files at once with progress, download, edit notes, control the screen remotely

## Getting started

1. Insert a FAT32 microSD card.
2. Open **Phone**, scan the QR code and upload MP3 files to the Music folder.
3. Open **Music** and press Space. H shows all keys.

Player: `Space` play/pause, `,` `/` previous/next, `;` `.` volume, `M` mode, `L` library, `Fn+Space` lock/unlock.

Web login without the QR code: `admin` / `bruce`. Please change it on the System tab.

## Good to know

- Removed to free up space: NRF24, LoRa, Ethernet, GPS and RFID.
- Wi-Fi, the web page and Bluetooth turn off when the player starts.
- Use the wireless tools only on your own devices or with permission.

License: AGPL-3.0. Source code: https://github.com/vadymzelenko/firmware-m5stack-adv/tree/claude/upbeat-rubin-go6kms
