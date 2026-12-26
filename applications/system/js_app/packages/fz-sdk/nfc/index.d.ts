/**
 * Module for NFC cards: read, emulate and save them
 *
 * The module holds one card at a time. `read` and `load` replace it. `getBlock`,
 * `emulate` and `save` use it and throw an error if there is none.
 *
 * `read` blocks the script until it finishes, so event loop callbacks do not run in the
 * meantime.
 *
 * NFC shares hardware with other modules:
 * - `read` and `emulate` throw an error while another module uses it. The error names the
 *   function to call first, for example `rfid.stop()` or `spi.release()`
 * - `emulate` also throws an error while the radio of `subghz` is set up
 * - `load` and `save` also throw an error while `rfid` or `ibutton` emulates
 * - A script that has loaded the `vgm` module or uses an interrupt on pin PB2 cannot use
 *   `read` and `emulate` at all
 * @version Available with JS feature `nfc`
 * @module
 */

/**
 * NFC card
 */
export declare interface Card {
    /** The same name as `Device type` in a saved `.nfc` file, for example `Mifare Classic` */
    protocol: string;
    /** Full name of the card type, for example `Mifare Classic 1K` or `NTAG216` */
    name: string;
    /** UID of the card, the IDm of a FeliCa card */
    uid: ArrayBuffer;
    /**
     * Number of blocks of a MIFARE Classic card or of pages of an NTAG or MIFARE
     * Ultralight card, also of those that could not be read. 0 for all other cards
     */
    blocks: number;
}

/**
 * @brief Waits for a card and reads it
 *
 * The `protocol` of the result shows what was read:
 * - `Mifare Classic`: the UID and all blocks that the keys open
 * - `NTAG/Ultralight`: the UID and all pages that can be read without a password
 *   or key
 * - `FeliCa`: the IDm and all blocks that can be read without a key
 * - `ISO14443-4A`: only the UID, for example of a MIFARE DESFire or a bank card
 * - `ISO14443-3A`: only the UID, all other cards of this type
 *
 * Cards of other types, such as ISO15693, are not found.
 * @param timeout Timeout in milliseconds. Waits forever if not specified. It includes the
 *                time for reading: use at least 2000. Tags with many pages, a password or
 *                a key take longer, MIFARE Classic cards several seconds if they have many
 *                blocks or the keys do not match
 * @param keys MIFARE Classic keys, strings of 12 hex digits. All sectors are tried with
 *             every key. By default, these are `FFFFFFFFFFFF`, `A0A1A2A3A4A5` and
 *             `D3F7D3F7D3F7`. Pass an empty array to only read the UID
 * @returns The card, or `undefined` if no card was found and read in time. The module then
 *          holds no card. A card is also returned if some of its blocks could not be read:
 *          check them with `getBlock`
 */
export declare function read(timeout?: number, keys?: string[]): Card | undefined;

/**
 * @brief Returns the data of one block or page of the held card
 * @param number Number of the block or page, from 0 to `blocks - 1`
 * @returns The 16 bytes of a MIFARE Classic block, or the 4 bytes of an NTAG or MIFARE
 *          Ultralight page. `undefined` if the card has no such block or it could not be
 *          read, for example without the right key or password. Always `undefined` for all
 *          other cards, also FeliCa. In the last block of a MIFARE Classic sector, a key
 *          that was not found is shown as zeros.
 *          Compare the result with `undefined`: `if (block)` does not work, as an
 *          ArrayBuffer counts as false
 */
export declare function getBlock(number: number): ArrayBuffer | undefined;

/**
 * @brief Starts emulating the held card and returns at once
 *
 * - MIFARE Classic, NTAG, MIFARE Ultralight, FeliCa, ISO15693, SLIX, Type 4 Tag and
 *   Texkom cards are emulated with their data. MIFARE Classic always sends random nonces,
 *   whatever is set in NFC > Settings > MFC PRNG
 * - Of all other ISO14443-3A and ISO14443-4A cards, such as MIFARE DESFire, MIFARE Plus
 *   and bank cards, only the UID is emulated
 * - ISO14443-3B, ISO14443-4B and ST25TB cards throw an error
 *
 * Emulation goes on until `stop` is called or the script ends. Until then, the other
 * functions except `getBlock` throw an error. So do using `rfid`, `ibutton` and `spi`,
 * sending with `infrared`, starting PWM on pin PA7, using an interrupt on pin PB2, setting
 * up `subghz` and loading `vgm`: they need the same hardware. While an ISO15693 or SLIX
 * card is emulated, the Flipper plays no sounds.
 */
export declare function emulate(): void;

/**
 * @brief Stops the emulation. Does nothing if there is none
 *
 * If a reader has written to the card, the held card gets the new data now: until then,
 * `getBlock` returns the old data. Call `save` to keep the new data.
 */
export declare function stop(): void;

/**
 * @brief Loads a card from a `.nfc` file
 * @param path Full path to the file
 * @returns The card, or `undefined` if the file could not be loaded. The module then
 *          holds no card
 */
export declare function load(path: string): Card | undefined;

/**
 * @brief Saves the held card to a file. Overwrites the file if it exists
 * @param path Full path to the file, for example `/ext/nfc/office.nfc`
 * @returns `true` if the file was saved
 */
export declare function save(path: string): boolean;
