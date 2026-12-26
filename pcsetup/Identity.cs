/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// Identity.cs - makes the extender's identity: a certificate authority of its
// own with a revocation list, and the device certificate with its key. The key
// of the authority is never written anywhere.
//
// .NET 3.5 cannot make certificates, so the DER encoding is done here.
//
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace PiMCX.PcSetup
{
    // The parts of DER (X.690) that certificates need
    internal static class Der
    {
        public static byte[] Tag(byte tag, params byte[][] parts)
        {
            int size = 0;
            foreach (byte[] p in parts) size += p.Length;
            List<byte> to = new List<byte>(size + 6);
            to.Add(tag);
            if (size < 0x80) to.Add((byte)size);
            else {
                int bytes = size < 0x100 ? 1 : size < 0x10000 ? 2 : 3;
                to.Add((byte)(0x80 | bytes));
                for (int i = bytes - 1; i >= 0; i--) to.Add((byte)(size >> (8 * i)));
            }
            foreach (byte[] p in parts) to.AddRange(p);
            return to.ToArray();
        }

        public static byte[] Sequence(params byte[][] parts) { return Tag(0x30, parts); }
        public static byte[] Null() { return new byte[] { 5, 0 }; }
        public static byte[] True() { return new byte[] { 1, 1, 0xFF }; }
        public static byte[] Octets(byte[] data) { return Tag(4, data); }
        public static byte[] Bits(int unused, byte[] data) { return Tag(3, new byte[] { (byte)unused }, data); }
        public static byte[] Utf8(string text) { return Tag(0x0C, Encoding.UTF8.GetBytes(text)); }
        public static byte[] Integer(int value) { return Integer(new byte[] { (byte)(value >> 24), (byte)(value >> 16), (byte)(value >> 8), (byte)value }); }

        // value: positive, most significant byte first
        public static byte[] Integer(byte[] value)
        {
            int skip = 0;
            while (skip < value.Length - 1 && value[skip] == 0) skip++;
            bool pad = value[skip] >= 0x80;
            byte[] to = new byte[value.Length - skip + (pad ? 1 : 0)];
            Array.Copy(value, skip, to, pad ? 1 : 0, value.Length - skip);
            return Tag(2, to);
        }

        public static byte[] Oid(string dotted)
        {
            string[] text = dotted.Split('.');
            List<byte> to = new List<byte>();
            to.Add((byte)(int.Parse(text[0]) * 40 + int.Parse(text[1])));
            for (int i = 2; i < text.Length; i++) {
                uint value = uint.Parse(text[i]);
                int shift = 28;
                while (shift > 0 && (value >> shift) == 0) shift -= 7;
                for (; shift >= 0; shift -= 7) to.Add((byte)(((value >> shift) & 0x7F) | (shift > 0 ? 0x80u : 0u)));
            }
            return Tag(6, to.ToArray());
        }

        // UTCTime, for years up to 2049
        public static byte[] Time(DateTime utc)
        {
            if (utc.Year > 2049) throw new ArgumentOutOfRangeException("utc");
            return Tag(0x17, Encoding.ASCII.GetBytes(
                utc.ToString("yyMMddHHmmss", System.Globalization.CultureInfo.InvariantCulture) + "Z"));
        }
    }

    internal sealed class Identity
    {
        public const string CaName = "PiMCX private CA";    // followed by a number of its own
        public const string DefaultName = "PiMCX Media Center Extender";

        // What the folder on the card holds. The first two are for the PC and hold no secret.
        public static readonly string[] Files = { "ca.cer", "ca.crl", "device.cer", "device.ini", "device.key" };

        public byte[] CaCertificate, Crl, DeviceCertificate, DeviceKey;
        public string Settings;

        public static Identity Create(string friendlyName)
        {
            foreach (char c in friendlyName)
                if (c < ' ') throw new ArgumentException("The name must be one line of text.");

            Identity id = new Identity();
            DateTime now = DateTime.UtcNow, from = now.AddDays(-1);     // the clocks may differ
            // Never past 2049, where the encoding of dates changes
            DateTime caEnd = Earlier(from.AddDays(7300)), deviceEnd = Earlier(from.AddDays(7000));
            string device = "uuid:" + Guid.NewGuid().ToString(), root = "uuid:" + Guid.NewGuid().ToString();
            byte[] caName = Name(CaName + " " + Guid.NewGuid().ToString("N").Substring(0, 8));

            using (KeyPair ca = new KeyPair(false), dev = new KeyPair(true)) {
                byte[] keyId;
                using (SHA1 sha = new SHA1Managed()) keyId = sha.ComputeHash(ca.PublicKey);
                byte[] authority = Extension("2.5.29.35", false, Der.Sequence(Der.Tag(0x80, keyId)));

                id.CaCertificate = ca.Sign(Certificate(SerialNumber(), caName, from, caEnd, caName, ca.PublicKey,
                    Extension("2.5.29.19", true, Der.Sequence(Der.True())),             // is an authority
                    Extension("2.5.29.15", true, Der.Bits(1, new byte[] { 0x06 })),     // signs certificates and lists
                    Extension("2.5.29.14", false, Der.Octets(keyId))));

                id.DeviceCertificate = ca.Sign(Certificate(SerialNumber(), caName, from, deviceEnd,
                    Name("PiMCX Extender"), dev.PublicKey,
                    Extension("2.5.29.17", false, Der.Sequence(Der.Tag(0x86, Encoding.ASCII.GetBytes(device)))),
                    // signature, non-repudiation, encryption of keys and of data
                    Extension("2.5.29.15", false, Der.Bits(4, new byte[] { 0xF0 })),
                    // client authentication, and what Media Center asks for (docs/protocol.md)
                    Extension("2.5.29.37", false, Der.Sequence(Der.Oid("1.3.6.1.5.5.7.3.2"), Der.Oid("1.3.6.1.4.1.311.10.5.12"))),
                    authority));

                // Nothing is revoked, but without a list Windows cannot know that
                id.Crl = ca.Sign(Der.Sequence(Der.Integer(1), Algorithm(), caName, Der.Time(from), Der.Time(caEnd),
                    Der.Tag(0xA0, Der.Sequence(authority, Extension("2.5.29.20", false, Der.Integer(1))))));

                id.DeviceKey = dev.PrivateKey();
            }
            id.Settings = "Device=" + device + "\r\nRoot=" + root + "\r\nName=" + friendlyName + "\r\n";
            return id;
        }

        public void Save(string folder)
        {
            Directory.CreateDirectory(folder);
            File.WriteAllBytes(Path.Combine(folder, "ca.cer"), CaCertificate);
            File.WriteAllBytes(Path.Combine(folder, "ca.crl"), Crl);
            File.WriteAllBytes(Path.Combine(folder, "device.cer"), DeviceCertificate);
            File.WriteAllBytes(Path.Combine(folder, "device.key"), DeviceKey);
            File.WriteAllText(Path.Combine(folder, "device.ini"), Settings, new UTF8Encoding(false));
        }

        // How many of its files the folder has
        public static int Count(string folder)
        {
            int n = 0;
            foreach (string f in Files) if (File.Exists(Path.Combine(folder, f))) n++;
            return n;
        }

        private static DateTime Earlier(DateTime t)
        {
            DateTime last = new DateTime(2049, 12, 31, 0, 0, 0, DateTimeKind.Utc);
            return t < last ? t : last;
        }

        private static byte[] SerialNumber()
        {
            byte[] b = new byte[16];
            new RNGCryptoServiceProvider().GetBytes(b);
            b[0] = (byte)((b[0] & 0x7F) | 0x40);        // positive, always the same length
            return Der.Integer(b);
        }

        private static byte[] Name(string cn)
        {
            return Der.Sequence(Der.Tag(0x31, Der.Sequence(Der.Oid("2.5.4.3"), Der.Utf8(cn))));
        }

        // SHA-256 with RSA
        private static byte[] Algorithm() { return Der.Sequence(Der.Oid("1.2.840.113549.1.1.11"), Der.Null()); }

        private static byte[] Extension(string oid, bool critical, byte[] value)
        {
            return critical ? Der.Sequence(Der.Oid(oid), Der.True(), Der.Octets(value)) : Der.Sequence(Der.Oid(oid), Der.Octets(value));
        }

        private static byte[] Certificate(byte[] serial, byte[] issuer, DateTime from, DateTime to, byte[] subject,
            byte[] publicKey, params byte[][] extensions)
        {
            return Der.Sequence(Der.Tag(0xA0, Der.Integer(2)), serial, Algorithm(), issuer,
                Der.Sequence(Der.Time(from), Der.Time(to)), subject,
                Der.Sequence(Der.Sequence(Der.Oid("1.2.840.113549.1.1.1"), Der.Null()), Der.Bits(0, publicKey)),
                Der.Tag(0xA3, Der.Sequence(extensions)));
        }

        // An RSA key that exists only in memory. .NET 3.5 would put it into a file until
        // its garbage collector runs, so this uses the system's functions.
        private sealed class KeyPair : IDisposable
        {
            private IntPtr m_provider, m_key;
            private readonly bool m_export;
            public readonly byte[] PublicKey;           // RSAPublicKey

            public KeyPair(bool export)
            {
                m_export = export;
                try {
                    Must(CryptAcquireContext(out m_provider, null, null, PROV_RSA_AES, CRYPT_VERIFYCONTEXT));
                    Must(CryptGenKey(m_provider, AT_SIGNATURE, (2048 << 16) | (export ? CRYPT_EXPORTABLE : 0), out m_key));
                    byte[] blob = Export(PUBLICKEYBLOB);
                    PublicKey = Der.Sequence(Part(blob, HEADER, blob.Length - HEADER), Part(blob, HEADER - 4, 4));
                } catch {
                    Dispose();
                    throw;
                }
            }

            public byte[] Sign(byte[] content)
            {
                IntPtr hash;
                Must(CryptCreateHash(m_provider, CALG_SHA_256, IntPtr.Zero, 0, out hash));
                try {
                    Must(CryptHashData(hash, content, content.Length, 0));
                    int size = 0;
                    Must(CryptSignHash(hash, AT_SIGNATURE, null, 0, null, ref size));
                    byte[] signature = new byte[size];
                    Must(CryptSignHash(hash, AT_SIGNATURE, null, 0, signature, ref size));
                    Array.Reverse(signature);
                    return Der.Sequence(content, Algorithm(), Der.Bits(0, signature));
                } finally {
                    CryptDestroyHash(hash);
                }
            }

            public byte[] PrivateKey()                  // RSAPrivateKey (PKCS #1), as the device reads it
            {
                if (!m_export) throw new InvalidOperationException();
                // After the header: modulus, p, q, dP, dQ, 1/q, d; the least significant byte first
                byte[] blob = Export(PRIVATEKEYBLOB);
                int half = (blob.Length - HEADER) / 9, at = HEADER + 2 * half;
                byte[][] parts = new byte[5][];
                for (int i = 0; i < 5; i++) parts[i] = Part(blob, at + i * half, half);
                return Der.Sequence(Der.Integer(0), Part(blob, HEADER, 2 * half), Part(blob, HEADER - 4, 4),
                    Part(blob, at + 5 * half, 2 * half), parts[0], parts[1], parts[2], parts[3], parts[4]);
            }

            public void Dispose()
            {
                if (m_key != IntPtr.Zero) CryptDestroyKey(m_key);
                if (m_provider != IntPtr.Zero) CryptReleaseContext(m_provider, 0);
                m_key = m_provider = IntPtr.Zero;
            }

            private byte[] Export(int type)
            {
                int size = 0;
                Must(CryptExportKey(m_key, IntPtr.Zero, type, 0, null, ref size));
                byte[] blob = new byte[size];
                Must(CryptExportKey(m_key, IntPtr.Zero, type, 0, blob, ref size));
                return blob;
            }

            private static byte[] Part(byte[] blob, int at, int size)
            {
                byte[] number = new byte[size];
                Array.Copy(blob, at, number, 0, size);
                Array.Reverse(number);
                return Der.Integer(number);
            }

            private static void Must(bool ok)
            {
                if (!ok) throw new System.ComponentModel.Win32Exception();
            }

            private const int PROV_RSA_AES = 24, CRYPT_VERIFYCONTEXT = unchecked((int)0xF0000000), CRYPT_EXPORTABLE = 1;
            private const int AT_SIGNATURE = 2, PUBLICKEYBLOB = 6, PRIVATEKEYBLOB = 7, CALG_SHA_256 = 0x800C;
            private const int HEADER = 20;              // BLOBHEADER and RSAPUBKEY; the exponent is the last member

            [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
            private static extern bool CryptAcquireContext(out IntPtr provider, string container, string name, int type, int flags);
            [DllImport("advapi32.dll")]
            private static extern bool CryptReleaseContext(IntPtr provider, int flags);
            [DllImport("advapi32.dll", SetLastError = true)]
            private static extern bool CryptGenKey(IntPtr provider, int algorithm, int flags, out IntPtr key);
            [DllImport("advapi32.dll")]
            private static extern bool CryptDestroyKey(IntPtr key);
            [DllImport("advapi32.dll", SetLastError = true)]
            private static extern bool CryptExportKey(IntPtr key, IntPtr with, int type, int flags, byte[] data, ref int size);
            [DllImport("advapi32.dll", SetLastError = true)]
            private static extern bool CryptCreateHash(IntPtr provider, int algorithm, IntPtr key, int flags, out IntPtr hash);
            [DllImport("advapi32.dll", SetLastError = true)]
            private static extern bool CryptHashData(IntPtr hash, byte[] data, int size, int flags);
            [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
            private static extern bool CryptSignHash(IntPtr hash, int key, string description, int flags, byte[] signature, ref int size);
            [DllImport("advapi32.dll")]
            private static extern bool CryptDestroyHash(IntPtr hash);
        }
    }
}
