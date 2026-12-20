## Main changes
- Current API: 88.39
- Apps: Build tag (**19dec2026p2**) - **Check out more Apps updates and fixes by following** [this link](https://github.com/xMasterX/all-the-plugins/commits/dev)
- GUI: Add reusable `WheelInput` big-digit numeric picker module to firmware API
- SubGHz: Add manual frequency entry in Read Config (Debug) and frequency/modulation editing in Signal Settings
- SubGHz: Add **PPA** protocol with Add Manually support (56-bit dynamic)
- SubGHz: Add Manually: add **KL: Pecinin**, **KL: Rosh** and **KL: Rossi** (moved to Gate Openers in the supported systems list)
- SubGHz: Add Manually: **Security+2.0** no longer reports success when the key could not be created
- SubGHz: Add Manually: key generators no longer crash if the protocol transmitter can't be created, and no longer leave a freed transmitter behind (by @kwaadrat | PR #1251 | Fixes #1160)
- NFC: Stop Opal, Myki and ITSO parsers crashing on a DESFire file that was not read (#1255) (by @Endika | PR #1255)
- NFC: Stop the SmartRider parser crashing on a concession type it has no name for (by @Endika | PR #1256)
- NFC: Stop the NDEF parser crashing on a SLIX card with no data to read (by @Endika | PR #1260)
- SubGHz: Fix Signal Settings plugin failing to load ("Settings plugin is missing or outdated") by exporting `subghz_save_to_file` in the SubGHz app API
- NFC: **Fix "Lost the tag!" during MIFARE Classic reads when the card only recovers after being lifted** (by @mishamyte | PR #1257)
- NFC: **Fix "Don't move" lasting ~8 s on MIFARE Classic reads, and Bip cards never reaching their parser's read** (by @mishamyte | PR #1258)
- NFC: **Speed up MIFARE Classic reads when a key is wrong: a rejected key is tried once per sector, not on every block** (by @mishamyte | PR #1261 | Closes #1259)
- Desktop: **Free 12 KB of flash by loading the level-up animations from the SD card** (by @mishamyte | PR #1263 | Closes #1262)
- Desktop: **Consolidated Quick Settings panel on Up** - replaces the old lock menu with a single screen featuring direct Brightness and Volume sliders alongside `BT`, `Dummy`, `Vibro`, `Mute`, `Left`/`Right` hand, and `Stealth` toggles (by @ANTONiO-eagle | PR #1225)
- NFC: **Fix MIFARE Classic emulation reads failing on the first try: encrypted replies are no longer cut short** (by @mishamyte | PR #1269 | Fixes #1267)
- NFC: **Save emulation sessions as Proxmark3 `.trace` files, including the reader frames the card leaves unanswered (HALT or REQA to a halted card, 40(7) probes)** (NFC > Debug > Emu Trace, while Debug is on) (by @mishamyte | PR #1266, #1274, #1277 | Closes #1265, #1273, #1276)
- NFC: **Fix card emulation not being heard by some readers on some Flippers: softer load modulation** (by @mishamyte | PR #1272 | Fixes #1270)
- NFC: **Fix FeliCa emulation leaving the NFC chip on factory defaults until reboot** (by @mishamyte | PR #1272 | Fixes #1271)
- NFC: **Fix `loader close` rebooting the Flipper while NFC emulates, reads a card or extracts MFC keys** (by @mishamyte | PR #1287 | Fixes #1268)
- BLE: Export GATT client procedures to apps (by @jgalea | PR #1228)
- CLI: **Fix the USB link taking nothing more until a replug when a host sends data while DTR is low** (by @mishamyte | PR #1284)
- NFC: **MIFARE Classic emulation saves MFKey nonces for the plain auths a reader makes with keys the dump lacks** (to .mfkey32.log when emulation stops; MFKey needs two tries per key); a companion app can ask over RPC (DataExchange "mfc_emulation_log") for an emulation's nonces, and how many of the reader's auths each sector key passed, failed or failed nested, in .mfc_emulation.log instead (by @mishamyte | PR #1285)
- NFC: **A companion app can follow a MIFARE Classic emulation's reader auths as they happen, and read the UID, ATQA and SAK of a card held to the Flipper, over RPC** (DataExchange "mfc_emulation_live" and "read_uid") (by @mishamyte | PR #1285)
- NFC: **MIFARE Classic emulation can send weak, static or static encrypted nonces** (NFC > Settings > MFC PRNG; Hard stays the default) (by @mishamyte | PR #1286)
- NFC: **A non-default MFC PRNG also shows in Extract MFC Keys and in emulation a mobile or companion app starts**, so a forgotten setting is not mistaken for the card (by @mishamyte | PR #1288)
- Apps: **Fix `loader close` rebooting the Flipper, leaving hardware on or losing a setting in LF RFID, Infrared, Remote Analyzer, Sub-GHz, Sub-GHz Remote, GPIO, iButton, T5577, SIM800 and Bluetooth Remote**; `scene_manager_stop()` now empties the scene stack, so apps can also call it after `view_dispatcher_run()` (by @mishamyte | PR #1290 | Fixes #1289)
- SubGHz: Fix **Nero Radio** 56-bit static encoder timings (`4800` baud `208/416 us`, `6 ms` gap, `6` repeats)
- SubGHz: Restore configured Read frequency and modulation when returning from signal info screen
- SubGHz: Show signal number before received time in Read list (`1. 15:00:01`)
- SubGHz: Switch between Read list signals with Up/Down in signal info screen
- SubGHz: Add **Holtek HT6P20B** 28-bit static protocol (also covers PPA Static) with custom buttons and Add Manually support
- SubGHz: Show serial and button (`Sn/Btn`) instead of raw key for dynamic protocols and **CAME TWEE** in Read list (with `..` cutoff, `Received at` timestamp, and CAME TWEE burst deduplication)
- System: Detailed file naming now follows System > Date Format (`DD_MM_YYYY`, `MM_DD_YYYY`, `YYYY_MM_DD`)
- SubGHz: Add Manually now uses the protocol name prefix when Protocol Names is enabled
- BadUSB: `DUCKY_LANG` now supports case-insensitive short layout aliases (`us`, `uk`, `de`, `fr`, `es`, `it`, `jp`, etc.), errors on invalid/missing layouts instead of falling back to `en-US`, and no longer rejects non-ASCII `STRING` lines
- SubGHz: **Nero Radio** static 56/57-bit: add CRC-16 support, hold-counter simulation while held, custom/editable buttons, and Add Manually (`434.42 AM650`)
- SIM800: When launched from Favorites/Archive, hide Edit and exit immediately on Back; always show text/preset choice for SMS, and lower entry signal bars by 2px
- SubGHz: Fix **Dickert MAHS** key/bit display, enforce 36-bit frames (fixing send error and false positives), and improve receive timing tolerance
- SubGHz: **CAME TWEE**: improve decoding and TX behavior, show channel code, add button editing and custom buttons
- Furi, SubGHz: **Free 11 KB of flash with no feature removed: shorter `furi_check` and log calls, shared Sub-GHz 64-bit field helpers** (by @mishamyte | PR #1294)
- NFC: **Emulation sends the SAK the card sent at cascade level 1 of a 7-byte UID: `24` for DESFire, `04` for DESFire Light and NTAG 424 DNA**, recorded when reading and saved as `SAK CL1` in the `.nfc` file (by @mishamyte | PR #1297)
- Settings: **Main Menu settings: reorder and hide menu items, add external `.fap` apps with a choice of icon rendering, choose the menu style (moved from Desktop); long names scroll in the default menu** (by @xMasterX & @mishamyte | PR #1296)
- HID: **Mouse Jiggler can stop itself after 15 min to 12 h, with the time left on screen** (Up/Down while stopped; Off by default) (by @kwaadrat & @mishamyte | PR #1283)
- NFC: **Fix MIFARE Classic emulation failing IronLogic readers with OTP 1 on and ZERO off** (by @mishamyte | PR #1298)
- NFC: **Fix MIFARE Ultralight and NTAG emulation still answering REQA after a reader halts it; only WUPA wakes it, as on a real card** (by @mishamyte | PR #1299 | Fixes #1275)
- NFC: **Fix ISO14443-4A, DESFire, NTAG 4xx, MIFARE Plus and Type 4 Tag emulation still answering REQA after a reader halts or deselects it; only WUPA wakes it** (by @mishamyte | PR #1304 | Fixes #1300)
- NFC: **Fix a crash when a reader sends AUTHENTICATE with a non-zero argument to an emulated MIFARE Ultralight or NTAG** (by @mishamyte | PR #1304 | Fixes #1302)
- NFC: **MIFARE Ultralight C and AES emulation now NAK an AUTHENTICATE with the wrong key, as a real card does** (by @mishamyte | PR #1304 | Fixes #1303)
- NFC: **ISO14443-A and FeliCa emulation no longer miss a field drop during a reply, which kept the card's session into the next field** (by @mishamyte | PR #1304 | Fixes #1301)
- NFC: **Emulation ignores a reader frame it failed to read instead of handling the previous frame again** (by @mishamyte | PR #1304 | Fixes #1278)
- NFC: **Fix ISO14443-3A emulation still answering REQA after a reader halts it; only WUPA wakes it** (by @mishamyte | PR #1309 | Fixes #1305)
- NFC: **MIFARE Ultralight AES emulation picks the AUTHENTICATE key by its key number instead of always using DataProtKey**; OriginalityKey always fails, as no dump holds it (by @mishamyte | PR #1310 | Fixes #1306)
- NFC: **Fix ISO14443-A emulation treating a reply over ~117 bytes as a failed TX, which left it out of Emu Trace** (by @mishamyte | PR #1313 | Fixes #1307)
- NFC: **Fix a 64-page FAST_READ crashing NTAG215/216 and NTAG I2C emulation** (by @mishamyte | PR #1313 | Fixes #1312)
- SubGHz: Fix KeeLoq showing a wrong or empty manufacturer name after a KeeLoq key was freed (by @marco8154 | PR #1291)
- iButton: **Fix some RW1990.1 blanks never getting written: Write ID stayed on "Writing ID" when the blank reset mid-write** (by @mishamyte | PR #1314 | Fixes #1143)
## Other changes
- NFC: **RPC exit answers once emulation has saved its files (the shadow and .mfc_emulation.log), so a companion app can read them right after** (by @mishamyte | PR #1285)
- OFW: NFC: emit genuine-NXP CL1 SAK `0x24` for 7-byte UID DESFire tag emulation
- OFW: NFC CLI: stop pending `raw -k` poller before `field` takes the HAL, preventing a reboot
- OFW: CLI: reset cursor position after submitting a whitespace-only line
- OFW: FuriHal: RTC: keep the running second on boot instead of resetting it
- OFW: FatFs: store `seconds / 2` in `get_fattime()` to fix SD card file modification timestamps
- OFW: LFRFID: add `PyramidExt` protocol for non-26-bit Pyramid cards
- OFW: SubGHz: reject BinRAW signals that do not fit the upload buffer instead of crashing
<br><br>

----

[-> How to install firmware](https://github.com/DarkFlippers/unleashed-firmware/blob/dev/documentation/HowToInstall.md)

[-> Unleashed FW Web Installer](https://web.unleashedflip.com)

## Please support development of the project

| Service                                                                                                                                                                                        | Remark                    | QR Code                                                                                                                                                                                                                             | Link/Wallet                                                                                       |
|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------|
| <img src="https://cdn.simpleicons.org/patreon/dark/white" alt="Patreon" width="14"/> **Patreon**                                                                                               |                           | <div align="center"><a href="https://github.com/user-attachments/assets/a88a90a5-28c3-40b4-864a-0c0b79494a42"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | [patreon.com/mmxdev](https://patreon.com/mmxdev)                                                  |
| <img src="https://cdn.simpleicons.org/boosty" alt="Boosty" width="14"/> **Boosty**                                                                                                             | patreon alternative       | <div align="center"><a href="https://github.com/user-attachments/assets/893c0760-f738-42c1-acaa-916019a7bdf8"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | [boosty.to/mmxdev](https://boosty.to/mmxdev)                                                      |
| <img src="https://gist.githubusercontent.com/m-xim/255a3ef36c886dec144a58864608084c/raw/71da807b4abbd1582e511c9ea30fad27f78d642a/cloudtips_icon.svg" alt="Cloudtips" width="14"/> CloudTips    | only RU payments accepted | <div align="center"><a href="https://github.com/user-attachments/assets/5de31d6a-ef24-4d30-bd8e-c06af815332a"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | [pay.cloudtips.ru/p/7b3e9d65](https://pay.cloudtips.ru/p/7b3e9d65)                                |
| <img src="https://raw.githubusercontent.com/gist/PonomareVlad/55c8708f11702b4df629ae61129a9895/raw/1657350724dab66f2ad68ea034c480a2df2a1dfd/YooMoney.svg" alt="YooMoney" width="14"/> YooMoney | only RU payments accepted | <div align="center"><a href="https://github.com/user-attachments/assets/33454f79-074b-4349-b453-f94fdadc3c68"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | [yoomoney.ru/fundraise/XA49mgQLPA0.221209](https://yoomoney.ru/fundraise/XA49mgQLPA0.221209)      |
| <img src="https://cdn.simpleicons.org/tether" alt="USDT" width="14"/> USDT                                                                                                                     | TRC20                     | <div align="center"><a href="https://github.com/user-attachments/assets/0500498d-18ed-412d-a1a4-8a66d0b6f057"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `TSXcitMSnWXUFqiUfEXrTVpVewXy2cYhrs`                                                              |
| <img src="https://cdn.simpleicons.org/ethereum" alt="ETH" width="14"/> ETH                                                                                                                     | BSC/ERC20-Tokens          | <div align="center"><a href="https://github.com/user-attachments/assets/0f323e98-c524-4f41-abb2-f4f1cec83ab6"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `0xFebF1bBc8229418FF2408C07AF6Afa49152fEc6a`                                                      |
| <img src="https://cdn.simpleicons.org/bitcoin" alt="BTC" width="14"/> BTC                                                                                                                      |                           | <div align="center"><a href="https://github.com/user-attachments/assets/5a904d45-947e-4b92-9f0f-7fbaaa7b37f8"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `bc1q0np836jk9jwr4dd7p6qv66d04vamtqkxrecck9`                                                      |
| <img src="https://cdn.simpleicons.org/solana" alt="SOL" width="13"/> SOL                                                                                                                       | Solana/Tokens             | <div align="center"><a href="https://github.com/user-attachments/assets/ab33c5e0-dd59-497b-9c91-ceb89c36b34d"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `DSgwouAEgu8iP5yr7EHHDqMNYWZxAqXWsTEeqCAXGLj8`                                                    |
| <img src="https://cdn.simpleicons.org/dogecoin" alt="DOGE" width="14"/> DOGE                                                                                                                   |                           | <div align="center"><a href="https://github.com/user-attachments/assets/2937edd0-5c85-4465-a444-14d4edb481c0"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `D6R6gYgBn5LwTNmPyvAQR6bZ9EtGgFCpvv`                                                              |
| <img src="https://cdn.simpleicons.org/litecoin" alt="LTC" width="14"/> LTC                                                                                                                     |                           | <div align="center"><a href="https://github.com/user-attachments/assets/441985fe-f028-4400-83c1-c215760c1e74"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `ltc1q3ex4ejkl0xpx3znwrmth4lyuadr5qgv8tmq8z9`                                                     |
| <img src="https://bitcoincash.org/img/green/bitcoin-cash-circle.svg" alt="BCH" width="14"/> BCH                                                                                                |                           | <div align="center"><a href="https://github.com/user-attachments/assets/7f365976-19a3-4777-b17e-4bfba5f69eff"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `qquxfyzntuqufy2dx0hrfr4sndp0tucvky4sw8qyu3`                                                      |
| <img src="https://cdn.simpleicons.org/monero" alt="XMR" width="14"/> XMR                                                                                                                       | Monero                    | <div align="center"><a href="https://github.com/user-attachments/assets/96186c06-61e7-4b4d-b716-6eaf1779bfd8"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `41xUz92suUu1u5Mu4qkrcs52gtfpu9rnZRdBpCJ244KRHf6xXSvVFevdf2cnjS7RAeYr5hn9MsEfxKoFDRSctFjG5fv1Mhn` |
| <img src="https://cdn.simpleicons.org/ton" alt="TON" width="14"/> TON                                                                                                                          |                           | <div align="center"><a href="https://github.com/user-attachments/assets/92a57e57-7462-42b7-a342-6f22c6e600c1"><img src="https://github.com/user-attachments/assets/da3a864d-d1c7-42cc-8a86-6fcaf26663ec" alt="QR image"/></a></div> | `UQCOqcnYkvzOZUV_9bPE_8oTbOrOF03MnF-VcJyjisTZmsxa`                                                |

#### Thanks to our sponsors who supported project in the past and special thanks to sponsors who supports us on regular basis

@mishamyte, ClaraCrazy, Pathfinder [Count Zero cDc], callmezimbra, Quen0n, MERRON, grvpvl (lvpvrg), art_col, ThurstonWaffles, Moneron, UterGrooll, LUCFER, Northpirate, zloepuzo, T.Rat, Alexey B., ionelife, ...
and all other great people who supported our project and me (xMasterX), thanks to you all!

## **Recommended update option - Web Updater**

### What `e`, ` `, `c` means? What I need to download if I don't want to use Web updater?

What build I should download and what this name means - `flipper-z-f7-update-(version)(e / c).tgz` ? <br>
`flipper-z` = for Flipper Zero device<br>
`f7` = Hardware version - same for all flipper zero devices<br>
`update` = Update package, contains updater, all assets (plugins, IR libs, etc.), and firmware itself<br>
`(version)` = Firmware version<br>

| Designation | [Base Apps](https://github.com/xMasterX/all-the-plugins#default-pack) | [Extra Apps](https://github.com/xMasterX/all-the-plugins#extra-pack) |
|-----|:---:|:---:|
| ` ` | ✅ |  |
| `c` |  |  |
| `e` | ✅ | ✅ |

**To enable RGB Backlight support go into LCD & Notifications settings**

⚠️RGB backlight [hardware mod](https://github.com/quen0n/flipperzero-firmware-rgb#readme), works only on modded flippers! do not enable on non modded device!

Firmware Self-update package (update from microSD) - `flipper-z-f7-update-(version).tgz` for mobile app / qFlipper / web<br>
Archive of `scripts` folder (contains scripts for FW/plugins development) - `flipper-z-any-scripts-(version).tgz`<br>
SDK files for plugins development and uFBT - `flipper-z-f7-sdk-(version).zip`
