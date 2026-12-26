/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_pcsetup.cs - the identity that the PC setup makes. Changes nothing on this PC.
//   test_pcsetup <empty folder>            tests, and leaves an identity there for test_identity.cpp
//   test_pcsetup -picture <file.png>       only draws the window
//
using System;
using System.Drawing;
using System.IO;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Windows.Forms;
using PiMCX.PcSetup;

internal static class TestPcSetup
{
    private static int s_failed;

    private static void Check(bool ok, string what)
    {
        if (ok) return;
        s_failed++;
        Console.WriteLine("FAILED: " + what);
    }

    // Only with made-up files; the PC's own is read, not changed
    private static void TestProvisioner(string path)
    {
        byte[] code = { 0x90, 0x8D, 0x48, 7, 0x48, 0x8B, 0xD7, 0xBB, 0x09, 0x01, 0x0B, 0x80, 0x90 };
        int at;
        Check(Provisioner.Examine(code, out at) == ProvisionerState.Original && at == 3, "original");
        byte[] changed = (byte[])code.Clone();
        changed[3] = 1;
        Check(Provisioner.Examine(changed, out at) == ProvisionerState.Changed, "changed");
        changed[3] = 5;
        Check(Provisioner.Examine(changed, out at) == ProvisionerState.Unknown, "another policy");
        byte[] twice = new byte[26];
        code.CopyTo(twice, 0);
        code.CopyTo(twice, 13);
        Check(Provisioner.Examine(twice, out at) == ProvisionerState.Unknown, "found twice");
        Check(Provisioner.Examine(new byte[5], out at) == ProvisionerState.Unknown, "too short");

        foreach (string old in Directory.GetFiles(Path.GetDirectoryName(path), Path.GetFileName(path) + "*")) File.Delete(old);
        File.WriteAllBytes(path, code);
        changed[3] = 1;
        Provisioner.Swap(path, changed);
        Check(File.ReadAllBytes(path)[3] == 1 && File.ReadAllBytes(path + ".pimcx-original")[3] == 7, "swap");
        bool refused = false;
        try { Provisioner.Swap(path, changed); } catch (IOException) { refused = true; }
        Check(refused && File.ReadAllBytes(path + ".pimcx-original")[3] == 7, "the original is never overwritten");
        Provisioner.SwapBack(path);
        Check(File.ReadAllBytes(path)[3] == 7 && Directory.GetFiles(Path.GetDirectoryName(path), Path.GetFileName(path) + "*").Length == 1, "swap back");

        Console.WriteLine("Mcx2Prov.exe of this PC: " + Provisioner.State());
    }

    private static int StoredKeys()
    {
        string folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Microsoft\\Crypto\\RSA");
        return Directory.Exists(folder) ? Directory.GetFiles(folder, "*", SearchOption.AllDirectories).Length : 0;
    }

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length == 2 && args[0] == "-picture") {
            Application.EnableVisualStyles();
            using (MainForm form = new MainForm()) {
                form.Show();
                Application.DoEvents();
                using (Bitmap b = new Bitmap(form.Width, form.Height)) {
                    form.DrawToBitmap(b, new Rectangle(0, 0, b.Width, b.Height));
                    b.Save(args[1]);
                }
            }
            return 0;
        }

        Check(BitConverter.ToString(Der.Oid("1.2.840.113549.1.1.11")) == "06-09-2A-86-48-86-F7-0D-01-01-0B", "object identifier");
        Check(BitConverter.ToString(Der.Integer(0)) == "02-01-00", "integer 0");
        Check(BitConverter.ToString(Der.Integer(128)) == "02-02-00-80", "integer 128");
        Check(Der.Octets(new byte[127]).Length == 129 && Der.Octets(new byte[128]).Length == 131 &&
            Der.Octets(new byte[256]).Length == 260, "lengths");

        int before = StoredKeys();
        for (int i = 0; i < 5; i++) {                   // numbers with leading zeros are rare
            Identity id = Identity.Create(Identity.DefaultName);
            X509Certificate2 ca = new X509Certificate2(id.CaCertificate), device = new X509Certificate2(id.DeviceCertificate);
            Check(HostSetup.IsOurs(ca) && !HostSetup.IsOurs(device), "IsOurs");
            Check(HostSetup.IsOurList(id.Crl), "IsOurList");
            Check(device.Issuer == ca.Subject, "issuer");
            Check(ca.NotAfter > DateTime.Now.AddYears(15) && device.NotBefore < DateTime.Now && device.NotAfter < ca.NotAfter, "dates");
            Check(!device.HasPrivateKey && !ca.HasPrivateKey, "no private keys in certificates");
            string uuid = id.Settings.Substring(7, 41);
            Check(Encoding.ASCII.GetString(id.DeviceCertificate).Contains(uuid), "UUID in the certificate");
            if (i == 0) {
                id.Save(args[0]);
                Check(Identity.Count(args[0]) == Identity.Files.Length, "files");
                Check(Directory.GetFiles(args[0]).Length == Identity.Files.Length, "nothing else is saved");
            }
        }
        TestProvisioner(args[0] + "-prov.exe");

        // The key of the authority must not stay in the user's key store either
        Check(StoredKeys() == before, "keys are not stored");

        Console.WriteLine(s_failed == 0 ? "pcsetup: passed" : "pcsetup: " + s_failed + " failed");
        return s_failed == 0 ? 0 : 1;
    }
}
