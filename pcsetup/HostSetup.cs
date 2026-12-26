/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// HostSetup.cs - what is changed on the Media Center PC: our authority in the
// machine's trusted roots and its revocation list in the intermediate store
//
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography.X509Certificates;
using System.Text;

namespace PiMCX.PcSetup
{
    internal static class HostSetup
    {
        private static string Ehome
        {
            get { return Path.Combine(Environment.GetEnvironmentVariable("windir"), "ehome"); }
        }

        public static bool HasMediaCenter() { return File.Exists(Path.Combine(Ehome, "ehshell.exe")); }

        // Version of the program that checks an extender's certificate, or null
        public static string ProvisionerVersion()
        {
            string path = Path.Combine(Ehome, "Mcx2Prov.exe");
            if (!File.Exists(path)) return null;
            FileVersionInfo v = FileVersionInfo.GetVersionInfo(path);
            return v.FileMajorPart + "." + v.FileMinorPart + "." + v.FileBuildPart + "." + v.FilePrivatePart;
        }

        // True if the authority of the identity in this folder is installed here
        public static bool IsInstalled(string folder)
        {
            X509Certificate2 ca = new X509Certificate2(File.ReadAllBytes(Path.Combine(folder, "ca.cer")));
            X509Store root = new X509Store(StoreName.Root, StoreLocation.LocalMachine);
            root.Open(OpenFlags.ReadOnly);
            try {
                if (root.Certificates.Find(X509FindType.FindByThumbprint, ca.Thumbprint, false).Count == 0) return false;
            } finally {
                root.Close();
            }
            byte[] list = File.ReadAllBytes(Path.Combine(folder, "ca.crl"));
            foreach (byte[] crl in OurLists(false)) if (Same(crl, list)) return true;
            return false;
        }

        public static void Install(string folder)
        {
            X509Certificate2 ca = new X509Certificate2(File.ReadAllBytes(Path.Combine(folder, "ca.cer")));
            if (!IsOurs(ca)) throw new InvalidDataException("ca.cer is not a PiMCX certificate: " + ca.Subject);
            byte[] list = File.ReadAllBytes(Path.Combine(folder, "ca.crl"));

            X509Store store = new X509Store(StoreName.CertificateAuthority, StoreLocation.LocalMachine);
            store.Open(OpenFlags.ReadWrite);
            try {
                if (!CertAddEncodedCRLToStore(store.StoreHandle, X509_ASN_ENCODING, list, list.Length, CERT_STORE_ADD_REPLACE_EXISTING, IntPtr.Zero))
                    throw new System.ComponentModel.Win32Exception();
            } finally {
                store.Close();
            }
            store = new X509Store(StoreName.Root, StoreLocation.LocalMachine);
            store.Open(OpenFlags.ReadWrite);
            try {
                store.Add(ca);
            } finally {
                store.Close();
            }
        }

        // Asks Windows whether it trusts the device's certificate, revocation included. Null: yes.
        public static string Check(string folder)
        {
            X509Certificate2 device = new X509Certificate2(File.ReadAllBytes(Path.Combine(folder, "device.cer")));
            X509Chain chain = new X509Chain(true);      // as the machine, not the user
            chain.ChainPolicy.RevocationMode = X509RevocationMode.Offline;
            chain.ChainPolicy.RevocationFlag = X509RevocationFlag.ExcludeRoot;
            if (chain.Build(device)) return null;
            StringBuilder text = new StringBuilder();
            foreach (X509ChainStatus s in chain.ChainStatus)
                text.Append(text.Length > 0 ? "; " : "").Append(s.Status.ToString());
            return text.Length > 0 ? text.ToString() : "unknown reason";
        }

        // Names of all PiMCX authorities that this PC trusts
        public static List<string> InstalledAuthorities()
        {
            List<string> names = new List<string>();
            X509Store root = new X509Store(StoreName.Root, StoreLocation.LocalMachine);
            root.Open(OpenFlags.ReadOnly);
            try {
                foreach (X509Certificate2 c in root.Certificates) if (IsOurs(c)) names.Add(c.GetNameInfo(X509NameType.SimpleName, false));
            } finally {
                root.Close();
            }
            return names;
        }

        // Removes all PiMCX authorities and lists; returns how many
        public static int Uninstall()
        {
            int removed = 0;
            X509Store root = new X509Store(StoreName.Root, StoreLocation.LocalMachine);
            root.Open(OpenFlags.ReadWrite);
            try {
                X509Certificate2Collection all = root.Certificates;
                foreach (X509Certificate2 c in all) if (IsOurs(c)) { root.Remove(c); removed++; }
            } finally {
                root.Close();
            }
            return removed + OurLists(true).Count;
        }

        // Our authorities are self-signed and named by us or by tools\make-certs.ps1
        internal static bool IsOurs(X509Certificate2 c)
        {
            return c.Subject == c.Issuer &&
                (c.Subject == "CN=" + Identity.CaName || c.Subject.StartsWith("CN=" + Identity.CaName + " ", StringComparison.Ordinal));
        }

        private static List<byte[]> OurLists(bool delete)
        {
            List<byte[]> lists = new List<byte[]>();
            X509Store store = new X509Store(StoreName.CertificateAuthority, StoreLocation.LocalMachine);
            store.Open(delete ? OpenFlags.ReadWrite : OpenFlags.ReadOnly);
            try {
                IntPtr crl = IntPtr.Zero;
                while ((crl = CertEnumCRLsInStore(store.StoreHandle, crl)) != IntPtr.Zero) {
                    CRL_CONTEXT context = (CRL_CONTEXT)Marshal.PtrToStructure(crl, typeof(CRL_CONTEXT));
                    byte[] data = new byte[context.cbCrlEncoded];
                    Marshal.Copy(context.pbCrlEncoded, data, 0, data.Length);
                    if (!IsOurList(data)) continue;
                    lists.Add(data);
                    // Deleting frees what it is given, so give it a reference of its own
                    if (delete && !CertDeleteCRLFromStore(CertDuplicateCRLContext(crl)))
                        throw new System.ComponentModel.Win32Exception();
                }
            } finally {
                store.Close();
            }
            return lists;
        }

        // The issuer's name is near the start of a list
        internal static bool IsOurList(byte[] data)
        {
            return Encoding.ASCII.GetString(data, 0, Math.Min(data.Length, 128)).Contains(Identity.CaName);
        }

        private static bool Same(byte[] a, byte[] b)
        {
            if (a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++) if (a[i] != b[i]) return false;
            return true;
        }

        private const int X509_ASN_ENCODING = 1, CERT_STORE_ADD_REPLACE_EXISTING = 3;

        [StructLayout(LayoutKind.Sequential)]
        private struct CRL_CONTEXT
        {
            public int dwCertEncodingType;
            public IntPtr pbCrlEncoded;
            public int cbCrlEncoded;
            public IntPtr pCrlInfo, hCertStore;
        }

        [DllImport("crypt32.dll", SetLastError = true)]
        private static extern bool CertAddEncodedCRLToStore(IntPtr store, int encoding, byte[] data, int size, int disposition, IntPtr context);
        [DllImport("crypt32.dll", SetLastError = true)]
        private static extern IntPtr CertEnumCRLsInStore(IntPtr store, IntPtr previous);
        [DllImport("crypt32.dll")]
        private static extern IntPtr CertDuplicateCRLContext(IntPtr crl);
        [DllImport("crypt32.dll", SetLastError = true)]
        private static extern bool CertDeleteCRLFromStore(IntPtr crl);
    }
}
