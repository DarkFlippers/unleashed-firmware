// Script cannot work without rfid module so check before
checkSdkFeatures(["rfid"]);

let rfid = require("rfid");

print("Put a tag on the back");
let key = rfid.read(20000);

if (key) {
    print("Protocol:", key.protocol);

    let bytes = Uint8Array(key.data);
    let hex = "";
    for (let i = 0; i < bytes.length; i++) {
        hex += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16) + " ";
    }
    print("Data:", hex);
    print(key.info);

    // To keep the key: rfid.save("/ext/lfrfid/my_tag.rfid");
    // To copy it to a rewritable tag: rfid.write(30000);

    print("Emulating for 10 seconds");
    rfid.emulate();
    delay(10000);
    rfid.stop();
    print("Done");
} else {
    print("No tag found");
}
