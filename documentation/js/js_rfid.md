# RFID module {#js_rfid}

The module reads, writes, emulates and saves low-frequency (125 kHz and 134.2 kHz) RFID tags. Call the `require` function to load the module before first using its methods:

```js
checkSdkFeatures(["rfid"]);
let rfid = require("rfid");
```

The module holds one key at a time. `read()`, `load()` and `setKey()` replace it. `write()`, `emulate()` and `save()` use it and throw an error if there is none.

`read()` and `write()` block the script until they finish, so event loop callbacks do not run in the meantime. Pass a short timeout if the script has a GUI.

# Structures

## Key

**Fields**

- protocol: Protocol name, the same as `Key type` in a saved `.rfid` file, for example `EM4100`
- data: ArrayBuffer with the same bytes as `Data` in a saved `.rfid` file
- info: Decoded data as printed by the `rfid read` CLI command, one or more lines of text

# Methods

## read()
Waits for a tag and reads it.

**Parameters**
- timeout: Timeout in milliseconds (optional, waits forever by default). Reading only starts after half a second, so use at least 1000
- mode: Which tags to look for (optional, `"auto"` by default):
    - `"auto"`: try all the others in turn. Every call starts with `"ask"`, looks for `"psk"` tags after 2.5 seconds and for `"ask134"` tags after 5, and a full round takes about 8. With a shorter timeout, pass one of the modes below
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
Waits for a rewritable tag, writes the held key to it and reads it back. It only tries the chips enabled in **125 kHz RFID > Settings > Write Chips**, and throws an error if the key cannot be written to any of them.

**Parameters**
- timeout: Timeout in milliseconds (optional, tries forever by default). One try takes about 3 seconds for each enabled chip

**Returns**

`true` if the tag holds the key. `false` if that was not confirmed in time: there was no tag, or it is protected or not rewritable. It may still have been changed.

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

Until then, every method of the `rfid` and `ibutton` modules except `stop()` throws an error. Reading, emulating, loading and saving with `nfc` and sending with `infrared` or `subghz` throw one too: they need the same hardware.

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
- path: Full path to the file, for example `/ext/lfrfid/door.rfid`

**Returns**

`true` if the file was saved.

<br>

## setKey()
Sets the held key. Throws an error if the protocol is unknown or the data has the wrong length.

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
