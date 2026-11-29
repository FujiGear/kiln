// SPDX-License-Identifier: MIT
// The crypto of Kiln's server windows (Kiln.Blocks ServerUi/Crypto, docs/kiln/services/server-ui.md "Secrets") against the
// RFCs' own vectors: X25519 (RFC 7748 §5.2 and §6.1), ChaCha20-Poly1305 (RFC 8439 §2.8.2, and §2.5.2 for Poly1305 alone),
// HKDF-SHA256 (RFC 5869 A.1) and HPKE mode_base DHKEM(X25519, HKDF-SHA256) / HKDF-SHA256 / ChaCha20-Poly1305 (RFC 9180
// A.2.1: the key pairs from ikmE/ikmR, the shared secret, the key schedule, the first sealed message). Then what the wire
// relies on: a changed byte anywhere fails to open, and a small-order key is refused.
using System.Text;
using Xunit;

namespace Kiln.BlockTests;

public sealed class ServerUiCryptoTests
{
    private static byte[] H(string hex) => Convert.FromHexString(hex.Replace(" ", "").Replace(":", ""));
    private static string Hex(ReadOnlySpan<byte> b) => Convert.ToHexStringLower(b);

    private static byte[] X(string k, string u)
    {
        var o = new byte[32];
        X25519.ScalarMult(H(k), H(u), o);
        return o;
    }

    [Fact]
    public void X25519_matches_RFC_7748_section_5_2()
    {
        Assert.Equal("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552",
            Hex(X("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c")));
        // the u-coordinate's top bit is set here: it is ignored
        Assert.Equal("95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957",
            Hex(X("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493")));
    }

    [Fact]
    public void X25519_iterated_1_and_1000_times_matches_RFC_7748_section_5_2()
    {
        var k = new byte[32];
        var u = new byte[32];
        k[0] = u[0] = 9;
        var r = new byte[32];
        for (var i = 1; i <= 1000; i++)
        {
            X25519.ScalarMult(k, u, r);
            k.CopyTo(u, 0);
            r.CopyTo(k, 0);
            if (i == 1) Assert.Equal("422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079", Hex(k));
        }
        Assert.Equal("684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51", Hex(k));
    }

    [Fact]
    public void X25519_Diffie_Hellman_matches_RFC_7748_section_6_1()
    {
        var a = H("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
        var b = H("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
        var pa = new byte[32];
        var pb = new byte[32];
        X25519.PublicKey(a, pa);
        X25519.PublicKey(b, pb);
        Assert.Equal("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", Hex(pa));
        Assert.Equal("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", Hex(pb));
        var k1 = new byte[32];
        var k2 = new byte[32];
        X25519.ScalarMult(a, pb, k1);
        X25519.ScalarMult(b, pa, k2);
        Assert.Equal("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", Hex(k1));
        Assert.Equal(Hex(k1), Hex(k2));
    }

    [Fact]
    public void ChaCha20_Poly1305_matches_RFC_8439_section_2_8_2_and_refuses_any_changed_byte()
    {
        var pt = Encoding.ASCII.GetBytes("Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.");
        var aad = H("50515253c0c1c2c3c4c5c6c7");
        var key = H("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
        var nonce = H("070000004041424344454647");
        var ct = new byte[pt.Length];
        var tag = new byte[16];
        ChaChaPoly.Seal(key, nonce, pt, aad, ct, tag);
        Assert.Equal("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b" +
                     "1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc" +
                     "3ff4def08e4b7a9de576d26586cec64b6116", Hex(ct));
        Assert.Equal("1ae10b594f09e26a7e902ecbd0600691", Hex(tag));
        var back = new byte[pt.Length];
        Assert.True(ChaChaPoly.Open(key, nonce, ct, tag, aad, back));
        Assert.Equal(pt, back);
        // a flipped bit in the ciphertext, the tag or the aad: refused, and nothing written
        foreach (var (c2, t2, a2) in new[] { (Flip(ct, 7), tag, aad), (ct, Flip(tag, 15), aad), (ct, tag, Flip(aad, 0)) })
        {
            var none = new byte[pt.Length];
            Assert.False(ChaChaPoly.Open(key, nonce, c2, t2, a2, none));
            Assert.All(none, b => Assert.Equal(0, b));
        }
    }

    [Fact]
    public void Poly1305_alone_matches_RFC_8439_section_2_5_2()
    {
        var key = H("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
        var p = new ChaChaPoly.Poly1305(key);
        p.Update(Encoding.ASCII.GetBytes("Cryptographic Forum Research Group"), pad: false);
        var tag = new byte[16];
        p.Finish(tag);
        Assert.Equal("a8061dc1305136c6c22b8baf0c0127a9", Hex(tag));
    }

    [Fact]
    public void ChaCha20_block_matches_RFC_8439_section_2_3_2()
    {
        var o = new byte[64];
        ChaChaPoly.Block(H("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"), 1, H("000000090000004a00000000"), o);
        Assert.Equal("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e" +
                     "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e", Hex(o));
    }

    [Fact]
    public void HKDF_SHA256_matches_RFC_5869_test_case_1()
    {
        var prk = new byte[32];
        Hkdf.Extract(H("000102030405060708090a0b0c"), H("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b"), prk);
        Assert.Equal("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5", Hex(prk));
        var okm = new byte[42];
        Hkdf.Expand(prk, H("f0f1f2f3f4f5f6f7f8f9"), okm);
        Assert.Equal("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", Hex(okm));
    }

    // RFC 9180 A.2.1: DHKEM(X25519, HKDF-SHA256), HKDF-SHA256, ChaCha20Poly1305, mode_base
    private static readonly byte[] Info = H("4f6465206f6e2061204772656369616e2055726e");
    private static readonly byte[] IkmE = H("909a9b35d3dc4713a5e72a4da274b55d3d3821a37e5d099e74a647db583a904b");
    private static readonly byte[] IkmR = H("1ac01f181fdf9f352797655161c58b75c656a6cc2716dcb66372da835542e1df");

    [Fact]
    public void HPKE_A_2_1_key_pairs_shared_secret_and_key_schedule()
    {
        var skE = new byte[32];
        var pkE = new byte[32];
        var skR = new byte[32];
        var pkR = new byte[32];
        Hpke.DeriveKeyPair(IkmE, skE, pkE);
        Hpke.DeriveKeyPair(IkmR, skR, pkR);
        Assert.Equal("f4ec9b33b792c372c1d2c2063507b684ef925b8c75a42dbcbf57d63ccd381600", Hex(skE));
        Assert.Equal("1afa08d3dec047a643885163f1180476fa7ddb54c6a8029ea33f95796bf2ac4a", Hex(pkE));
        Assert.Equal("8057991eef8f1f1af18f4a9491d16a1ce333f695d4db8e38da75975c4478e0fb", Hex(skR));
        Assert.Equal("4310ee97d88cc1f088a5576c77ab0cf5c3ac797f3d95139c6c84b5429c59662a", Hex(pkR));

        var enc = new byte[32];
        var shared = new byte[32];
        Assert.True(Hpke.Encap(pkR, skE, enc, shared));
        Assert.Equal("1afa08d3dec047a643885163f1180476fa7ddb54c6a8029ea33f95796bf2ac4a", Hex(enc));
        Assert.Equal("0bbe78490412b4bbea4812666f7916932b828bba79942424abb65244930d69a7", Hex(shared));
        var decapped = new byte[32];
        Assert.True(Hpke.Decap(enc, skR, decapped));
        Assert.Equal(Hex(shared), Hex(decapped));

        Assert.Equal("00431df6cd95e11ff49d7013563baf7f11588c75a6611ee2a4404a49306ae4cfc5b69c5718a60cc5876c358d3f7fc31ddb598503f67be58ea1e798c0bb19eb9796",
            Hex(Hpke.KeyScheduleContextForTests(Info)));
        var key = new byte[32];
        var nonce = new byte[12];
        var exporter = new byte[32];
        Hpke.KeySchedule(shared, Info, key, nonce, exporter);
        Assert.Equal("ad2744de8e17f4ebba575b3f5f5a8fa1f69c2a07f6e7500bc60ca6e3e3ec1c91", Hex(key));
        Assert.Equal("5c4d98150661b848853b547f", Hex(nonce));
        Assert.Equal("a3b010d4994890e2c6968a36f64470d3c824c8f5029942feb11e7a74b2921922", Hex(exporter));
    }

    [Fact]
    public void HPKE_A_2_1_sequence_0_seals_to_the_RFC_ciphertext_and_opens()
    {
        var skE = new byte[32];
        var pkE = new byte[32];
        var skR = new byte[32];
        var pkR = new byte[32];
        Hpke.DeriveKeyPair(IkmE, skE, pkE);
        Hpke.DeriveKeyPair(IkmR, skR, pkR);
        var pt = H("4265617574792069732074727574682c20747275746820626561757479");
        var aad = H("436f756e742d30");
        var sealedMessage = new byte[Hpke.SealedSize(pt.Length)];
        Assert.True(Hpke.SealWith(pkR, skE, Info, aad, pt, sealedMessage));
        Assert.Equal("1afa08d3dec047a643885163f1180476fa7ddb54c6a8029ea33f95796bf2ac4a", Hex(sealedMessage.AsSpan(0, 32)));
        Assert.Equal("1c5250d8034ec2b784ba2cfd69dbdb8af406cfe3ff938e131f0def8c8b60b4db21993c62ce81883d2dd1b51a28", Hex(sealedMessage.AsSpan(32)));
        var back = new byte[pt.Length];
        Assert.True(Hpke.Open(skR, Info, aad, sealedMessage, back));
        Assert.Equal(pt, back);
    }

    [Fact]
    public void HPKE_refuses_another_info_aad_key_or_any_changed_byte()
    {
        var skR = new byte[32];
        var pkR = new byte[32];
        Hpke.DeriveKeyPair(IkmR, skR, pkR);
        var pt = Encoding.UTF8.GetBytes("correct horse battery staple");
        var info = Encoding.ASCII.GetBytes("kiln test info");
        var aad = Encoding.ASCII.GetBytes("kiln test aad");
        var sealedMessage = new byte[Hpke.SealedSize(pt.Length)];
        Hpke.Seal(pkR, info, aad, pt, sealedMessage);
        var back = new byte[pt.Length];
        Assert.True(Hpke.Open(skR, info, aad, sealedMessage, back));
        Assert.Equal(pt, back);
        // two seals of the same plaintext differ (a fresh ephemeral key each time)
        var again = new byte[sealedMessage.Length];
        Hpke.Seal(pkR, info, aad, pt, again);
        Assert.NotEqual(Hex(sealedMessage), Hex(again));
        Assert.False(Hpke.Open(skR, Flip(info, 0), aad, sealedMessage, back));
        Assert.False(Hpke.Open(skR, info, Flip(aad, 3), sealedMessage, back));
        var otherSk = new byte[32];
        var otherPk = new byte[32];
        Hpke.DeriveKeyPair(IkmE, otherSk, otherPk);
        Assert.False(Hpke.Open(otherSk, info, aad, sealedMessage, back));
        for (var i = 0; i < sealedMessage.Length; i += 7) Assert.False(Hpke.Open(skR, info, aad, Flip(sealedMessage, i), back));
        Assert.False(Hpke.Open(skR, info, aad, sealedMessage.AsSpan(0, sealedMessage.Length - 1), new byte[pt.Length - 1]));
        Assert.False(Hpke.Open(skR, info, aad, new byte[20], []));
    }

    // ---- against .NET's own (OpenSSL or CNG where it has them): the same bytes for random inputs of every size ---------

    [Fact]
    public void ChaCha20_Poly1305_gives_the_platforms_bytes_for_random_inputs_and_opens_them()
    {
        if (!System.Security.Cryptography.ChaCha20Poly1305.IsSupported) return;  // Wine and older Windows have none: the vectors above hold there
        var rng = new Random(20261129);
        for (var n = 0; n < 300; n += n < 70 ? 1 : 37)
        {
            var key = new byte[32]; var nonce = new byte[12]; var pt = new byte[n]; var aad = new byte[rng.Next(0, 80)];
            rng.NextBytes(key); rng.NextBytes(nonce); rng.NextBytes(pt); rng.NextBytes(aad);
            var ct = new byte[n]; var tag = new byte[16];
            ChaChaPoly.Seal(key, nonce, pt, aad, ct, tag);
            using var platform = new System.Security.Cryptography.ChaCha20Poly1305(key);
            var ct2 = new byte[n]; var tag2 = new byte[16];
            platform.Encrypt(nonce, pt, ct2, tag2, aad);
            Assert.Equal(Convert.ToHexString(ct2), Convert.ToHexString(ct));
            Assert.Equal(Convert.ToHexString(tag2), Convert.ToHexString(tag));
            var back = new byte[n];
            Assert.True(ChaChaPoly.Open(key, nonce, ct, tag, aad, back));
            Assert.Equal(pt, back);
        }
    }

    [Fact]
    public void HKDF_gives_the_platforms_bytes_for_random_inputs()
    {
        var rng = new Random(29);
        foreach (var (ikm, salt, info, len) in new[] { (22, 13, 10, 42), (80, 0, 0, 32), (32, 32, 200, 255), (1, 64, 1, 1), (64, 100, 50, 8160) })
        {
            var i = new byte[ikm]; var s = new byte[salt]; var f = new byte[info];
            rng.NextBytes(i); rng.NextBytes(s); rng.NextBytes(f);
            var prk = new byte[32];
            Hkdf.Extract(s, i, prk);
            var want = new byte[32];
            System.Security.Cryptography.HKDF.Extract(System.Security.Cryptography.HashAlgorithmName.SHA256, i, s, want);
            Assert.Equal(want, prk);
            var okm = new byte[len];
            Hkdf.Expand(prk, f, okm);
            var wantOkm = new byte[len];
            System.Security.Cryptography.HKDF.Expand(System.Security.Cryptography.HashAlgorithmName.SHA256, prk, wantOkm, f);
            Assert.Equal(wantOkm, okm);
        }
    }

    [Fact]
    public void An_open_with_the_kept_public_key_is_the_open_without_it()
    {
        var sk = new byte[32];
        X25519.NewPrivateKey(sk);
        var pk = new byte[32];
        X25519.PublicKey(sk, pk);
        var sealedMsg = new byte[Hpke.SealedSize(64)];
        Hpke.Seal(pk, "info"u8, "aad"u8, new byte[64], sealedMsg);
        var a = new byte[64];
        var b = new byte[64];
        Assert.True(Hpke.Open(sk, "info"u8, "aad"u8, sealedMsg, a));
        Assert.True(Hpke.Open(sk, "info"u8, "aad"u8, sealedMsg, b, pk));
        var other = new byte[32];
        X25519.PublicKey(new byte[32] { 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9 }, other);
        Assert.False(Hpke.Open(sk, "info"u8, "aad"u8, sealedMsg, b, other));  // the key goes into the KEM context: a wrong one never opens
    }

    [Fact]
    public void A_small_order_key_is_refused_by_the_KEM()
    {
        var zero = new byte[32];  // u = 0: every scalar gives 0
        var sk = new byte[32];
        sk[0] = 1;
        var enc = new byte[32];
        var ss = new byte[32];
        Assert.False(Hpke.Encap(zero, sk, enc, ss));
        Assert.Throws<System.Security.Cryptography.CryptographicException>(() => Hpke.Seal(zero, [], [], [1, 2, 3], new byte[Hpke.SealedSize(3)]));
        var sealedMessage = new byte[Hpke.SealedSize(3)];  // enc = 0
        Assert.False(Hpke.Open(sk, [], [], sealedMessage, new byte[3]));
        Assert.True(X25519.IsZero(zero));
        Assert.False(X25519.IsZero(sk));
    }

    private static byte[] Flip(byte[] b, int at)
    {
        var c = (byte[])b.Clone();
        c[at] ^= 0x01;
        return c;
    }
}
