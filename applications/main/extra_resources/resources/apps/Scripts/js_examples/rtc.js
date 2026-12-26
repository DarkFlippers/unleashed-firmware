// Script cannot work without rtc module so check before
checkSdkFeatures(["rtc"]);

let rtc = require("rtc");

let days = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];

let now = rtc.getDateTime();
print("Date (y m d):", now.year, now.month, now.day);
print("Day:", days[now.weekday - 1]);
print("Time (h m s):", now.hour, now.minute, now.second);

// Whole seconds since 1970-01-01 in local time, useful to measure how much time has passed
let start = rtc.getTimestamp();
delay(2000);
print("Seconds passed:", rtc.getTimestamp() - start);
