/**
 * Module for iButton keys: read, write, emulate and save them
 *
 * The module holds one key at a time. `read`, `load` and `setKey` replace it, the
 * other functions use it.
 * @version Available with JS feature `ibutton`
 * @module
 */

/**
 * iButton key
 */
export declare interface Key {
    /** The same name as `Protocol` in a saved `.ibtn` file, for example `DS1990` */
    protocol: string;
    /**
     * The ID of the key. Keys with memory, such as DS1992, keep it inside the module:
     * `save`, `writeCopy` and `emulate` use it, but it is not included here
     */
    data: ArrayBuffer;
    /** `false` if the checksum in the ID is wrong */
    valid: boolean;
}

/**
 * @brief Waits for a key and reads it
 * @param timeout Timeout in milliseconds. Waits forever if not specified
 * @returns The key, or `undefined` if there was no key in time. The module then
 *          holds no key
 */
export declare function read(timeout?: number): Key | undefined;

/**
 * @brief Waits for a blank and writes the ID of the held key to it
 *
 * Only tries the blanks enabled in iButton > Settings > Write Blanks. Raises an error
 * if the key cannot be written to any of them.
 * @param timeout Timeout in milliseconds. Tries forever if not specified
 * @returns `true` if the key was written, `false` if that was not confirmed in time.
 *          The blank may have been changed in both cases
 */
export declare function write(timeout?: number): boolean;

/**
 * @brief Waits for a key of the same type and writes the memory of the held key to it
 *
 * Works for keys with memory, such as DS1992. Raises an error for other keys.
 * @param timeout Timeout in milliseconds. Tries forever if not specified
 * @returns `true` if the memory was written, `false` if that was not confirmed in
 *          time. The other key may have been changed in both cases
 */
export declare function writeCopy(timeout?: number): boolean;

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
 * @brief Loads a key from an `.ibtn` file
 * @param path Full path to the file
 * @returns The key, or `undefined` if the file could not be loaded. The module then
 *          holds no key
 */
export declare function load(path: string): Key | undefined;

/**
 * @brief Saves the held key to a file. Overwrites the file if it exists
 * @param path Full path to the file, for example `/ext/ibutton/door.ibtn`
 * @returns `true` if the file was saved
 */
export declare function save(path: string): boolean;

/**
 * @brief Sets the held key. Raises an error if the protocol is unknown or the data
 *        has the wrong length
 *
 * The memory of a key that has one is filled with zeros.
 * @param protocol The same name as `Protocol` in a saved `.ibtn` file
 * @param data The ID, including the family code and the checksum of a Dallas key.
 *             The checksum is not checked, see `Key.valid`
 */
export declare function setKey(protocol: string, data: number[] | ArrayBuffer): Key;
