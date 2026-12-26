/**
 * Module for NFC cards: read, emulate and save them
 *
 * The module holds one card at a time. `read` and `load` replace it. `getBlock`,
 * `emulate` and `save` use it and throw an error if there is none.
 *
 * `read` blocks the script until it finishes, so event loop callbacks do not run in the
 * meantime.
 *
 * NFC shares hardware with other modules. `read` and `emulate` throw an error while one
 * of them uses it. The error names the function to call first, for example `rfid.stop()`
 * or `spi.release()`.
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
    uid: ArrayBuffer;
    /**
     * Number of blocks of a MIFARE Classic card or of pages of an NTAG or MIFARE
     * Ultralight card, 0 for all others
     */
    blocks: number;
}

/**
 * @brief Waits for a card and reads it
 *
 * The `protocol` of the result shows what was read:
 * - `Mifare Classic`: the UID and all blocks that the keys open
 * - `NTAG/Ultralight`: the UID and all pages that can be read without a password
 * - `FeliCa`: the ID and all blocks that can be read without a key
 * - `ISO14443-4A`: only the UID, for example of a MIFARE DESFire or a bank card
 * - `ISO14443-3A`: only the UID, all other cards of this type
 *
 * Cards of other types, such as ISO15693, are not found.
 * @param timeout Timeout in milliseconds. Waits forever if not specified. It includes the
 *                time for reading. A MIFARE Classic card takes several seconds if it has
 *                many blocks or the keys do not match
 * @param keys MIFARE Classic keys, strings of 12 hex digits. All sectors are tried with
 *             every key. By default, these are `FFFFFFFFFFFF`, `A0A1A2A3A4A5` and
 *             `D3F7D3F7D3F7`. Pass an empty array to only read the UID
 * @returns The card, or `undefined` if no card was completely read in time. The module
 *          then holds no card
 */
export declare function read(timeout?: number, keys?: string[]): Card | undefined;

/**
 * @brief Returns the data of one block or page of the held card
 * @param number Number of the block or page, from 0 to `blocks - 1`
 * @returns The 16 bytes of a MIFARE Classic block, or the 4 bytes of an NTAG or MIFARE
 *          Ultralight page. `undefined` if it was not read or the card has none. Compare
 *          the result with `undefined`: `if (block)` does not work, as an ArrayBuffer
 *          counts as false
 */
export declare function getBlock(number: number): ArrayBuffer | undefined;

/**
 * @brief Starts emulating the held card and returns at once
 *
 * MIFARE Classic, NTAG, MIFARE Ultralight, FeliCa, ISO15693, SLIX and NDEF Type 4 cards
 * are emulated with their data. MIFARE Classic always uses the default mode, not the one
 * from NFC > Settings. Of MIFARE DESFire, MIFARE Plus, bank cards and other ISO14443-4A
 * cards, only the UID is emulated. Cards of other types throw an error.
 *
 * Emulation goes on until `stop` is called or the script ends. Until then, the other
 * functions except `getBlock` throw an error. So do using `rfid`, `ibutton` and `spi`,
 * sending with `infrared`, starting PWM on pin PA7 and setting up `subghz`: they need the
 * same hardware. While an ISO15693 or SLIX card is emulated, the speaker is off.
 *
 * A script that uses the `vgm` module cannot emulate.
 */
export declare function emulate(): void;

/**
 * @brief Stops the emulation. Does nothing if there is none
 *
 * If a reader has written to the card, the held card has the new data: call `save` to
 * keep it.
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
