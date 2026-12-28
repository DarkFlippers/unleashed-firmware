# Sub-GHz Ignore List

## Hide protocols you do not want to see in Read

<br>
<br>

### This is an Unleashed only feature

<br>
<br>

## What it does

- `Sub-GHz` -> `Read` drops every signal of a protocol that is on the list: no entry, no sound, no vibration
- The bottom line shows `Ignored Princeton` for a second instead, so you can tell the list from bad reception
- `Read RAW` and `Decode RAW` do not use the list


<br>
<br>

## Three ways to open it

| Where | What opens |
|---|---|
| `Sub-GHz` -> `Ignore List` | The whole list |
| `Read` -> `Config` -> `Edit Ignore List` | The whole list, at the protocol of the selected signal |
| Hold <kbd>OK</kbd> on a signal in `Read` | A question about the protocol of that signal. <kbd>RIGHT</kbd> agrees, <kbd>LEFT</kbd> or <kbd>BACK</kbd> leaves, <kbd>OK</kbd> does nothing |


<br>
<br>

## The list

- A cross in the box means ignored. Ignored protocols come first, then the rest, both from A to Z
- <kbd>OK</kbd> changes the protocol under the cursor. The button says what will happen: `Ignore` or `Listen`
- <kbd>LEFT</kbd> and <kbd>RIGHT</kbd> jump to the previous and next letter
- `Listen to all` and `Ignore all` at the top change every protocol. Press <kbd>OK</kbd> again right away to undo it
- To hear only one protocol: `Ignore all`, then `Listen` on that one
- The list is saved when you leave it


<br>
<br>

## The switch

- `Read` -> `Config` -> `Ignore List` turns the whole list `ON` or `OFF` and keeps what is on it
- Ignoring a protocol in the list also turns the switch on. `Listen to all`, or an empty list, turns it off
- `Reset to default` turns it off too and keeps the list
- The old options `Ignore Alarms`, `Ignore Sensors`, `Ignore Princeton`, `Ignore ReversRB2` and `Ignore Nice Flor-S / Nice One` are gone. The protocols you ignored with them are on the list


<br>
<br>

## The file

- `SD Card/subghz/assets/ignored_protocols.txt`, one protocol name per line, spelled as in Read: `Nice FloR-S`
- Names that this firmware does not know stay in the file, so a list from a newer version survives a downgrade
- You can copy the file to another Flipper. Close `Sub-GHz` before you replace it


<br>
<br>

## For app developers

- `lib/subghz/subghz_ignore_list.h` loads the same list. Call `subghz_ignore_list_get()` from your receiver callback
- Give your users a switch of their own. The one in `Read` belongs to `Read`
