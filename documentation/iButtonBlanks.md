# iButton: Which Key Can Be Written to Which Blank

**Last updated:** 2026-12-23

**Firmware version:** unlshd-099

An iButton key (intercom or door key) opens a lock by sending its ID or code. The Flipper can copy that ID or code to a **blank**, a rewritable key sold for making copies. A blank works only with certain key types, so check the table before you buy or write one.

## Words used here

- **Key type**: the kind of key you are copying: Dallas, Cyfral or Metakom. The Flipper shows it after `iButton -> Read`, for example `Dallas DS1990`. Less common Dallas keys are shown as `Dallas (non-specific)`.
- **Family code**: the first two characters of a Dallas ID. They show the key model: an ID that starts with `01` is a DS1990.
- **Blank**: the key you write to. Ask the seller for the model, as it is rarely printed on the key.
- **Write protocol**: the method the Flipper uses to write a blank. One protocol can work for several blank models. The Flipper finds the right one by itself, so you need this name only for the [settings](#turn-write-protocols-on-and-off).

## Keys and blanks

Find your key type on the left. Any blank listed for it will do. Check the full model name before you buy: RW057C+ and RW057CM+, for example, are different blanks.

If a cell has several lines, the blank and the write protocol on the same line belong together.

| Your key | Blanks you can use | Write protocol | Notes |
|---|---|---|---|
| Cyfral | RW057C+, RW057CM+, RW057CM3, RW057CM4, RW23 | RW057CM | |
| Cyfral | TM01A | TM01x | [Locked after the write](#tm01a) |
| Metakom | RW057CM+, RW057CM3, RW057CM4 | RW057CM | |
| Metakom | TM01A | TM01x | [Locked after the write](#tm01a) |
| DS1990 (family code `01`) | Arctic Bear<br>RW1990.1, TM08v2<br>RW1990.2<br>TM01A<br>TM2004 (RW2004) | Arctic Bear<br>RW1990.1<br>RW1990.2<br>TM01x<br>TM2004 | The most common Dallas key |
| DS1420 (family code `81`) | RW1990.1, TM08v2<br>RW1990.2<br>TM2004 (RW2004) | RW1990.1<br>RW1990.2<br>TM2004 | |
| DS1971 (`14`), DS1992 (`08`), DS1996 (`0C`) | TM2004 (RW2004) | TM2004 | [Only the ID is copied](#keys-with-memory) |
| Other Dallas keys, shown as `(non-specific)`, for example DS1994 (`04`) | TM01A<br>TM2004 (RW2004) | TM01x<br>TM2004 | Only the ID is copied |

> [!WARNING]
> Do not try to write a Cyfral or Metakom key to an RW1990.1 or TM08v2 blank. It cannot send these codes: the write never succeeds, and the ID stored on the blank can be overwritten.

## How to write a blank

1. Read your key with `iButton -> Read`, press `More` and choose `Save`. With a saved key you can try again if the copy does not work.
2. Open it in `iButton -> Saved` and choose `Write ID`.
3. Hold the blank to the Flipper's iButton contacts. Keep it still until the success screen, which shows the name of the write protocol, not of the blank model.
4. Lift the blank, then read it with `iButton -> Read`. It should show the same ID or code.

If a write fails, the Flipper shows no error: it stays on `Writing ID` and keeps trying. If nothing happens for about 30 seconds, press `Back` and check that:

- the blank is listed for your key in the table;
- its write protocol is [turned on](#turn-write-protocols-on-and-off);
- the blank is not a [locked TM01A](#tm01a).

## Turn write protocols on and off

Every write protocol has an `ON`/`OFF` switch in `iButton -> Settings -> Write Blanks`. All of them are on by default, and most people can leave them on. The Flipper tries the ones that fit your key, one by one.

If you know which blank you have, you can leave only its protocol on. The write can then be faster, and the blank does not get commands meant for other types. Turn the others back on before you use a different blank.

If the Flipper says `No enabled blank can write this key` or `No blanks enabled`, turn on a protocol listed for your key in the table.

## Notes on blanks

### TM01A

**Why it needs erasing.** A Cyfral or Metakom write locks the blank. It works as a key, but it cannot be written again. Erase it first if you want to put another key on it, or if you wrote the wrong one. A Dallas write does not lock it, so there is nothing to erase.

**How to erase it:**

1. Open `iButton -> Extra Actions -> Erase TM01x`.
2. Hold the blank to the Flipper's iButton contacts. Keep it still until `Successfully erased!`.
3. Write the new key with `Write ID`. An erased blank accepts any key listed for TM01A in the [table](#keys-and-blanks).

If you see another message:

- `Nothing to Erase`: the blank is not locked. You can write it right away.
- `Cannot Erase`: the blank was not held well, or it is not a TM01x. Press `Back`, open `Erase TM01x` again and retry.

### Blanks with the RW057CM protocol

- One write takes about 3 seconds.
- They can be written again without erasing.

### RW1990.1 and TM08v2

- Some of these blanks need a slower write, which takes about 10 seconds, sometimes longer. The Flipper switches to it by itself. Keep holding the blank.

## Keys with memory

DS1971, DS1992 and DS1996 store data besides their ID. The key menu has two write actions for them, and neither makes a full copy:

- `Write ID` copies only the ID, to a TM2004 (RW2004) blank.
- `Full Write on Same Type` copies only the memory, to another key of the same model, for example from one DS1992 to another DS1992. That key keeps its own ID. The Flipper does not check the model, so make sure that it matches. The `Write Blanks` settings do not apply here.
