// SPDX-License-Identifier: MIT
// X25519 (RFC 7748 §5) for Kiln's server windows (kiln:server-ui, docs/kiln/services/server-ui.md): managed and constant-time,
// the same code in a player's game and on a server, with no platform dependency (.NET exposes no X25519). Field elements are
// sixteen 16-bit limbs held in longs (the TweetNaCl layout); every step runs the same instructions whatever the secret bits:
// the ladder swaps with a mask, the inversion's exponent is the public p - 2, and nothing branches on or indexes by a secret.
// Internal: not mod API. Tested with RFC 7748 §5.2 and §6.1.
using System.Security.Cryptography;

namespace Kiln;

internal static class X25519
{
    public const int KeySize = 32;

    private static readonly long[] A24 = [0xDB41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];  // 121665

    /// <summary>X25519(k, u) into <paramref name="output"/> (32 bytes each). The scalar is clamped and the u-coordinate's
    /// top bit is ignored, as RFC 7748 says. The result may be all zeros (a small-order u): callers that need a shared
    /// secret check that with <see cref="IsZero"/>.</summary>
    public static void ScalarMult(ReadOnlySpan<byte> scalar, ReadOnlySpan<byte> u, Span<byte> output)
    {
        if (scalar.Length != KeySize || u.Length != KeySize || output.Length != KeySize) throw new ArgumentException("X25519 takes 32-byte values");
        Span<byte> z = stackalloc byte[32];
        Span<long> x = stackalloc long[80];
        Span<long> a = stackalloc long[16], b = stackalloc long[16], c = stackalloc long[16], d = stackalloc long[16], e = stackalloc long[16], f = stackalloc long[16];
        try
        {
            scalar.CopyTo(z);
            z[31] = (byte)((z[31] & 127) | 64);
            z[0] &= 248;
            Unpack(x[..16], u);
            for (var i = 0; i < 16; i++)
            {
                b[i] = x[i];
                d[i] = a[i] = c[i] = 0;
            }
            a[0] = d[0] = 1;
            for (var i = 254; i >= 0; --i)
            {
                var r = (z[i >> 3] >> (i & 7)) & 1;
                Swap(a, b, r);
                Swap(c, d, r);
                Add(e, a, c);
                Sub(a, a, c);
                Add(c, b, d);
                Sub(b, b, d);
                Square(d, e);
                Square(f, a);
                Mul(a, c, a);
                Mul(c, b, e);
                Add(e, a, c);
                Sub(a, a, c);
                Square(b, a);
                Sub(c, d, f);
                Mul(a, c, A24);
                Add(a, a, d);
                Mul(c, c, a);
                Mul(a, d, f);
                Mul(d, b, x[..16]);
                Square(b, e);
                Swap(a, b, r);
                Swap(c, d, r);
            }
            for (var i = 0; i < 16; i++)
            {
                x[i + 16] = a[i];
                x[i + 32] = c[i];
                x[i + 48] = b[i];
                x[i + 64] = d[i];
            }
            Invert(x.Slice(32, 16), x.Slice(32, 16));
            Mul(x.Slice(16, 16), x.Slice(16, 16), x.Slice(32, 16));
            Pack(output, x.Slice(16, 16));
        }
        finally
        {
            CryptographicOperations.ZeroMemory(z);
            x.Clear();
            a.Clear();
            b.Clear();
            c.Clear();
            d.Clear();
            e.Clear();
            f.Clear();
        }
    }

    /// <summary>The public key of a private key: X25519(k, 9).</summary>
    public static void PublicKey(ReadOnlySpan<byte> privateKey, Span<byte> publicKey)
    {
        Span<byte> nine = stackalloc byte[32];
        nine.Clear();
        nine[0] = 9;
        ScalarMult(privateKey, nine, publicKey);
    }

    /// <summary>A fresh private key from the system's random number generator.</summary>
    public static void NewPrivateKey(Span<byte> privateKey)
    {
        if (privateKey.Length != KeySize) throw new ArgumentException("an X25519 private key is 32 bytes");
        RandomNumberGenerator.Fill(privateKey);
    }

    /// <summary>True when every byte is zero, in time that does not depend on the bytes.</summary>
    public static bool IsZero(ReadOnlySpan<byte> value)
    {
        var acc = 0;
        foreach (var v in value) acc |= v;
        return ((acc - 1) >> 8 & 1) == 1;
    }

    // ---- GF(2^255 - 19), 16 limbs of 16 bits -------------------------------------------------------------------------

    private static void Carry(Span<long> o)
    {
        for (var i = 0; i < 16; i++)
        {
            o[i] += 1L << 16;
            var c = o[i] >> 16;
            if (i < 15) o[i + 1] += c - 1;
            else o[0] += 38 * (c - 1);
            o[i] -= c << 16;
        }
    }

    // swaps p and q when b is 1, leaves them when it is 0: the same instructions either way
    private static void Swap(Span<long> p, Span<long> q, int b)
    {
        var c = ~((long)b - 1);
        for (var i = 0; i < 16; i++)
        {
            var t = c & (p[i] ^ q[i]);
            p[i] ^= t;
            q[i] ^= t;
        }
    }

    private static void Pack(Span<byte> o, ReadOnlySpan<long> n)
    {
        Span<long> m = stackalloc long[16], t = stackalloc long[16];
        n.CopyTo(t);
        Carry(t);
        Carry(t);
        Carry(t);
        for (var j = 0; j < 2; j++)
        {
            m[0] = t[0] - 0xffed;
            for (var i = 1; i < 15; i++)
            {
                m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
                m[i - 1] &= 0xffff;
            }
            m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
            var b = (int)((m[15] >> 16) & 1);
            m[14] &= 0xffff;
            Swap(t, m, 1 - b);
        }
        for (var i = 0; i < 16; i++)
        {
            o[2 * i] = (byte)(t[i] & 0xff);
            o[2 * i + 1] = (byte)(t[i] >> 8);
        }
        m.Clear();
        t.Clear();
    }

    private static void Unpack(Span<long> o, ReadOnlySpan<byte> n)
    {
        for (var i = 0; i < 16; i++) o[i] = n[2 * i] + ((long)n[2 * i + 1] << 8);
        o[15] &= 0x7fff;
    }

    private static void Add(Span<long> o, ReadOnlySpan<long> a, ReadOnlySpan<long> b)
    {
        for (var i = 0; i < 16; i++) o[i] = a[i] + b[i];
    }

    private static void Sub(Span<long> o, ReadOnlySpan<long> a, ReadOnlySpan<long> b)
    {
        for (var i = 0; i < 16; i++) o[i] = a[i] - b[i];
    }

    private static void Mul(Span<long> o, ReadOnlySpan<long> a, ReadOnlySpan<long> b)
    {
        Span<long> t = stackalloc long[31];
        t.Clear();
        for (var i = 0; i < 16; i++)
            for (var j = 0; j < 16; j++)
                t[i + j] += a[i] * b[j];
        for (var i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
        t[..16].CopyTo(o);
        Carry(o);
        Carry(o);
        t.Clear();
    }

    private static void Square(Span<long> o, ReadOnlySpan<long> a) => Mul(o, a, a);

    // i^(p - 2): the exponent is public, so the branch on its bits is too
    private static void Invert(Span<long> o, ReadOnlySpan<long> i)
    {
        Span<long> c = stackalloc long[16];
        i.CopyTo(c);
        for (var a = 253; a >= 0; a--)
        {
            Square(c, c);
            if (a != 2 && a != 4) Mul(c, c, i);
        }
        c.CopyTo(o);
        c.Clear();
    }
}
