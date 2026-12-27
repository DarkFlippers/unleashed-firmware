// Script cannot work without nfc module so check before
checkSdkFeatures(["nfc"]);

let nfc = require("nfc");

function toHex(buffer) {
    let bytes = Uint8Array(buffer);
    let hex = "";
    for (let i = 0; i < bytes.length; i++) {
        hex += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16) + " ";
    }
    return hex;
}

print("Put a card on the back");
let card = nfc.read(20000);

if (card) {
    print("Type:", card.name);
    print("UID:", toHex(card.uid));

    // MIFARE Classic, NTAG and MIFARE Ultralight cards also have blocks
    for (let i = 0; i < card.blocks && i < 8; i++) {
        let block = nfc.getBlock(i);
        print(i, block === undefined ? "not read" : toHex(block));
    }

    // To keep the card: nfc.save("/ext/nfc/my_card.nfc");

    print("Emulating for 10 seconds");
    nfc.emulate();
    delay(10000);
    nfc.stop();
    print("Done");
} else {
    print("No card found");
}
