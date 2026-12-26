# RFID module {#js_rfid}

The module reads, writes, emulates and saves low-frequency (125 kHz and 134.2 kHz) RFID tags. Call the `require` function to load the module before first using its methods:

```js
checkSdkFeatures(["rfid"]);
let rfid = require("rfid");
```

The module holds one key at a time. `read()`, `load()` and `setKey()` replace it, the other methods use it. They raise an error if there is no key.

`read()` and `write()` block the script until they finish, so event loop callbacks do not run in the meantime. Pass a short timeout if the script has a GUI.

# Structures

## Key

**Fields**

- protocol: Protocol name, the same as `Key type` in a saved `.rfid` file, for example `EM4100`
- data: ArrayBuffer with the same bytes as `Data` in a saved `.rfid` file
- info: Decoded data as shown by the RFID app, one or more lines of text

# Methods

## read()
Waits for a tag and reads it.

**Parameters**
- timeout: Timeout in milliseconds (optional, waits forever by default)
- mode: Which tags to look for (optional, `"auto"` by default):
    - `"auto"`: try all the others in turn, a full round takes about 8 seconds
    - `"ask"`: 125 kHz ASK and FSK tags
    - `"psk"`: 125 kHz PSK tags
    - `"ask134"`: 134.2 kHz animal tags

**Returns**

A [Key](#key), or `undefined` if there was no tag in time. The module then holds no key.

**Example**
```js
let key = rfid.read(10000);
if (key) {
    print(key.protocol);
    print(key.info);
}
```

<br>

## write()
Waits for a rewritable tag, writes the held key to it and reads it back. It only tries the chips enabled in **RFID > Settings > Write Chips**, and raises an error if the key cannot be written to any of them.

**Parameters**
- timeout: Timeout in milliseconds (optional, tries forever by default). One try takes about 3 seconds for each enabled chip

**Returns**

`true` if the tag holds the key, `false` if that was not confirmed in time. The tag may have been changed in both cases.

**Example**

Copy a tag:
```js
print("Put the tag on the back");
rfid.read();
print("Now the blank, in 5 seconds");
delay(5000);
print(rfid.write(30000) ? "Copied" : "Not copied");
```

<br>

## emulate()
Starts emulating the held key and returns at once. Emulation goes on until `stop()` is called or the script ends.

Until then, all the other methods of the `rfid` and `ibutton` modules, and the sending methods of the `infrared` and `subghz` modules, raise an error, because they need the same hardware.

**Example**
```js
rfid.load("/ext/lfrfid/door.rfid");
rfid.emulate();
delay(5000);
rfid.stop();
```

<br>

## stop()
Stops the emulation. Does nothing if there is none.

<br>

## load()
Loads a key from a `.rfid` file.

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
if (!rfid.save("/ext/lfrfid/door.rfid")) print("Not saved");
```

<br>

## setKey()
Sets the held key. Raises an error if the protocol is unknown or the data has the wrong length.

**Parameters**
- protocol: The same name as `Key type` in a saved `.rfid` file
- data: Array of numbers or ArrayBuffer with the same bytes as `Data` in a saved `.rfid` file

**Returns**

The [Key](#key).

**Example**
```js
let key = rfid.setKey("EM4100", [0x01, 0x23, 0x45, 0x67, 0x89]);
print(key.info);
```
