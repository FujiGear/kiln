// SPDX-License-Identifier: MIT
// ChaCha20-Poly1305 (RFC 8439 §2.8, the AEAD) for Kiln's server windows: managed, so that a player's game under Wine and a
// server have the same code (.NET's ChaCha20Poly1305 depends on the platform: IsSupported may be false there). ChaCha20 is
// adds, xors and rotations of 32-bit words; Poly1305 is the 26-bit-limb form with 64-bit products and a final selection by
// mask; the tag is compared with CryptographicOperations.FixedTimeEquals. Nothing branches on or indexes by a secret.
// Internal: not mod API. Tested with RFC 8439 §2.8.2.
using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;

namespace Kiln;

internal static class ChaChaPoly
{
    public const int KeySize = 32, NonceSize = 12, TagSize = 16;

    /// <summary>Encrypts <paramref name="plaintext"/> into <paramref name="ciphertext"/> (the same length) and writes the
    /// tag over <paramref name="aad"/> and the ciphertext into <paramref name="tag"/>.</summary>
    public static void Seal(ReadOnlySpan<byte> key, ReadOnlySpan<byte> nonce, ReadOnlySpan<byte> plaintext, ReadOnlySpan<byte> aad, Span<byte> ciphertext, Span<byte> tag)
    {
        Check(key, nonce);
        if (ciphertext.Length != plaintext.Length || tag.Length != TagSize) throw new ArgumentException("ciphertext is the plaintext's length, the tag 16 bytes");
        Span<byte> polyKey = stackalloc byte[32];
        try
        {
            PolyKey(key, nonce, polyKey);
            Xor(key, nonce, 1, plaintext, ciphertext);
            Mac(polyKey, aad, ciphertext, tag);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(polyKey);
        }
    }

    /// <summary>Checks the tag and, when it is right, decrypts into <paramref name="plaintext"/>. False (and nothing
    /// written) when the tag is wrong.</summary>
    public static bool Open(ReadOnlySpan<byte> key, ReadOnlySpan<byte> nonce, ReadOnlySpan<byte> ciphertext, ReadOnlySpan<byte> tag, ReadOnlySpan<byte> aad, Span<byte> plaintext)
    {
        Check(key, nonce);
        if (plaintext.Length != ciphertext.Length || tag.Length != TagSize) return false;
        Span<byte> polyKey = stackalloc byte[32];
        Span<byte> want = stackalloc byte[TagSize];
        try
        {
            PolyKey(key, nonce, polyKey);
            Mac(polyKey, aad, ciphertext, want);
            if (!CryptographicOperations.FixedTimeEquals(want, tag)) return false;
            Xor(key, nonce, 1, ciphertext, plaintext);
            return true;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(polyKey);
            CryptographicOperations.ZeroMemory(want);
        }
    }

    private static void Check(ReadOnlySpan<byte> key, ReadOnlySpan<byte> nonce)
    {
        if (key.Length != KeySize || nonce.Length != NonceSize) throw new ArgumentException("ChaCha20-Poly1305 takes a 32-byte key and a 12-byte nonce");
    }

    // ---- ChaCha20 (RFC 8439 §2.3-2.4) --------------------------------------------------------------------------------

    private static void QuarterRound(Span<uint> x, int a, int b, int c, int d)
    {
        x[a] += x[b]; x[d] = BitOperations.RotateLeft(x[d] ^ x[a], 16);
        x[c] += x[d]; x[b] = BitOperations.RotateLeft(x[b] ^ x[c], 12);
        x[a] += x[b]; x[d] = BitOperations.RotateLeft(x[d] ^ x[a], 8);
        x[c] += x[d]; x[b] = BitOperations.RotateLeft(x[b] ^ x[c], 7);
    }

    /// <summary>One 64-byte ChaCha20 block of key, counter and nonce.</summary>
    internal static void Block(ReadOnlySpan<byte> key, uint counter, ReadOnlySpan<byte> nonce, Span<byte> output)
    {
        Span<uint> s = stackalloc uint[16];
        Span<uint> x = stackalloc uint[16];
        s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
        for (var i = 0; i < 8; i++) s[4 + i] = BinaryPrimitives.ReadUInt32LittleEndian(key[(4 * i)..]);
        s[12] = counter;
        for (var i = 0; i < 3; i++) s[13 + i] = BinaryPrimitives.ReadUInt32LittleEndian(nonce[(4 * i)..]);
        s.CopyTo(x);
        for (var i = 0; i < 10; i++)
        {
            QuarterRound(x, 0, 4, 8, 12);
            QuarterRound(x, 1, 5, 9, 13);
            QuarterRound(x, 2, 6, 10, 14);
            QuarterRound(x, 3, 7, 11, 15);
            QuarterRound(x, 0, 5, 10, 15);
            QuarterRound(x, 1, 6, 11, 12);
            QuarterRound(x, 2, 7, 8, 13);
            QuarterRound(x, 3, 4, 9, 14);
        }
        for (var i = 0; i < 16; i++) BinaryPrimitives.WriteUInt32LittleEndian(output[(4 * i)..], x[i] + s[i]);
        s.Clear();
        x.Clear();
    }

    private static void Xor(ReadOnlySpan<byte> key, ReadOnlySpan<byte> nonce, uint counter, ReadOnlySpan<byte> input, Span<byte> output)
    {
        Span<byte> ks = stackalloc byte[64];
        for (var off = 0; off < input.Length; off += 64, counter++)
        {
            Block(key, counter, nonce, ks);
            var n = Math.Min(64, input.Length - off);
            for (var i = 0; i < n; i++) output[off + i] = (byte)(input[off + i] ^ ks[i]);
        }
        CryptographicOperations.ZeroMemory(ks);
    }

    private static void PolyKey(ReadOnlySpan<byte> key, ReadOnlySpan<byte> nonce, Span<byte> polyKey)
    {
        Span<byte> block = stackalloc byte[64];
        Block(key, 0, nonce, block);
        block[..32].CopyTo(polyKey);
        CryptographicOperations.ZeroMemory(block);
    }

    // ---- Poly1305 (RFC 8439 §2.5) over the AEAD's layout (§2.8) ------------------------------------------------------

    private static void Mac(ReadOnlySpan<byte> polyKey, ReadOnlySpan<byte> aad, ReadOnlySpan<byte> ciphertext, Span<byte> tag)
    {
        var p = new Poly1305(polyKey);
        p.Update(aad, pad: true);
        p.Update(ciphertext, pad: true);
        Span<byte> lengths = stackalloc byte[16];
        BinaryPrimitives.WriteUInt64LittleEndian(lengths, (ulong)aad.Length);
        BinaryPrimitives.WriteUInt64LittleEndian(lengths[8..], (ulong)ciphertext.Length);
        p.Update(lengths, pad: false);
        p.Finish(tag);
    }

    /// <summary>Poly1305 with 26-bit limbs (the 32-bit "donna" form): every block takes the same steps.</summary>
    internal struct Poly1305
    {
        private uint _r0, _r1, _r2, _r3, _r4, _s1, _s2, _s3, _s4;
        private uint _h0, _h1, _h2, _h3, _h4;
        private uint _p0, _p1, _p2, _p3;

        public Poly1305(ReadOnlySpan<byte> key)
        {
            _r0 = BinaryPrimitives.ReadUInt32LittleEndian(key) & 0x3ffffff;
            _r1 = (BinaryPrimitives.ReadUInt32LittleEndian(key[3..]) >> 2) & 0x3ffff03;
            _r2 = (BinaryPrimitives.ReadUInt32LittleEndian(key[6..]) >> 4) & 0x3ffc0ff;
            _r3 = (BinaryPrimitives.ReadUInt32LittleEndian(key[9..]) >> 6) & 0x3f03fff;
            _r4 = (BinaryPrimitives.ReadUInt32LittleEndian(key[12..]) >> 8) & 0x00fffff;
            _s1 = _r1 * 5; _s2 = _r2 * 5; _s3 = _r3 * 5; _s4 = _r4 * 5;
            _h0 = _h1 = _h2 = _h3 = _h4 = 0;
            _p0 = BinaryPrimitives.ReadUInt32LittleEndian(key[16..]);
            _p1 = BinaryPrimitives.ReadUInt32LittleEndian(key[20..]);
            _p2 = BinaryPrimitives.ReadUInt32LittleEndian(key[24..]);
            _p3 = BinaryPrimitives.ReadUInt32LittleEndian(key[28..]);
        }

        /// <summary>The message's bytes, 16 at a time; with <paramref name="pad"/> the last short block is padded with zeros
        /// to 16 (the AEAD's layout), else it ends with the 0x01 marker (plain Poly1305).</summary>
        public void Update(ReadOnlySpan<byte> m, bool pad)
        {
            Span<byte> last = stackalloc byte[16];
            while (m.Length >= 16)
            {
                Blocks(m[..16], 1u << 24);
                m = m[16..];
            }
            if (m.Length == 0) return;
            last.Clear();
            m.CopyTo(last);
            if (pad) Blocks(last, 1u << 24);
            else
            {
                last[m.Length] = 1;
                Blocks(last, 0);
            }
            CryptographicOperations.ZeroMemory(last);
        }

        private void Blocks(ReadOnlySpan<byte> m, uint hibit)
        {
            var h0 = _h0 + (BinaryPrimitives.ReadUInt32LittleEndian(m) & 0x3ffffff);
            var h1 = _h1 + ((BinaryPrimitives.ReadUInt32LittleEndian(m[3..]) >> 2) & 0x3ffffff);
            var h2 = _h2 + ((BinaryPrimitives.ReadUInt32LittleEndian(m[6..]) >> 4) & 0x3ffffff);
            var h3 = _h3 + ((BinaryPrimitives.ReadUInt32LittleEndian(m[9..]) >> 6) & 0x3ffffff);
            var h4 = _h4 + ((BinaryPrimitives.ReadUInt32LittleEndian(m[12..]) >> 8) | hibit);

            ulong d0 = (ulong)h0 * _r0 + (ulong)h1 * _s4 + (ulong)h2 * _s3 + (ulong)h3 * _s2 + (ulong)h4 * _s1;
            ulong d1 = (ulong)h0 * _r1 + (ulong)h1 * _r0 + (ulong)h2 * _s4 + (ulong)h3 * _s3 + (ulong)h4 * _s2;
            ulong d2 = (ulong)h0 * _r2 + (ulong)h1 * _r1 + (ulong)h2 * _r0 + (ulong)h3 * _s4 + (ulong)h4 * _s3;
            ulong d3 = (ulong)h0 * _r3 + (ulong)h1 * _r2 + (ulong)h2 * _r1 + (ulong)h3 * _r0 + (ulong)h4 * _s4;
            ulong d4 = (ulong)h0 * _r4 + (ulong)h1 * _r3 + (ulong)h2 * _r2 + (ulong)h3 * _r1 + (ulong)h4 * _r0;

            uint c = (uint)(d0 >> 26); h0 = (uint)d0 & 0x3ffffff;
            d1 += c; c = (uint)(d1 >> 26); h1 = (uint)d1 & 0x3ffffff;
            d2 += c; c = (uint)(d2 >> 26); h2 = (uint)d2 & 0x3ffffff;
            d3 += c; c = (uint)(d3 >> 26); h3 = (uint)d3 & 0x3ffffff;
            d4 += c; c = (uint)(d4 >> 26); h4 = (uint)d4 & 0x3ffffff;
            h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
            h1 += c;
            _h0 = h0; _h1 = h1; _h2 = h2; _h3 = h3; _h4 = h4;
        }

        public void Finish(Span<byte> tag)
        {
            uint h0 = _h0, h1 = _h1, h2 = _h2, h3 = _h3, h4 = _h4;
            uint c = h1 >> 26; h1 &= 0x3ffffff;
            h2 += c; c = h2 >> 26; h2 &= 0x3ffffff;
            h3 += c; c = h3 >> 26; h3 &= 0x3ffffff;
            h4 += c; c = h4 >> 26; h4 &= 0x3ffffff;
            h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
            h1 += c;

            // g = h + -p; take g when h >= p, by mask
            uint g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
            uint g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
            uint g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
            uint g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
            uint g4 = h4 + c - (1u << 26);

            uint mask = (g4 >> 31) - 1;  // all ones when g4 did not go negative (h >= p)
            g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
            mask = ~mask;
            h0 = (h0 & mask) | g0;
            h1 = (h1 & mask) | g1;
            h2 = (h2 & mask) | g2;
            h3 = (h3 & mask) | g3;
            h4 = (h4 & mask) | g4;

            // h %= 2^128, then + the key's second half
            h0 = (h0 | (h1 << 26)) & 0xffffffff;
            h1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffff;
            h2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffff;
            h3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffff;

            ulong f = (ulong)h0 + _p0; h0 = (uint)f;
            f = (ulong)h1 + _p1 + (f >> 32); h1 = (uint)f;
            f = (ulong)h2 + _p2 + (f >> 32); h2 = (uint)f;
            f = (ulong)h3 + _p3 + (f >> 32); h3 = (uint)f;

            BinaryPrimitives.WriteUInt32LittleEndian(tag, h0);
            BinaryPrimitives.WriteUInt32LittleEndian(tag[4..], h1);
            BinaryPrimitives.WriteUInt32LittleEndian(tag[8..], h2);
            BinaryPrimitives.WriteUInt32LittleEndian(tag[12..], h3);
            _r0 = _r1 = _r2 = _r3 = _r4 = _s1 = _s2 = _s3 = _s4 = 0;
            _h0 = _h1 = _h2 = _h3 = _h4 = 0;
            _p0 = _p1 = _p2 = _p3 = 0;
        }
    }
}
