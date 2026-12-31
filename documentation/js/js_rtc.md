# RTC module {#js_rtc}

The module reads the device clock. Call the `require` function to load the module before first using its methods:

```js
checkSdkFeatures(["rtc"]);
let rtc = require("rtc");
```

The clock holds local time, as set in **Settings > Clock & Alarm**. The device does not know its time zone.

# Methods

## getDateTime()
Returns the current date and time.

**Returns**

An object with these number fields:
- year: 2000 to 2099
- month: 1 to 12
- day: 1 to 31
- weekday: 1 (Monday) to 7 (Sunday)
- hour: 0 to 23
- minute: 0 to 59
- second: 0 to 59

**Example**
```js
let now = rtc.getDateTime();
print(now.hour, now.minute);
```

Check the clock every second and act at 18:00:
```js
checkSdkFeatures(["rtc"]);
let eventLoop = require("event_loop");
let rtc = require("rtc");

eventLoop.subscribe(eventLoop.timer("periodic", 1000), function (_sub, _item, eventLoop, rtc) {
    let now = rtc.getDateTime();
    if (now.hour === 18 && now.minute === 0) {
        print("It is 18:00");
        eventLoop.stop();
    }
}, eventLoop, rtc);
eventLoop.run();
```

<br>

## getTimestamp()
Returns the current local time as the number of seconds since 1970-01-01 00:00:00. It differs from a UTC timestamp by the time zone offset.

**Example**
```js
let start = rtc.getTimestamp();
delay(2000);
print(rtc.getTimestamp() - start); // 2 or 3, the clock counts whole seconds
```
