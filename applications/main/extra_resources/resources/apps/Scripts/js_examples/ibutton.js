// Script cannot work without ibutton module so check before
checkSdkFeatures(["ibutton"]);

let ibutton = require("ibutton");

print("Touch an iButton key");
let key = ibutton.read(20000);

if (key) {
    print("Protocol:", key.protocol);

    let bytes = Uint8Array(key.data);
    let hex = "";
    for (let i = 0; i < bytes.length; i++) {
        hex += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16) + " ";
    }
    print("ID:", hex);
    if (!key.valid) print("The checksum is wrong");

    // To keep the key: ibutton.save("/ext/ibutton/my_key.ibtn");
    // To write its ID to a blank: ibutton.write(30000);

    print("Emulating for 10 seconds");
    ibutton.emulate();
    delay(10000);
    ibutton.stop();
    print("Done");
} else {
    print("No key found");
}
