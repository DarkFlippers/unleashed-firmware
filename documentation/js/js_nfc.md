# NFC module {#js_nfc}

The module reads, emulates and saves NFC cards. Call the `require` function to load the module before first using its methods:

```js
checkSdkFeatures(["nfc"]);
let nfc = require("nfc");
```

The module holds one card at a time. `read()` and `load()` replace it. `getBlock()`, `emulate()` and `save()` use it and throw an error if there is none.

`read()` blocks the script until it finishes, so event loop callbacks do not run in the meantime. Pass a timeout if the script has a GUI.

NFC shares hardware with other modules:

- `read()` and `emulate()` throw an error while another module uses it. The error names the method to call first, for example `rfid.stop()` or `spi.release()`
- `emulate()` also throws an error while the radio of `subghz` is set up
- `load()` and `save()` also throw an error while `rfid` or `ibutton` emulates
- A script that has loaded the `vgm` module or uses an interrupt on pin PB2 cannot use `read()` and `emulate()` at all

# Structures

## Card

**Fields**

- protocol: The same name as `Device type` in a saved `.nfc` file, for example `Mifare Classic`
- name: Full name of the card type, for example `Mifare Classic 1K` or `NTAG216`
- uid: ArrayBuffer with the UID of the card, the IDm of a FeliCa card
- blocks: Number of blocks of a MIFARE Classic card or of pages of an NTAG or MIFARE Ultralight card, also of those that could not be read. 0 for all other cards

# Methods

## read()
Waits for a card and reads it. The `protocol` of the result shows what was read:

- `Mifare Classic`: the UID and all blocks that the keys open
- `NTAG/Ultralight`: the UID and all pages that can be read without a password or key
- `FeliCa`: the IDm and all blocks that can be read without a key
- `ISO14443-4A`: only the UID, for example of a MIFARE DESFire or a bank card
- `ISO14443-3A`: only the UID, all other cards of this type

Cards of other types, such as ISO15693, are not found.

**Parameters**
- timeout: Timeout in milliseconds (optional, waits forever by default). It includes the time for reading: use at least 2000. Tags with many pages, a password or a key take longer, MIFARE Classic cards several seconds if they have many blocks or the keys do not match
- keys: Array of MIFARE Classic keys, strings of 12 hex digits (optional). All sectors are tried with every key. By default, these are `FFFFFFFFFFFF`, `A0A1A2A3A4A5` and `D3F7D3F7D3F7`. Pass an empty array to only read the UID

**Returns**

A [Card](#card), or `undefined` if no card was found and read in time. The module then holds no card.

A card is also returned if some of its blocks could not be read: check them with `getBlock()`.

**Example**
```js
let card = nfc.read(20000, ["FFFFFFFFFFFF", "A1B2C3D4E5F6"]);
if (card) {
    print(card.name);
}
```

<br>

## getBlock()
Returns the data of one block or page of the held card.

**Parameters**
- number: Number of the block or page, from 0 to `blocks - 1`

**Returns**

ArrayBuffer with the 16 bytes of a MIFARE Classic block, or with the 4 bytes of an NTAG or MIFARE Ultralight page. `undefined` if the card has no such block or it could not be read, for example without the right key or password. Always `undefined` for all other cards, also FeliCa.

In the last block of a MIFARE Classic sector, a key that was not found is shown as zeros.

Compare the result with `undefined`: `if (block)` does not work, as an ArrayBuffer counts as false.

**Example**
```js
let block = nfc.getBlock(4);
if (block !== undefined) {
    print(Uint8Array(block)[0]);
}
```

<br>

## emulate()
Starts emulating the held card and returns at once. Emulation goes on until `stop()` is called or the script ends.

- MIFARE Classic, NTAG, MIFARE Ultralight, FeliCa, ISO15693, SLIX, Type 4 Tag and Texkom cards are emulated with their data. MIFARE Classic always sends random nonces, whatever is set in **NFC > Settings > MFC PRNG**
- Of all other ISO14443-3A and ISO14443-4A cards, such as MIFARE DESFire, MIFARE Plus and bank cards, only the UID is emulated
- ISO14443-3B, ISO14443-4B and ST25TB cards throw an error

Until `stop()` is called, the other methods except `getBlock()` throw an error. So do using `rfid`, `ibutton` and `spi`, sending with `infrared`, starting PWM on pin PA7, using an interrupt on pin PB2, setting up `subghz` and loading `vgm`: they need the same hardware. While an ISO15693 or SLIX card is emulated, the Flipper plays no sounds.

**Example**
```js
nfc.load("/ext/nfc/office.nfc");
nfc.emulate();
delay(10000);
nfc.stop();
```

<br>

## stop()
Stops the emulation. Does nothing if there is none. If a reader has written to the card, the held card gets the new data now: until then, `getBlock()` returns the old data. Call `save()` to keep the new data.

<br>

## load()
Loads a card from a `.nfc` file.

**Parameters**
- path: Full path to the file

**Returns**

A [Card](#card), or `undefined` if the file could not be loaded. The module then holds no card.

<br>

## save()
Saves the held card to a file. Overwrites the file if it exists.

**Parameters**
- path: Full path to the file, for example `/ext/nfc/office.nfc`

**Returns**

`true` if the file was saved.
