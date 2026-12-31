## Main changes
- Current API: 88.44
- Apps: Build tag (**31dec2026**) - **Check out more Apps updates and fixes by following** [this link](https://github.com/xMasterX/all-the-plugins/commits/dev)
- iButton: **Fix some RW1990.1 blanks never getting written: Write ID stayed on "Writing ID" when the blank reset mid-write** (by @mishamyte | PR #1314, #1325 | Fixes #1143)
- Main Menu: **Add optional Snowfall holiday style plugin with falling snow, twinkling garland, tree, gifts and app icons** (Settings > Main Menu > Style) (by @ANTONiO-eagle | PR #1315)
- iButton: **Erase TM01x blanks locked as Cyfral or Metakom (Extra Actions > Erase TM01x)** (by @mishamyte | PR #1316, #1318, #1319, #1320)
- iButton: **Write DS1990 keys onto Arctic Bear blanks** (by @mishamyte | PR #1317)
- iButton: **Write Cyfral and Metakom keys onto RW057CM blanks, and Cyfral keys onto RW057C+ and RW23 blanks** (by @mishamyte | PR #1321, #1331)
- iButton: **Write generic Dallas keys (unknown family codes) onto TM01x blanks** (by @mishamyte | PR #1322)
- iButton: **Rework blank type handling, take only the memory a key needs, stop DS1996 reads and Write Copy from freezing the system, and never show the previous key as a new read** (by @mishamyte | PR #1325 | Closes #1324)
- iButton: **Read Dallas keys that do not answer Search ROM** (by @mishamyte | PR #1328 | Fixes #1327)
- Desktop: **Add three dolphin animations: door reader and Miata at the gate (levels 2-3), bolt thrown in the Zone (level 3)** (by @mishamyte | PR #1329)
- NFC: **Fix EMV tags shorter than expected being read past their end** (by @Endika & @mishamyte | PR #1334)
- NFC: **Fix endless EMV reads, an empty card shown when the first command fails, and transaction fields running together** (by @mishamyte | PR #1336 | Fixes #1335)
- NFC: **Fix crashes on empty card replies and on saving some DESFire cards, DESFire cards opening with missing data after losing contact, and bank cards opening without a number when lost at the start of a read** (by @mishamyte | PR #1340 | Fixes #1337, #1338 & #1339)
- NFC: **Show how many frames are missing from an emulation trace, also in its file name, and lose fewer of them on slow SD cards** (by @mishamyte | PR #1421 | Fixes #1417)
- NFC: **Fix `nfc dump` in the CLI rebooting on bank cards and Texkom keys, and read the contents of DESFire record files** (by @mishamyte | PR #1347 | Fixes #1345 & #1346)
- NFC: **Fix `nfc dump` in the CLI always failing on ISO15693 tags other than SLIX and showing no error when the file cannot be saved, small card files shown as saved when the SD card is full, and the app getting stuck after a failed save** (by @mishamyte | PR #1350 | Fixes #1348 & #1349)
- Desktop: **Keep the built-in TV animation out of the draw while the SD card has animations for the current mood and level, so it is no longer mixed into custom playlists** (by @mishamyte | PR #1351 | Fixes #1264)
- SubGHz: **Free 8 KB of RAM when Bin RAW is switched off in Read (unless old signals are deleted automatically), vibrate when Bin RAW is on but there is no memory to capture** (by @mishamyte | PR #1352 | Fixes #1323)
- SubGHz: **Fix a possible crash in Read with Bin RAW on, when a signal has uneven pauses** (by @mishamyte | PR #1456 | Fixes #1455)
- SubGHz: **Fix a possible crash when leaving Frequency Analyzer right after saving a frequency** (by @jtpydk5gyh-alt | PR #1342)
- NFC: **Answer readers up to 19 us sooner in emulation, by dropping a chip read on every NFC event whose result was never used** (by @mishamyte | PR #1356 | Fixes #1279)
- NFC: **Fix wrong frame durations and reader frame times in emulation traces of ISO15693 cards** (by @mishamyte | PR #1420 | Fixes #1416)
- HID: **Vibrate once when USB Keyboard & Mouse or Bluetooth Remote fails to send a report** (by @jtpydk5gyh-alt | PR #1344)
- HID: **Fix keys and mouse buttons staying pressed after Push To Talk and BadUSB, Push To Talk showing the wrong mute state, and wrong Bluetooth HID Information** (by @mishamyte | PR #1360 | Fixes #1357)
- NFC: **Fix supported card parsers missing when another file, such as `.DS_Store`, is in their folder** (by @mishamyte | PR #1360 | Fixes #1358)
- HID: **Mouse Jiggler and Mouse Jiggler Stealth: show "Waiting for Connection..." over USB too, and when the computer refuses the mouse** (by @mishamyte | PR #1361 | Closes #1157)
- SubGHz: **Fix Read turning its Sound setting off when the speaker was busy, and a send from the mobile app reported as successful when there was no memory for it** (by @mishamyte | PR #1361 | Fixes #1354 & #1355)
- NFC: **Fix `dump -p <protocol> -t 0` in the NFC CLI rebooting the Flipper** (by @mishamyte | PR #1361 | Fixes #1353)
- Main Menu: **Fix Macintosh and 3D styles leaking memory each time the style is changed** (by @mishamyte | PR #1361 | Fixes #1359)
- Apps: **`Remote Analyzer` - add option to save decoded keys as `.sub` files**
- SubGHz: **Add dedicated AERF rolling-code protocol (69-bit KeeLoq HCS362, `433.92 MHz` `AM650`) with decode, TX and Add Manually support (Otros, Otros2, Collbaix, Hy-dom, Medva, Motorgate, Sabutom, Temp, VDS, or custom installer byte), replacing the generic KeeLoq AERF learning mode** (by @CamiAlfa & @xMasterX & @mishamyte | PR #1330, #1363 | Fixes #1362)
- SubGHz: **Fix the counter moving 3 times when a signal with a Counter Mode is sent with another button (Alutech AT-4N mode 1 was stuck on one step)** (by @mishamyte | PR #1367 | Fixes #1364)
- SubGHz: **Fix the Counter Mode of a Nice FloR-S file staying on for the next Nice file, which could desync that remote** (by @mishamyte | PR #1367 | Fixes #1366)
- SubGHz: **Fix RAW Edit not opening AERF, Jarolift and KingGates Stylo4k files, and loading Beninca ARC files with a wrong signal** (by @mishamyte | PR #1367 | Fixes #1365)
- SubGHz: **Add `311 MHz` to the default frequency list, for Allstar remotes** (by @mishamyte | PR #1367)
- SubGHz: **Fix Edit Counter and Edit Button in Signal Settings writing wrong values: the old button or the one of the previous file came back, CAME Atomo got a wrong button, a Hay21 counter changed the serial, and the counter was ignored with `Counter Incr.` set to `OFEX`** (by @mishamyte | PR #1369 | Fixes #1368)
- SubGHz: **Signal Settings refuses button `F` for BFT, Erreka, Dea Mio and Aprimatic: it is the programming button, and it replaced the rolling code in the file. An arrow key in Emulate still sends it** (by @mishamyte | PR #1369)
- SubGHz: **Fix Emulate and the signal info after Decode RAW still sending after you leave them with a button held. Emulate could also save the arrow button to the file, or the programming frame of BFT and others over the rolling code. CLI and JS sends do not run forever anymore after the phone disconnected with its button held** (by @mishamyte | PR #1369)
- SubGHz: **Rename AERF protocol to `HCS362` (Add Manually kept as `AERF`), show decrypted `Hop:` when decoded, display custom installer bytes as `AERF [XX]`, save `Manufacture` in `.sub` files, and strip the button nibble from `Fix` in Read list**
- SubGHz: **Allow exiting SubGHz Emulate (Transmitter) with a short Back press as well as a long press**
- SubGHz: **Use dedicated `{0x2, 0x4, 0x9, 0xD, 0xB}` custom button map for KeeLoq `NICE_Smilo`**
- SubGHz: **Fix `subghz tx_from_file` in the CLI rebooting the Flipper when the file has a protocol the firmware does not know or can only receive (iDo)** (by @mishamyte | PR #1371)
- SubGHz: **Fix 5V turning on and staying on once USB is unplugged, after `subghz tx_from_file` in the CLI failed with an external module** (by @mishamyte | PR #1371 | Fixes #1372)
- SubGHz: **Fix a failed Send in Decode RAW starting to receive, which added live signals to the decoded list** (by @mishamyte | PR #1375 | Fixes #1373)
- RFID: **Fix the T5577 app showing and setting a wrong bit rate for extended mode configurations, such as Keri** (by @mishamyte | PR #1375 | Fixes #1374)
- SubGHz: **Add Manually: Honeywell 5834-4 alarm fob on `345 MHz`, one file per button (Arm Away, Arm Stay, Disarm, Panic), serials above `FFFFF` are refused** (by @mishamyte & @csptechnologies | PR #1376 & #1378 | Closes #1015)
- SubGHz: **A-OK blind and curtain remotes (AC114, AC123) are decoded, saved and sent back, with Up, Down and Stop on the arrow keys** (by @mishamyte | PR #1450 | Closes #950)
- RFID: **Read and Add Manually: HID Corporate 1000 48-bit cards (`Corp1000-48`), and facility code and card number of HID cards no longer cut in the middle of a number** (by @mishamyte | PR #1377 | Closes #1203)
- NFC: **MIFARE Ultralight AES cards with Random ID: emulation shows a new ID at every power-up and hides the real UID and signature until authentication, and `Reveal Real UID` saves the real signature** (by @mishamyte | PR #1380 | Closes #1311)
- SubGHz: **Fix Add Manually [Advanced] rebooting the Flipper on BelKorn when the serial is saved, and showing its serial in the wrong order** (by @mishamyte | PR #1382 | Fixes #1381)
- SubGHz: **Fix Add Manually reversing the counter and the seed when you go Back and return to them** (by @mishamyte | PR #1384 | Fixes #1383)
- NFC: **Free 480 bytes of flash in the MIFARE Ultralight reader** (by @mishamyte | PR #1385)
- NFC: **Fix the NDEF parser hanging or rebooting on some tags, show Bluetooth tags of real devices with the MAC in the right order, texts with any language code, and sectors 17 to 39 of MIFARE Classic 4K** (by @mishamyte | PR #1387 | Fixes #1386)
- NFC: **Fix wrong balances, dates, numbers and missing line breaks in the parsers of Troika, Social Moscow, ITSO, Clipper, Plantain, SZPPK, SevPPK, SKPPK, EMV and other cards, and reads outside the data in four of them** (by @mishamyte | PR #1389 | Fixes #1388)
- NFC: **Show the brushing time of Philips Sonicare heads, fix wrong data in the parsers of Umarsh, Zolotaya Korona and CharlieCard, and stop the Umarsh and CSC parsers from claiming other cards** (by @mishamyte | PR #1391 | Fixes #1390)
- NFC: **Read all sectors of Troika + Plantain (Podorozhnik) cards and show both halves instead of only the Troika one, and show the last digit of the Plantain number** (by @mishamyte | PR #1394 | Fixes #1393)
- System: **Installing an update with the extra apps takes about 25% less time (4:42 instead of 6:14 on a SanDisk 32 GB card)** (by @mishamyte | PR #1392)
- System: **Fix the retry after a failed SD card write losing the data on some cards** (by @mishamyte | PR #1392)
- Settings: **Storage > Benchmark SD Card also checks the card: it writes 4 MB, reads it back and shows `OK`, `Slow mode` (the card cannot do fast writes) or an error** (by @mishamyte | PR #1392)
- SubGHz: **Refuse a serial, button or counter that does not fit in the frame in Add Manually [Advanced], instead of saving a remote with other values** (by @mishamyte | PR #1396 | Fixes #1395)
- JS: **Add the `rtc` module, so scripts can read the current date and time** (by @mishamyte | PR #1397 | Closes #1379)
- JS: **Add the `rfid` and `ibutton` modules, so scripts can read, write, emulate and save RFID tags and iButton keys** (by @mishamyte | PR #1399 | Closes #906)
- JS: **Fix reboots when infrared is sent while PWM runs on pin PA7, and when `pwmStop()` is called without a running PWM** (by @mishamyte | PR #1399)
- iButton: **Fix a key reported as saved when the SD card is full** (by @mishamyte | PR #1399)
- JS: **Add the `nfc` module, so scripts can read, emulate and save NFC cards** (by @mishamyte | PR #1400 | Closes #1398)
- JS: **Fix scripts hanging when `subghz` is used while `spi` holds the bus** (by @mishamyte | PR #1400)
- JS: **A failed `openFile()` or `readDirectory()` of the storage module no longer keeps the path locked until a reboot** (by @mishamyte | PR #1440)
- NFC: **Fix FeliCa Lite emulation answering block 0xA0 with memory outside the card data** (by @mishamyte | PR #1402 | Fixes #1401)
- NFC: **Fix a reboot when a reader writes to an emulated FeliCa Lite card that has a reserved value in MC[2]** (by @mishamyte | PR #1404 | Fixes #1403)
- NFC: **Fix reboots when a reader writes to the REG block of an emulated FeliCa Lite card with a 3-byte list element, or asks for the systems of an emulated card with 58 or more of them** (by @mishamyte | PR #1407 | Fixes #1405 & #1406)
- NFC: **Fix emulated FeliCa Lite-S cards refusing correctly signed writes to all blocks except STATE** (by @mishamyte | PR #1409 | Fixes #1408)
- NFC: **Calculate the MAC block (0x81) of emulated FeliCa Lite cards, so readers that log in with it accept them** (by @mishamyte | PR #1411 | Fixes #1410)
- NFC: **Fix the time of encrypted MIFARE Classic replies in emulation traces, which was off by up to 370 fc, depending on the firmware build** (by @mishamyte | PR #1413 | Fixes #1412)
- System: **Fix threads waking up to 1 ms late while an app runs. In NFC emulation this delayed about 1 in 300 replies and made some reads fail** (by @mishamyte | PR #1419 | Fixes #1415, Closes #1414)
- NFC: **Merge the +Parity mode of Emu Trace into ON, which now keeps the reader's parity bits for MIFARE Classic, so a Proxmark3 can decode nested logins. Other cards no longer lose long reader frames, as they did in +Parity** (by @mishamyte | PR #1426 | Closes #1424)
- NFC: **Emulated ISO15693 cards answer requests in 1-out-of-256 mode, and no longer miss requests of 8, 16, 24... bytes or when the NFC thread is late** (by @mishamyte | PR #1427 | Fixes #1422 & #1425)
- NFC: **Emulated ISO15693 cards reply 0.1 to 0.2 ms earlier, so replies of up to 20 bytes are on time, and a write with the option flag gets the right reply** (by @mishamyte | PR #1428 | Fixes #1418)
- NFC: **Emulated ISO15693 and SLIX cards answer inventory with a mask and in the right slot, stay reachable by address in the Quiet state, and accept AFI and DSFID writes. ISO15693 cards also accept multiple block writes** (by @mishamyte | PR #1430 | Fixes #1429)
- NFC: **Emulated ISO15693 and SLIX cards notice that the reader's field was off, as real ones do: a card in the Quiet state is found again, a selected one is no longer selected, and SLIX cards ask for their passwords again** (by @mishamyte | PR #1432 | Fixes #1431)
- NFC: **Emulated SLIX cards stay silent after a wrong password until the reader's field goes off, as real ones do** (if you do not know the password, set `Capabilities: AcceptAllPasswords` in the file) (by @mishamyte | PR #1434 | Fixes #1433)
- NFC: **Emulated MIFARE Classic cards answer readers sooner: blocks by 0.17 ms, logins by 0.1 ms** (by @mishamyte | PR #1446)
- SubGHz: **Ignore any protocol in Read, not only the five fixed groups: pick them in `Sub-GHz` > `Ignore List` or in Config, or hold OK on a signal. One switch in Config turns the whole list on and off, and the bottom line names what was ignored** ([SubGHzIgnoreList.md](https://github.com/DarkFlippers/unleashed-firmware/blob/dev/documentation/SubGHzIgnoreList.md)) (by @mishamyte | PR #1443 | Closes #1034)
- SubGHz: **Fix ignored signals coming back as `BinRAW` in Read when Bin RAW is on, and a possible crash when a signal is decoded while Bin RAW analyses the recording** (by @mishamyte | PR #1443)
- SubGHz: **Fix a file loaded over RPC while another signal is still being sent being overwritten with that signal** (by @mishamyte | PR #1460 | Fixes #1459)
- SubGHz: **Fix JS scripts, RPC and the CLI sending the button of an earlier signal, and often writing it into the file that was sent** (by @mishamyte | PR #1454 | Fixes #1452)
- SubGHz: **Fix Edit Button not saving the new button of Proteco remotes** (by @mishamyte | PR #1454 | Fixes #1453)
- SubGHz: **Fix Send deleting more signals than it needs when `Delete old signals` is on and the list also has a protocol that needs more memory, such as Nice FloR-S or `BinRAW`** (by @mishamyte | PR #1447)
- SubGHz: **Fix reboots when sending from or receiving into a nearly full Read, mostly with `BinRAW` signals** (by @mishamyte | PR #1449)
- SubGHz: **Fix `Delete old signals` deleting signals for a send that is then refused because sending is blocked on that frequency** (by @mishamyte | PR #1449)
- SubGHz: **Fix a reboot when going back to a nearly full Read after more signals came in while a signal or Config was open** (by @mishamyte | PR #1457)
- SubGHz: **Fix a long Back in Read closing it without asking about unsaved signals and with reception still on, and in Decode RAW leaving the next file undecoded** (by @mishamyte | PR #1457)
- SubGHz: **Fix Rename of files that end in `.SUB`, and sending one not saving its new counter** (by @mishamyte | PR #1457)
- SubGHz: **Fix Rename of a RAW file after Decode or a cancelled Delete: Read RAW kept looking for the old name, or a decoded signal was saved instead. Fix Delete of it after a cancelled Save of a decoded signal** (by @mishamyte | PR #1457)
- SubGHz: **Fix a long Back on the "Saved" and "Deleted" messages reopening the name input or the delete question of a file that is already saved or gone** (by @mishamyte | PR #1457)
- SubGHz: **Fix `Exit` and `Erase` in Read RAW deleting a saved RAW file after its send was refused** (blocked frequency or not enough memory) (by @mishamyte | PR #1458)
- SubGHz: **Delete a signal in Read by holding Right until the bar fills. The old 0.3 s hold showed nothing and could delete a signal that had just come in** (by @mishamyte | PR #1461)
- Updater: **New update screen icon with the Unleashed logo and "UNLEASHING" header** (by @xMasterX & @mishamyte, original icon by pr3 | PR #1463 | Closes #1462)
- OFW: LFRFID: add `AVID` protocol for AVID encrypted pet tags (read, emulate, T5577 write)
## Other changes
- System: **Expand random name generator with more words and themed pairs**
- System: **Report a plugin folder that cannot be opened as an error, and skip plugins without an entry point instead of crashing on them** (by @jtpydk5gyh-alt | PR #1341)
- System: **Deleting a folder no longer reboots the Flipper if a file in it cannot be deleted, and pasting a copied folder into itself no longer fills the SD card** (by @mishamyte | PR #1439 | Fixes #1436 & #1437)
- System: **Text and byte input keep their own copy of the header, so apps and plugins can free theirs** (by @mishamyte | PR #1361 | Closes #1136)
- System: **Renaming and moving files and folders is instant, works on a full SD card, keeps long file names and never deletes the file; copying files that do not fit fails with an error instead of leaving a cut copy** (by @mishamyte | PR #1435, #1440 | Fixes #1423 & #1438)
- System: **Deleting a fragmented file on an exFAT SD card frees all of its space, and a large folder that still has files is no longer deleted as empty** (by @mishamyte | PR #1442 | Fixes #1441)
- System: **Creating a folder inside a very large folder on an exFAT SD card no longer makes files in it disappear** (by @mishamyte | PR #1445 | Fixes #1444)
- SubGHz: **Share one counter step between 12 rolling-code protocols, which frees about 750 bytes of flash** (by @mishamyte | PR #1369)
- SubGHz: **Compare pulse lengths with less code, which frees about 3.6 KB of flash** (by @mishamyte | PR #1451)
- SubGHz: **Apps can use the Ignore List of Read (`lib/subghz/subghz_ignore_list.h`)** (by @mishamyte | PR #1443)
- Docs: **Add iButton blank compatibility and TM01x erase guide ([iButtonBlanks.md](https://github.com/DarkFlippers/unleashed-firmware/blob/dev/documentation/iButtonBlanks.md))** (by @mishamyte | PR #1333)
- Docs: **`Allstar Firefly` also reads and sends Allstar remotes with an HT6026 chip, at about 311 MHz** (by @mishamyte | PR #1363 | Closes #1253)
- OFW: Storage: expose each file's modification time in `FileInfo.mtime` (`stat`/`dir_read` and `storage stat`), and fix post-2038 timestamp overflow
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
