"""The stage music of 2nd Impact for the third game's sound driver, which is the same but for the numbers of banks and samples.

A tune becomes one block of up to a page (train.c keeps it in memory while it plays): the offsets of its banks (4 u16, 0: none), the
offset of the sequence (u16), the banks, with only the programs that it uses, and the sequence, which asks for banks FIRST_BANK and on.
Little-endian, like the Dreamcast. The samples get numbers from FIRST_SAMPLE on, which are empty in the third game's table."""
import struct
import sndset

BANKS, SAMPLES, SEQ = 0x5294B0, 0x5271B0, 0x52C294
STAGE_TUNES = 0x1541FA - 34         # s16 for each stage
FIRST_BANK, FIRST_SAMPLE, LAST_SAMPLE, CODE = 9, 733, 815, 4000
BLOCK = 0x4000                      # train.c has room for this


def walk(d, start, starts):
    """Every place of a track that is read: the positions of the bank numbers, and the (bank, program) of the notes"""
    todo, seen, banks, programs = [(start, 0, 0, True)], set(), set(), set()      # bank 0: see below
    end = start
    while todo:
        p, bank, prog, delta = todo.pop()
        while (p, bank, prog, delta) not in seen:
            seen.add((p, bank, prog, delta))
            if delta:
                while d[p] < 0x80:
                    p += 1
            delta = True
            ev = d[p]
            p += 1
            if ev < 0xC0:
                programs.add((bank, prog))
                p += 1
                while d[p] & 0x80:
                    p += 1
                p += 1
                end = max(end, p)
                continue
            if ev == 0xFF:
                break
            if ev == 0xC2:
                bank = d[p] & 15
                banks.add(p)
            elif ev == 0xC4:
                prog = d[p] & 127
            if ev in (0xCC, 0xCD, 0xCE):
                todo.append((p + 2 + struct.unpack_from(">h", d, p)[0], bank, prog, True))
                p += 2
                if ev == 0xCE:
                    break
            elif ev == 0xCF:
                if starts.get(d[p]):
                    todo.append((starts[d[p]], bank, prog, True))
                p += 1
                break
            elif 0xD0 <= ev <= 0xD3:
                pass
            elif 0xD8 <= ev <= 0xDB:
                todo.append((p + 2 + struct.unpack_from(">H", d, p)[0], bank, prog, True))
                p += 2
            else:
                p += sndset.ARGS.get(ev, 1)
        end = max(end, p)
    return banks, programs, end


class Tunes:
    def __init__(self, d):
        self.d, self.number = d, {}         # a sample's number there: the one here
        there = sndset.BANKS, sndset.SAMPLES, sndset.SEQ
        sndset.BANKS, sndset.SAMPLES, sndset.SEQ = BANKS, SAMPLES, SEQ
        self.need = sndset.sequences(d)     # with the notes looked at: an instrument has samples that a tune never sounds
        sndset.BANKS, sndset.SAMPLES, sndset.SEQ = there

    def sample(self, n):
        if n not in self.number:
            self.number[n] = FIRST_SAMPLE + len(self.number)
            assert self.number[n] <= LAST_SAMPLE
        return self.number[n]

    def stage(self, n):
        """The block of the tune of a stage, and the samples, by the numbers here, that sound in it"""
        d = self.d
        code = struct.unpack_from(">H", d, STAGE_TUNES + 2 * n)[0]
        s = SEQ + struct.unpack_from(">I", d, SEQ + 4 + 4 * code)[0]
        assert d[s] == 0, "not music"
        starts = {i: s + t for i, t in enumerate(struct.unpack_from(">16H", d, s + 1)) if t}
        # a track may play without choosing a bank: the voice keeps the one of the tune before, and in the tunes of the stages
        # that is always 0. train.c leaves every voice there when one of these begins
        banks, programs, end = set(), set(), s
        for t in starts.values():
            b, g, e = walk(d, t, starts)
            banks |= b
            programs |= g
            end = max(end, e)
        order = sorted({b for b, _ in programs} | {d[p] & 15 for p in banks})
        assert len(order) <= 4
        out, at = bytearray(10), []
        for b in order:
            base = struct.unpack_from(">I", d, BANKS + 4 * b)[0] - 0x6000000
            at.append(len(out))
            head, body = [0] * 128, b""
            for prog in sorted(g for k, g in programs if k == b):
                q = base + struct.unpack_from(">H", d, base + 2 * prog)[0]
                assert q != base
                head[prog] = 256 + len(body)
                while d[q] < 0x80:
                    row = d[q:q + 12]
                    n = self.sample(struct.unpack_from(">H", row, 4)[0] & 0x7FFF)
                    body += row[:4] + struct.pack("<H", n) + row[6:]
                    q += 12
                body += b"\xff\xff"
            assert len(body) % 2 == 0
            out += struct.pack("<128H", *head) + body
        seq = bytearray(d[s:end])
        for p in banks:
            seq[p - s] = FIRST_BANK + order.index(d[p] & 15)
        struct.pack_into("<5H", out, 0, *(at + [0] * (4 - len(at))), len(out))
        out += seq
        assert len(out) <= BLOCK, (n, len(out))
        return bytes(out), sorted(self.sample(i) for i in self.need[code])

    def row(self, n):
        return struct.unpack_from(">IIIi", self.d, SAMPLES + 16 * n)
