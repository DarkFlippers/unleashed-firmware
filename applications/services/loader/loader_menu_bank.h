#pragma once

// This decoder is for the build-generated immutable bank only, not for input from microSD.
// A malformed opcode or inconsistent output length rejects the complete bank.
static bool loader_menu_bank_decode(
    uint8_t* out,
    size_t size,
    size_t pos,
    const uint8_t* src,
    size_t length) {
    const uint8_t* end = src + length;
    if(pos > size) return false;
    while(src < end) {
        const uint8_t op = *src++;
        if(op < 0x20) {
            const size_t count = op + 1U;
            if(count > size - pos || count > (size_t)(end - src)) return false;
            memcpy(out + pos, src, count);
            src += count;
            pos += count;
            continue;
        }
        size_t count, distance;
        if(op & 0x80) {
            if(src == end) return false;
            count = ((op >> 3) & 15U) + 3U;
            distance = (((op & 7U) << 8) | *src++) + 1U;
        } else {
            count = (op & 15U) + 2U;
            distance = menu_bank_short_distances[(op >> 4) - 2];
        }
        if(distance > pos || count > size - pos) return false;
        for(size_t i = 0; i < count; i++, pos++) out[pos] = out[pos - distance];
    }
    return pos == size;
}
