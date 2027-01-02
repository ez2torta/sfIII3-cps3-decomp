// disco.js: what it takes to fill a ready made disc image: the sectors' check codes and the scrambling of the program.
// Used by the page's worker and by probar.mjs on Node.

export const SECTOR = 2336;     // mode 2 form 1: subheader 8, data 2048, EDC 4, ECC 276

const edcTable = new Uint32Array(256), fTable = new Uint8Array(256), bTable = new Uint8Array(256);
for (let i = 0; i < 256; i++) {
    const j = (i << 1) ^ (i & 0x80 ? 0x11d : 0);
    fTable[i] = j;
    bTable[i ^ j] = i;
    let e = i;
    for (let k = 0; k < 8; k++) e = (e >>> 1) ^ (e & 1 ? 0xd8018001 : 0);
    edcTable[i] = e >>> 0;
}

// P or Q parity over the 4 bytes of the address (zero in form 1) and what follows them
function parity(src, major, minor, majorStep, minorStep, dest, at) {
    const size = major * minor;
    for (let m = 0; m < major; m++) {
        let index = (m >> 1) * majorStep + (m & 1), a = 0, b = 0;
        for (let n = 0; n < minor; n++) {
            const v = src[index];
            index += minorStep;
            if (index >= size) index -= size;
            a = fTable[a ^ v];
            b ^= v;
        }
        a = bTable[fTable[a] ^ b];
        dest[at + m] = a;
        dest[at + major + m] = a ^ b;
    }
}

const work = new Uint8Array(4 + SECTOR);

// fill in the EDC and ECC of the sector that begins at `at`
export function sealSector(image, at) {
    let e = 0;
    for (let i = at; i < at + 2056; i++) e = (e >>> 8) ^ edcTable[(e ^ image[i]) & 255];
    image[at + 2056] = e;
    image[at + 2057] = e >>> 8;
    image[at + 2058] = e >>> 16;
    image[at + 2059] = e >>> 24;
    work.fill(0, 0, 4);
    work.set(image.subarray(at, at + SECTOR), 4);
    parity(work, 86, 24, 2, 86, work, 4 + 2060);
    parity(work, 52, 43, 86, 88, work, 4 + 2060 + 172);
    image.set(work.subarray(4 + 2060, 4 + SECTOR), at + 2060);
}

// put a file into its sectors, and seal them
export function putFile(image, offset, data) {
    for (let done = 0, at = offset; done < data.length; done += 2048, at += SECTOR) {
        image.fill(0, at + 8, at + 2056);
        image.set(data.subarray(done, done + 2048), at + 8);
        sealSector(image, at);
    }
}

// The console's loader expects the program of a CD in this order (Marcus Comstedt's scramble.c)
export function scramble(data) {
    const out = new Uint8Array(data.length);
    let seed = data.length & 0xffff, from = 0, to = 0, left = data.length;
    const idx = new Int32Array(0x200000 / 32);
    for (let chunk = 0x200000; chunk >= 32; chunk >>= 1) {
        while (left >= chunk) {
            const n = chunk / 32;
            for (let i = 0; i < n; i++) idx[i] = i;
            for (let i = n - 1; i >= 0; i--) {
                seed = (seed * 2109 + 9273) & 0x7fff;
                const x = (((seed + 0xc000) & 0xffff) * i) >>> 16;
                const t = idx[i];
                idx[i] = idx[x];
                idx[x] = t;
                out.set(data.subarray(from + 32 * idx[i], from + 32 * idx[i] + 32), to);
                to += 32;
            }
            from += chunk;
            left -= chunk;
        }
    }
    out.set(data.subarray(from), to);
    return out;
}
