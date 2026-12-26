# iButton module {#js_ibutton}

The module reads, writes, emulates and saves iButton keys. Call the `require` function to load the module before first using its methods:

```js
checkSdkFeatures(["ibutton"]);
let ibutton = require("ibutton");
```

The module holds one key at a time. `read()`, `load()` and `setKey()` replace it, the other methods use it. They raise an error if there is no key.

`read()`, `write()` and `writeCopy()` block the script until they finish, so event loop callbacks do not run in the meantime. Pass a short timeout if the script has a GUI.

# Structures

## Key

**Fields**

- protocol: Protocol name, the same as `Protocol` in a saved `.ibtn` file, for example `DS1990`
- data: ArrayBuffer with the ID of the key. Keys with memory, such as DS1992, keep it inside the module: `save()`, `writeCopy()` and `emulate()` use it, but it is not included here
- valid: `false` if the checksum in the ID is wrong

# Methods

## read()
Waits for a key and reads it.

**Parameters**
- timeout: Timeout in milliseconds (optional, waits forever by default)

**Returns**

A [Key](#key), or `undefined` if there was no key in time. The module then holds no key.

**Example**
```js
let key = ibutton.read(10000);
if (key) {
    print(key.protocol, key.valid ? "" : "wrong checksum");
}
```

<br>

## write()
Waits for a blank and writes the ID of the held key to it. It only tries the blanks enabled in **iButton > Settings > Write Blanks**, and raises an error if the key cannot be written to any of them.

**Parameters**
- timeout: Timeout in milliseconds (optional, tries forever by default)

**Returns**

`true` if the key was written, `false` if that was not confirmed in time. The blank may have been changed in both cases.

**Example**

Copy a key:
```js
print("Touch the key");
ibutton.read();
print("Now the blank, in 5 seconds");
delay(5000);
print(ibutton.write(30000) ? "Copied" : "Not copied");
```

<br>

## writeCopy()
Waits for a key of the same type and writes the memory of the held key to it. Works for keys with memory, such as DS1992. Raises an error for other keys.

**Parameters**
- timeout: Timeout in milliseconds (optional, tries forever by default)

**Returns**

`true` if the memory was written, `false` if that was not confirmed in time. The other key may have been changed in both cases.

<br>

## emulate()
Starts emulating the held key and returns at once. Emulation goes on until `stop()` is called or the script ends.

Until then, all the other methods of the `rfid` and `ibutton` modules, and the sending methods of the `infrared` and `subghz` modules, raise an error, because they need the same hardware.

**Example**
```js
ibutton.load("/ext/ibutton/door.ibtn");
ibutton.emulate();
delay(5000);
ibutton.stop();
```

<br>

## stop()
Stops the emulation. Does nothing if there is none.

<br>

## load()
Loads a key from an `.ibtn` file.

**Parameters**
- path: Full path to the file

**Returns**

A [Key](#key), or `undefined` if the file could not be loaded. The module then holds no key.

<br>

## save()
Saves the held key to a file. Overwrites the file if it exists.

**Parameters**
- path: Full path to the file

**Returns**

`true` if the file was saved.

**Example**
```js
if (!ibutton.save("/ext/ibutton/door.ibtn")) print("Not saved");
```

<br>

## setKey()
Sets the held key. Raises an error if the protocol is unknown or the data has the wrong length. The memory of a key that has one is filled with zeros.

**Parameters**
- protocol: The same name as `Protocol` in a saved `.ibtn` file
- data: Array of numbers or ArrayBuffer with the ID, including the family code and the checksum of a Dallas key. The checksum is not checked, see the `valid` field

**Returns**

The [Key](#key).

**Example**
```js
let key = ibutton.setKey("Cyfral", [0x12, 0x34]);
```
