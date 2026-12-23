# Unpacks a .bz2 file. Windows can't do that alone, and PowerShell itself would need minutes, so the
# work is in C#, a language that comes with Windows. get-pc.ps1 uses this for the UEFI.
#
# How bzip2 makes a block of text small, and so what we undo here, from the last step to the first:
#   1. It sorts the block, so that equal letters come together (Burrows and Wheeler found out how to
#      go back from there).
#   2. It writes each letter as "how long ago did we see it", which gives many zeros.
#   3. Many zeros in a row become a short number.
#   4. Huffman: frequent symbols get fewer bits. There are up to 6 tables, changed every 50 symbols.
param([Parameter(Mandatory)] $From, [Parameter(Mandatory)] $To)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class Bz2 {
    static byte[] bytes; static long at; // the next bit
    static int Bits(int count) {
        int value = 0;
        for (; count > 0; count--, at++) value = value << 1 | bytes[at >> 3] >> (int)(7 - (at & 7)) & 1;
        return value;
    }
    public static void Unpack(string from, string to) {
        bytes = File.ReadAllBytes(from); at = 0;
        if (Bits(24) != 0x425A68) throw new Exception("this isn't a .bz2 file"); // "BZh"
        int room = (Bits(8) - '0') * 100000;
        using (var output = new BufferedStream(File.Create(to)))
            while (Bits(24) == 0x314159) { // each block starts with the digits of pi
                Bits(24); Bits(32); // the rest of pi, and a checksum. We check the whole file instead
                Block(output, room);
            }
    }
    static void Block(Stream output, int room) {
        Bits(1);
        int start = Bits(24), groups = Bits(16), letterCount = 0;
        var letters = new byte[256]; // which ones are in this block
        for (int i = 0; i < 16; i++) {
            if ((groups >> 15 - i & 1) == 0) continue;
            int group = Bits(16);
            for (int j = 0; j < 16; j++) if ((group >> 15 - j & 1) != 0) letters[letterCount++] = (byte)(i * 16 + j);
        }
        int tables = Bits(3), choices = Bits(15), end = letterCount + 1;
        var choice = new byte[choices];
        var recent = new byte[] {0, 1, 2, 3, 4, 5};
        for (int i = 0; i < choices; i++) {
            int back = 0;
            while (Bits(1) == 1) back++;
            choice[i] = ToFront(recent, back);
        }
        // Each table: how many symbols have 1, 2, ... 20 bits, and the symbols in that order.
        var counts = new int[tables, 21]; var symbols = new int[tables, 258];
        for (int t = 0; t < tables; t++) {
            var sizes = new int[end + 1]; int size = Bits(5), n = 0;
            for (int s = 0; s <= end; s++) {
                while (Bits(1) == 1) size += Bits(1) == 1 ? -1 : 1;
                sizes[s] = size; counts[t, size]++;
            }
            for (int bits = 1; bits <= 20; bits++)
                for (int s = 0; s <= end; s++) if (sizes[s] == bits) symbols[t, n++] = s;
        }
        var block = new uint[room]; var seen = new int[257]; // how often each letter came, one place later
        int length = 0, run = 0, step = 1;
        for (int i = 0; ; i++) {
            int t = choice[i / 50], code = 0, first = 0, before = 0, symbol;
            for (int bits = 1; ; bits++) {
                code = code << 1 | Bits(1); first <<= 1;
                int count = counts[t, bits];
                if (code - first < count) { symbol = symbols[t, before + code - first]; break; }
                first += count; before += count;
            }
            if (symbol < 2) { run += step << symbol; step <<= 1; continue; } // a part of the number of zeros
            for (; run > 0; run--) { block[length++] = letters[0]; seen[letters[0] + 1]++; }
            step = 1;
            if (symbol == end) break;
            byte letter = ToFront(letters, symbol - 1);
            block[length++] = letter; seen[letter + 1]++;
        }
        // Undo the sorting. The upper 24 bits of each place become "where the next letter is".
        for (int i = 0; i < 256; i++) seen[i + 1] += seen[i];
        for (int i = 0; i < length; i++) block[seen[(byte)block[i]]++] |= (uint)i << 8;
        // At the very end, 4 equal letters are followed by how many more come.
        uint place = block[start] >> 8; int same = 0, last = -1;
        for (int i = 0; i < length; i++) {
            uint value = block[place]; byte letter = (byte)value; place = value >> 8;
            if (same == 4) { for (int j = 0; j < letter; j++) output.WriteByte((byte)last); same = 0; last = -1; continue; }
            same = letter == last ? same + 1 : 1; last = letter;
            output.WriteByte(letter);
        }
    }
    static byte ToFront(byte[] list, int place) {
        byte value = list[place];
        Array.Copy(list, 0, list, 1, place);
        return list[0] = value;
    }
}
'@
[Bz2]::Unpack((Resolve-Path $From), $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($To))
