// dec6.js: the CPS3 6 bit decompressor (../tools/cps3dec.c), for the browser where gcc is not there.
export function dec6(rom, s, t, out) {
    const n = out.length, rl = rom.length;
    let p = s, d = 0, last = 0;
    if (t + 256 > rl) return 0;
    while (d < n) {
        if (p >= rl) return 0;
        const c = rom[p++];
        let q0 = c, q1 = 0, k = 1;
        if (c & 0x80) {
            q0 = rom[t + (c & 127) * 2];
            q1 = rom[t + (c & 127) * 2 + 1];
            k = 2;
        }
        for (let i = 0; i < k && d < n; i++) {
            const b = i ? q1 : q0;
            if (b & 0x40) {
                let m = (b & 63) + 1;
                while (m-- && d < n) out[d++] = last;
            } else {
                last = b;
                out[d++] = b & 63;
            }
        }
    }
    return p - s;
}
