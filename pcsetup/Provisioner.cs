/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// Provisioner.cs - Media Center's Mcx2Prov.exe checks the certificate of an extender twice: against
// the PC's trusted roots, and then whether the root is one of Microsoft's (policy 7 of
// CertVerifyCertificateChainPolicy). No other extender can pass the second. The change turns its 7
// into a 1, which repeats the first check. It is one byte in the PC's own file; the original stays
// next to it.
//
using System;
using System.Diagnostics;
using System.IO;

namespace PiMCX.PcSetup
{
    internal enum ProvisionerState { Missing, Original, Changed, Unknown }

    internal static class Provisioner
    {
        private const string BackupSuffix = ".pimcx-original";
        private const byte MicrosoftRoot = 7, Base = 1;

        // 64-bit code: lea ecx,[rax+7]; mov rdx,rdi; mov ebx,CERT_E_UNTRUSTEDROOT
        private static readonly byte[] s_code = { 0x8D, 0x48, MicrosoftRoot, 0x48, 0x8B, 0xD7, 0xBB, 0x09, 0x01, 0x0B, 0x80 };
        private const int PolicyAt = 2;

        public static string FileName
        {
            get { return Path.Combine(Path.Combine(Environment.GetEnvironmentVariable("windir"), "ehome"), "Mcx2Prov.exe"); }
        }

        public static ProvisionerState State()
        {
            if (!File.Exists(FileName)) return ProvisionerState.Missing;
            int at;
            return Examine(File.ReadAllBytes(FileName), out at);
        }

        // True if this program made the change, so that it can take it back
        public static bool CanRestore() { return File.Exists(FileName + BackupSuffix); }

        // Both return null, or what went wrong after the file was in place
        public static string Change()
        {
            string warning = null;
            byte[] data = File.ReadAllBytes(FileName);
            int at;
            if (Examine(data, out at) != ProvisionerState.Original) throw new InvalidOperationException("Mcx2Prov.exe is not the original file.");
            data[at] = Base;
            Unlock(FileName);
            try {
                Swap(FileName, data);
            } finally {
                warning = Lock(File.Exists(FileName + BackupSuffix) ? FileName + BackupSuffix : FileName);
            }
            return warning;
        }

        public static string Restore()
        {
            string warning = null;
            Unlock(FileName + BackupSuffix);
            try {
                SwapBack(FileName);
            } finally {
                warning = Lock(File.Exists(FileName + BackupSuffix) ? FileName + BackupSuffix : FileName);
            }
            return warning;
        }

        // at: where the number of the policy is. Unknown unless the code is there exactly once.
        internal static ProvisionerState Examine(byte[] data, out int at)
        {
            int found = 0;
            at = -1;
            for (int i = 0; i + s_code.Length <= data.Length; i++) {
                int k = 0;
                while (k < s_code.Length && (data[i + k] == s_code[k] || (k == PolicyAt && data[i + k] == Base))) k++;
                if (k < s_code.Length) continue;
                found++;
                at = i + PolicyAt;
            }
            if (found != 1) return ProvisionerState.Unknown;
            return data[at] == Base ? ProvisionerState.Changed : ProvisionerState.Original;
        }

        // The original is renamed, not written to: Windows' component store holds the same file by a
        // second name, which has to stay intact
        internal static void Swap(string path, byte[] data)
        {
            string backup = path + BackupSuffix, fresh = path + ".pimcx-new";
            if (File.Exists(backup)) throw new IOException(backup + " exists already.");
            File.WriteAllBytes(fresh, data);
            try {
                File.Move(path, backup);
                try {
                    File.Move(fresh, path);
                } catch {
                    File.Move(backup, path);
                    throw;
                }
            } catch {
                File.Delete(fresh);
                throw;
            }
        }

        internal static void SwapBack(string path)
        {
            string old = path + ".pimcx-old";
            if (!File.Exists(path + BackupSuffix)) throw new FileNotFoundException(path + BackupSuffix + " is missing.");
            File.Delete(old);
            if (File.Exists(path)) File.Move(path, old);
            try {
                File.Move(path + BackupSuffix, path);
            } catch {
                if (File.Exists(old)) File.Move(old, path);
                throw;
            }
            File.Delete(old);
        }

        // System files belong to TrustedInstaller, and administrators may only read them
        private static void Unlock(string path)
        {
            Tool("takeown.exe", "/f \"" + path + "\" /a");
            Tool("icacls.exe", "\"" + path + "\" /grant:r *S-1-5-32-544:F");
        }

        // The owner first: that needs the rights that are then taken away
        private static string Lock(string path)
        {
            try {
                Tool("icacls.exe", "\"" + path + "\" /setowner \"NT SERVICE\\TrustedInstaller\"");
                Tool("icacls.exe", "\"" + path + "\" /grant:r *S-1-5-32-544:RX");
                return null;
            } catch (IOException e) {
                return e.Message;
            }
        }

        private static void Tool(string name, string arguments)
        {
            ProcessStartInfo info = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, name), arguments);
            info.UseShellExecute = false;
            info.CreateNoWindow = true;
            using (Process p = Process.Start(info)) {
                p.WaitForExit();
                if (p.ExitCode != 0) throw new IOException(name + " " + arguments + " failed: " + p.ExitCode);
            }
        }
    }
}
