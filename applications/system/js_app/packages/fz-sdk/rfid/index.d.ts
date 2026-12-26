/**
 * Module for low-frequency RFID tags: read, write, emulate and save them
 *
 * The module holds one key at a time. `read`, `load` and `setKey` replace it, the
 * other functions use it.
 * @version Available with JS feature `rfid`
 * @module
 */

/**
 * RFID key
 */
export declare interface Key {
    /** The same name as `Key type` in a saved `.rfid` file, for example `EM4100` */
    protocol: string;
    /** The same bytes as `Data` in a saved `.rfid` file */
    data: ArrayBuffer;
    /** Decoded data as shown by the RFID app, one or more lines of text */
    info: string;
}

/**
 * - `auto`: try all the others in turn
 * - `ask`: 125 kHz ASK and FSK tags
 * - `psk`: 125 kHz PSK tags
 * - `ask134`: 134.2 kHz animal tags
 */
export type ReadMode = "auto" | "ask" | "psk" | "ask134";

/**
 * @brief Waits for a tag and reads it
 * @param timeout Timeout in milliseconds. Waits forever if not specified
 * @param mode Which tags to look for, `auto` by default. A full round of `auto`
 *             takes about 8 seconds
 * @returns The key, or `undefined` if there was no tag in time. The module then
 *          holds no key
 */
export declare function read(timeout?: number, mode?: ReadMode): Key | undefined;

/**
 * @brief Waits for a rewritable tag, writes the held key to it and reads it back
 *
 * Only tries the chips enabled in RFID > Settings > Write Chips. Raises an error if
 * the key cannot be written to any of them.
 * @param timeout Timeout in milliseconds. Tries forever if not specified. One try
 *                takes about 3 seconds for each enabled chip
 * @returns `true` if the tag holds the key, `false` if that was not confirmed in
 *          time. The tag may have been changed in both cases
 */
export declare function write(timeout?: number): boolean;

/**
 * @brief Starts emulating the held key and returns at once
 *
 * Emulation goes on until `stop` is called or the script ends. Until then, most other
 * functions of the `rfid` and `ibutton` modules, and the sending functions of
 * `infrared` and `subghz`, raise an error, because they need the same hardware.
 */
export declare function emulate(): void;

/**
 * @brief Stops the emulation. Does nothing if there is none
 */
export declare function stop(): void;

/**
 * @brief Loads a key from a `.rfid` file
 * @param path Full path to the file
 * @returns The key, or `undefined` if the file could not be loaded. The module then
 *          holds no key
 */
export declare function load(path: string): Key | undefined;

/**
 * @brief Saves the held key to a file. Overwrites the file if it exists
 * @param path Full path to the file, for example `/ext/lfrfid/door.rfid`
 * @returns `true` if the file was saved
 */
export declare function save(path: string): boolean;

/**
 * @brief Sets the held key. Raises an error if the protocol is unknown or the data
 *        has the wrong length
 * @param protocol The same name as `Key type` in a saved `.rfid` file
 * @param data The same bytes as `Data` in a saved `.rfid` file
 */
export declare function setKey(protocol: string, data: number[] | ArrayBuffer): Key;
