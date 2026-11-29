// SPDX-License-Identifier: MIT
// HPKE (RFC 9180), mode_base, one suite only: DHKEM(X25519, HKDF-SHA256) / HKDF-SHA256 / ChaCha20-Poly1305 (KEM 0x0020,
// KDF 0x0001, AEAD 0x0003), single-shot (one message per encapsulation: sequence 0). Kiln's server windows seal each Secret
// field to the server's key with it and each Sensitive link to the client's (docs/kiln/services/server-ui.md "Secrets").
// HKDF is RFC 5869 over .NET's HMACSHA256. Internal: not mod API. Tested with RFC 9180 Appendix A.2 (this suite).
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace Kiln;

internal static class Hkdf
{
    public const int HashSize = 32;

    /// <summary>HKDF-Extract: HMAC-SHA256(salt, ikm); an empty salt is 32 zero bytes.</summary>
    public static void Extract(ReadOnlySpan<byte> salt, ReadOnlySpan<byte> ikm, Span<byte> prk)
    {
        Span<byte> zeros = stackalloc byte[HashSize];
        zeros.Clear();
        HMACSHA256.HashData(salt.IsEmpty ? zeros : salt, ikm, prk);
    }

    /// <summary>HKDF-Expand: <paramref name="output"/>.Length bytes (at most 255 * 32) from a PRK and an info.</summary>
    public static void Expand(ReadOnlySpan<byte> prk, ReadOnlySpan<byte> info, Span<byte> output)
    {
        if (output.Length > 255 * HashSize) throw new ArgumentException("HKDF-Expand gives at most 8160 bytes");
        var buf = new byte[HashSize + info.Length + 1];
        Span<byte> t = stackalloc byte[HashSize];
        try
        {
            var prev = 0;
            var done = 0;
            for (byte i = 1; done < output.Length; i++)
            {
                t[..prev].CopyTo(buf);
                info.CopyTo(buf.AsSpan(prev));
                buf[prev + info.Length] = i;
                HMACSHA256.HashData(prk, buf.AsSpan(0, prev + info.Length + 1), t);
                var n = Math.Min(HashSize, output.Length - done);
                t[..n].CopyTo(output[done..]);
                done += n;
                prev = HashSize;
            }
        }
        finally
        {
            CryptographicOperations.ZeroMemory(buf);
            CryptographicOperations.ZeroMemory(t);
        }
    }
}

internal static class Hpke
{
    public const ushort KemId = 0x0020, KdfId = 0x0001, AeadId = 0x0003;
    public const int EncSize = 32, KeySize = 32, NonceSize = 12, TagSize = 16, SecretSize = 32;

    private static readonly byte[] Version = Encoding.ASCII.GetBytes("HPKE-v1");
    private static readonly byte[] KemSuite = [(byte)'K', (byte)'E', (byte)'M', 0x00, 0x20];
    private static readonly byte[] Suite = [(byte)'H', (byte)'P', (byte)'K', (byte)'E', 0x00, 0x20, 0x00, 0x01, 0x00, 0x03];

    /// <summary>The ciphertext size of a plaintext: enc (32) + the plaintext + the tag (16).</summary>
    public static int SealedSize(int plaintext) => EncSize + plaintext + TagSize;

    // ---- the KEM (RFC 9180 §4.1, §7.1.3) ----------------------------------------------------------------------------

    internal static void LabeledExtract(ReadOnlySpan<byte> suite, ReadOnlySpan<byte> salt, string label, ReadOnlySpan<byte> ikm, Span<byte> prk)
    {
        var l = Encoding.ASCII.GetBytes(label);
        var labeled = new byte[Version.Length + suite.Length + l.Length + ikm.Length];
        try
        {
            Version.CopyTo(labeled, 0);
            suite.CopyTo(labeled.AsSpan(Version.Length));
            l.CopyTo(labeled, Version.Length + suite.Length);
            ikm.CopyTo(labeled.AsSpan(Version.Length + suite.Length + l.Length));
            Hkdf.Extract(salt, labeled, prk);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(labeled);
        }
    }

    internal static void LabeledExpand(ReadOnlySpan<byte> suite, ReadOnlySpan<byte> prk, string label, ReadOnlySpan<byte> info, Span<byte> output)
    {
        var l = Encoding.ASCII.GetBytes(label);
        var labeled = new byte[2 + Version.Length + suite.Length + l.Length + info.Length];
        try
        {
            BinaryPrimitives.WriteUInt16BigEndian(labeled, (ushort)output.Length);
            Version.CopyTo(labeled, 2);
            suite.CopyTo(labeled.AsSpan(2 + Version.Length));
            l.CopyTo(labeled, 2 + Version.Length + suite.Length);
            info.CopyTo(labeled.AsSpan(2 + Version.Length + suite.Length + l.Length));
            Hkdf.Expand(prk, labeled, output);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(labeled);
        }
    }

    /// <summary>DeriveKeyPair(ikm) for X25519 (§7.1.3): the private key; the public key from <see cref="X25519.PublicKey"/>.</summary>
    public static void DeriveKeyPair(ReadOnlySpan<byte> ikm, Span<byte> privateKey, Span<byte> publicKey)
    {
        Span<byte> prk = stackalloc byte[Hkdf.HashSize];
        try
        {
            LabeledExtract(KemSuite, [], "dkp_prk", ikm, prk);
            LabeledExpand(KemSuite, prk, "sk", [], privateKey[..KeySize]);
            X25519.PublicKey(privateKey, publicKey);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(prk);
        }
    }

    // ExtractAndExpand(dh, kem_context)
    private static void SharedSecret(ReadOnlySpan<byte> dh, ReadOnlySpan<byte> enc, ReadOnlySpan<byte> pkR, Span<byte> secret)
    {
        Span<byte> prk = stackalloc byte[Hkdf.HashSize];
        Span<byte> context = stackalloc byte[EncSize + KeySize];
        try
        {
            enc.CopyTo(context);
            pkR.CopyTo(context[EncSize..]);
            LabeledExtract(KemSuite, [], "eae_prk", dh, prk);
            LabeledExpand(KemSuite, prk, "shared_secret", context, secret);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(prk);
        }
    }

    /// <summary>Encap(pkR) with the ephemeral private key <paramref name="skE"/> (fresh and random in use; RFC 9180's in the
    /// vector tests): enc and the shared secret. False when the Diffie-Hellman result is all zeros (a small-order key).</summary>
    internal static bool Encap(ReadOnlySpan<byte> pkR, ReadOnlySpan<byte> skE, Span<byte> enc, Span<byte> sharedSecret)
    {
        Span<byte> dh = stackalloc byte[KeySize];
        try
        {
            X25519.PublicKey(skE, enc);
            X25519.ScalarMult(skE, pkR, dh);
            if (X25519.IsZero(dh)) return false;
            SharedSecret(dh, enc, pkR, sharedSecret);
            return true;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(dh);
        }
    }

    /// <summary>Decap(enc, skR): the shared secret; false when the Diffie-Hellman result is all zeros. <paramref name="knownPkR"/>
    /// is skR's public key when the caller keeps it (one scalar multiplication fewer per open), else empty.</summary>
    internal static bool Decap(ReadOnlySpan<byte> enc, ReadOnlySpan<byte> skR, Span<byte> sharedSecret, ReadOnlySpan<byte> knownPkR = default)
    {
        Span<byte> dh = stackalloc byte[KeySize];
        Span<byte> pkR = stackalloc byte[KeySize];
        try
        {
            X25519.ScalarMult(skR, enc, dh);
            if (X25519.IsZero(dh)) return false;
            if (knownPkR.Length == KeySize) knownPkR.CopyTo(pkR);
            else X25519.PublicKey(skR, pkR);
            SharedSecret(dh, enc, pkR, sharedSecret);
            return true;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(dh);
        }
    }

    // ---- the key schedule (§5.1), mode_base, no PSK ------------------------------------------------------------------

    /// <summary>KeySchedule(mode_base, shared_secret, info, "", ""): the AEAD key and base nonce (the exporter secret is not
    /// used here and is returned only for the vector tests).</summary>
    internal static void KeySchedule(ReadOnlySpan<byte> sharedSecret, ReadOnlySpan<byte> info, Span<byte> key, Span<byte> baseNonce, Span<byte> exporterSecret = default)
    {
        Span<byte> context = stackalloc byte[1 + 2 * Hkdf.HashSize];
        Span<byte> secret = stackalloc byte[Hkdf.HashSize];
        try
        {
            context[0] = 0;  // mode_base
            LabeledExtract(Suite, [], "psk_id_hash", [], context.Slice(1, Hkdf.HashSize));
            LabeledExtract(Suite, [], "info_hash", info, context.Slice(1 + Hkdf.HashSize, Hkdf.HashSize));
            LabeledExtract(Suite, sharedSecret, "secret", [], secret);
            LabeledExpand(Suite, secret, "key", context, key[..KeySize]);
            LabeledExpand(Suite, secret, "base_nonce", context, baseNonce[..NonceSize]);
            if (!exporterSecret.IsEmpty) LabeledExpand(Suite, secret, "exp", context, exporterSecret[..Hkdf.HashSize]);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(secret);
        }
    }

    internal static byte[] KeyScheduleContextForTests(ReadOnlySpan<byte> info)
    {
        var context = new byte[1 + 2 * Hkdf.HashSize];
        LabeledExtract(Suite, [], "psk_id_hash", [], context.AsSpan(1, Hkdf.HashSize));
        LabeledExtract(Suite, [], "info_hash", info, context.AsSpan(1 + Hkdf.HashSize, Hkdf.HashSize));
        return context;
    }

    // ---- single-shot seal and open -----------------------------------------------------------------------------------

    /// <summary>SealBase(pkR, info, aad, pt) with a fresh random ephemeral key: enc || ciphertext || tag into
    /// <paramref name="output"/> (<see cref="SealedSize"/> bytes).</summary>
    public static void Seal(ReadOnlySpan<byte> pkR, ReadOnlySpan<byte> info, ReadOnlySpan<byte> aad, ReadOnlySpan<byte> plaintext, Span<byte> output)
    {
        Span<byte> skE = stackalloc byte[KeySize];
        try
        {
            for (var tries = 0; ; tries++)
            {
                X25519.NewPrivateKey(skE);
                if (SealWith(pkR, skE, info, aad, plaintext, output)) return;
                // only a small-order recipient key gives an all-zero secret, and every ephemeral key gives it then
                if (tries >= 1) throw new CryptographicException("the recipient's key is not a usable X25519 key");
            }
        }
        finally
        {
            CryptographicOperations.ZeroMemory(skE);
        }
    }

    /// <summary>The seal with a given ephemeral private key (the vector tests); false for a small-order recipient key.</summary>
    internal static bool SealWith(ReadOnlySpan<byte> pkR, ReadOnlySpan<byte> skE, ReadOnlySpan<byte> info, ReadOnlySpan<byte> aad, ReadOnlySpan<byte> plaintext, Span<byte> output)
    {
        if (pkR.Length != KeySize) throw new ArgumentException("an X25519 public key is 32 bytes");
        if (output.Length != SealedSize(plaintext.Length)) throw new ArgumentException("the output is enc + plaintext + tag");
        Span<byte> shared = stackalloc byte[SecretSize];
        Span<byte> key = stackalloc byte[KeySize];
        Span<byte> nonce = stackalloc byte[NonceSize];
        try
        {
            if (!Encap(pkR, skE, output[..EncSize], shared)) return false;
            KeySchedule(shared, info, key, nonce);
            // sequence 0: the nonce is the base nonce
            ChaChaPoly.Seal(key, nonce, plaintext, aad, output.Slice(EncSize, plaintext.Length), output.Slice(EncSize + plaintext.Length, TagSize));
            return true;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(shared);
            CryptographicOperations.ZeroMemory(key);
            CryptographicOperations.ZeroMemory(nonce);
        }
    }

    /// <summary>OpenBase(enc, skR, info, aad, ct): the plaintext into <paramref name="plaintext"/>
    /// (<paramref name="sealedMessage"/>.Length - 48 bytes). False for anything that is not a seal of this suite to this key
    /// with this info and aad (nothing is written then). <paramref name="pkR"/>: skR's public key when the caller keeps it
    /// (it must be that key: it goes into the KEM context), else empty.</summary>
    public static bool Open(ReadOnlySpan<byte> skR, ReadOnlySpan<byte> info, ReadOnlySpan<byte> aad, ReadOnlySpan<byte> sealedMessage, Span<byte> plaintext,
        ReadOnlySpan<byte> pkR = default)
    {
        if (skR.Length != KeySize || sealedMessage.Length < EncSize + TagSize) return false;
        var n = sealedMessage.Length - EncSize - TagSize;
        if (plaintext.Length != n) return false;
        Span<byte> shared = stackalloc byte[SecretSize];
        Span<byte> key = stackalloc byte[KeySize];
        Span<byte> nonce = stackalloc byte[NonceSize];
        try
        {
            if (!Decap(sealedMessage[..EncSize], skR, shared, pkR)) return false;
            KeySchedule(shared, info, key, nonce);
            return ChaChaPoly.Open(key, nonce, sealedMessage.Slice(EncSize, n), sealedMessage.Slice(EncSize + n, TagSize), aad, plaintext);
        }
        finally
        {
            CryptographicOperations.ZeroMemory(shared);
            CryptographicOperations.ZeroMemory(key);
            CryptographicOperations.ZeroMemory(nonce);
        }
    }
}
