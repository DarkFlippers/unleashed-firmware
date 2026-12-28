# Sub-GHz Ignore List

## Hide protocols you do not want to see in Read

<br>
<br>

### This is an Unleashed only feature

<br>
<br>

## What it does

- `Sub-GHz` -> `Read` drops every new signal of a protocol that is on the list: no entry, no beep, no vibration. Signals already in `Read` stay
- The bottom line shows `Ignored Princeton` for a second instead, so you can tell the list from bad reception. Not while the keyboard is locked
- `Read RAW` and `Decode RAW` do not use the list


<br>
<br>

## Three ways to open it

| Where | What opens |
|---|---|
| `Sub-GHz` -> `Ignore List` | The whole list |
| `Read` -> `Config` -> `Edit Ignore List` | The whole list, at the protocol of the selected signal |
| Hold <kbd>OK</kbd> on a signal in `Read` | A question about the protocol of that signal. <kbd>RIGHT</kbd> agrees, <kbd>LEFT</kbd> or <kbd>BACK</kbd> leaves, <kbd>OK</kbd> does nothing |

- `Read` does not receive while the list or the question is open. After `Edit Ignore List` it starts again when you leave Config
- `BinRAW` is not on the list, it has its own option `Bin RAW` in Config. Holding <kbd>OK</kbd> on it opens the whole list


<br>
<br>

## The list

- A cross in the box means ignored. Ignored protocols come first when the list opens, then the rest, both from A to Z
- One entry covers every maker and variant of a protocol. `Read` may show another name for it: `KL DoorHan` is `KeeLoq`, `Nice One` is `Nice FloR-S`, and some `Prastel` signals are `CAME`. Holding <kbd>OK</kbd> on the signal always picks the right one
- <kbd>OK</kbd> changes the protocol under the cursor. The button says what will happen: `Ignore` or `Listen`
- <kbd>LEFT</kbd> and <kbd>RIGHT</kbd> jump to the previous and next letter
- `Listen to all` and `Ignore all` at the top change every protocol. Press <kbd>OK</kbd> again right away to undo it
- To hear only one protocol: `Ignore all`, then `Listen` on that one
- The list is saved when you leave it


<br>
<br>

## The switch

- `Read` -> `Config` -> `Ignore List` turns the whole list `ON` or `OFF` and keeps what is on it
- Ignoring a protocol, in the list or with the question, also turns the switch on for the whole list. `Listen to all`, or an empty list, turns it off
- `Reset to default` turns it off too and keeps the list
- The old options `Ignore Alarms`, `Ignore Sensors`, `Ignore Princeton`, `Ignore ReversRB2` and `Ignore Nice Flor-S / Nice One` are gone. The protocols you ignored with them are on the list, and in the file once you open the list


<br>
<br>

## The file

- `SD Card/subghz/assets/ignored_protocols.txt`, one protocol name per line, spelled exactly as in the list: `Nice FloR-S`
- Names that this firmware does not know stay in the file, so a list from a newer version survives a downgrade
- You can copy the file to another Flipper. Close `Sub-GHz` before you replace it, then turn on `Read` -> `Config` -> `Ignore List`: the file does not hold the switch


<br>
<br>

## For app developers

- `lib/subghz/subghz_ignore_list.h` loads the same list. Call `subghz_ignore_list_get()` from your receiver callback
- Give your users a switch of their own. The one in `Read` belongs to `Read`
