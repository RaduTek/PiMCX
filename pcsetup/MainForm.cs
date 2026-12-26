/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// MainForm.cs - the window of the PC setup
//
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Windows.Forms;

namespace PiMCX.PcSetup
{
    internal sealed class MainForm : Form
    {
        private readonly TextBox m_folder = new TextBox(), m_log = new TextBox();
        private readonly Label m_mediaCenter = new Label(), m_check = new Label(), m_card = new Label(), m_pc = new Label();
        private readonly Button m_browse = new Button(), m_setup = new Button(), m_renew = new Button(), m_undo = new Button();

        public MainForm()
        {
            Text = "PiMCX: prepare this PC and the SD card";
            Font = SystemFonts.MessageBoxFont;
            AutoScaleMode = AutoScaleMode.Font;
            ClientSize = new Size(620, 440);
            MinimumSize = new Size(560, 400);
            StartPosition = FormStartPosition.CenterScreen;

            TableLayoutPanel table = new TableLayoutPanel();
            table.Dock = DockStyle.Fill;
            table.Padding = new Padding(10);
            table.ColumnCount = 3;
            table.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            table.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            table.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            Controls.Add(table);

            Label intro = new Label();
            intro.AutoSize = true;
            intro.Margin = new Padding(3, 3, 3, 12);
            intro.Text = "Run this on the PC with Windows Media Center. It gives the extender an identity of its own and makes this PC trust it.\r\n" +
                "Afterwards put the SD card into the Raspberry Pi.";
            table.Controls.Add(intro, 0, 0);
            table.SetColumnSpan(intro, 3);
            intro.MaximumSize = new Size(590, 0);

            AddCaption(table, "Folder for the extender:", 1);
            m_folder.Dock = DockStyle.Fill;
            m_folder.Text = DefaultFolder();
            m_folder.TextChanged += delegate { ShowState(); };
            table.Controls.Add(m_folder, 1, 1);
            AddButton(m_browse, "Browse...", OnBrowse);
            table.Controls.Add(m_browse, 2, 1);

            AddState(table, "Windows Media Center:", m_mediaCenter, 2);
            AddState(table, "Check of extenders:", m_check, 3);
            AddState(table, "Identity in the folder:", m_card, 4);
            AddState(table, "This PC:", m_pc, 5);

            FlowLayoutPanel buttons = new FlowLayoutPanel();
            buttons.AutoSize = true;
            buttons.Margin = new Padding(0, 10, 0, 6);
            AddButton(m_setup, "Set up", OnSetup);
            AddButton(m_renew, "New identity...", OnRenew);
            AddButton(m_undo, "Remove from this PC...", OnUndo);
            buttons.Controls.AddRange(new Control[] { m_setup, m_renew, m_undo });
            table.Controls.Add(buttons, 0, 6);
            table.SetColumnSpan(buttons, 3);

            m_log.Multiline = true;
            m_log.ReadOnly = true;
            m_log.ScrollBars = ScrollBars.Vertical;
            m_log.Dock = DockStyle.Fill;
            table.Controls.Add(m_log, 0, 7);
            table.SetColumnSpan(m_log, 3);
            table.RowStyles.Clear();
            for (int i = 0; i < 7; i++) table.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            table.RowStyles.Add(new RowStyle(SizeType.Percent, 100));

            AcceptButton = m_setup;
            ShowState();
        }

        private static void AddCaption(TableLayoutPanel table, string text, int row)
        {
            Label l = new Label();
            l.AutoSize = true;
            l.Text = text;
            l.Anchor = AnchorStyles.Left;
            l.Margin = new Padding(3, 5, 3, 5);
            table.Controls.Add(l, 0, row);
        }

        private static void AddState(TableLayoutPanel table, string caption, Label state, int row)
        {
            AddCaption(table, caption, row);
            state.AutoSize = true;
            state.Anchor = AnchorStyles.Left;
            state.Margin = new Padding(3, 5, 3, 5);
            table.Controls.Add(state, 1, row);
            table.SetColumnSpan(state, 2);
        }

        private static void AddButton(Button b, string text, EventHandler click)
        {
            b.Text = text;
            b.AutoSize = true;
            b.Click += click;
        }

        // The folder "PiMCX" next to this program, which is in the root of the card
        private static string DefaultFolder()
        {
            return Path.Combine(Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location), "PiMCX");
        }

        private string Folder { get { return m_folder.Text.Trim(); } }

        private void Log(string text) { m_log.AppendText(text + "\r\n"); }

        private void ShowState()
        {
            string version = HostSetup.ProvisionerVersion();
            m_mediaCenter.Text = !HostSetup.HasMediaCenter() ? "not found on this PC" :
                "installed" + (version != null ? " (Mcx2Prov.exe " + version + ")" : ", but Mcx2Prov.exe is missing");

            ProvisionerState check = ProvisionerState.Unknown;
            try { check = Provisioner.State(); } catch (Exception) { }
            m_check.Text = check == ProvisionerState.Original ? "accepts only Microsoft's certificates; Set up changes that" :
                check == ProvisionerState.Changed ? "accepts certificates that this PC trusts" :
                check == ProvisionerState.Missing ? "Mcx2Prov.exe is missing" : "unknown version of Mcx2Prov.exe, cannot be changed";

            int files = 0;
            bool valid = false, installed = false;
            string problem = null;
            try {
                valid = Path.IsPathRooted(Folder);
                files = valid ? Identity.Count(Folder) : 0;
                if (files == Identity.Files.Length) installed = HostSetup.IsInstalled(Folder);
            } catch (Exception e) {
                problem = e.Message;
            }
            bool complete = files == Identity.Files.Length;
            m_card.Text = !valid ? "choose a folder" : problem != null ? "cannot be read: " + problem :
                complete ? "present" : files == 0 ? "none yet" : "incomplete: " + files + " of " + Identity.Files.Length + " files";
            int others = 0;
            try { others = HostSetup.InstalledAuthorities().Count; } catch (Exception e) { problem = e.Message; }
            m_pc.Text = installed ? "trusts this extender" : others > 0 ? "trusts another PiMCX extender, not this one" : "not set up";
            m_setup.Enabled = valid && problem == null && (files == 0 || complete);
            m_renew.Enabled = valid && files > 0;
            m_undo.Enabled = others > 0 || Provisioner.CanRestore();
        }

        private void OnBrowse(object sender, EventArgs e)
        {
            using (FolderBrowserDialog dialog = new FolderBrowserDialog()) {
                dialog.Description = "Folder for the extender's identity: PiMCX on the SD card.";
                if (Directory.Exists(Folder)) dialog.SelectedPath = Folder;
                if (dialog.ShowDialog(this) == DialogResult.OK) m_folder.Text = dialog.SelectedPath;
            }
        }

        private void OnSetup(object sender, EventArgs e)
        {
            Run(delegate {
                if (Identity.Count(Folder) == 0) Make();
                Install();
                ChangeCheck();
            });
        }

        // Media Center's own file is changed only after a question
        private void ChangeCheck()
        {
            ProvisionerState state = Provisioner.State();
            if (state == ProvisionerState.Changed) Log("Done. Put the SD card into the Raspberry Pi and add the extender in Media Center: Settings, Extenders.");
            if (state == ProvisionerState.Unknown) Log("ERROR: this version of Mcx2Prov.exe is not known. Media Center will refuse the extender.");
            if (state != ProvisionerState.Original) return;
            if (MessageBox.Show(this, "Media Center accepts only extenders with a certificate from Microsoft. To make it accept all that this PC trusts, " +
                "one byte has to be changed in\n\n" + Provisioner.FileName + "\n\nThe original is kept and comes back with \"Remove from this PC\". Change it?",
                Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) {
                Log("Mcx2Prov.exe was not changed. Media Center will refuse the extender.");
                return;
            }
            string warning = Provisioner.Change();
            if (warning != null) Log("Warning: the rights of the original file were not put back: " + warning);
            Log("Mcx2Prov.exe is changed: Media Center accepts the certificates that this PC trusts.");
            Log("Done. Put the SD card into the Raspberry Pi and add the extender in Media Center: Settings, Extenders.");
        }

        private void OnRenew(object sender, EventArgs e)
        {
            if (MessageBox.Show(this, "Replace the identity in\n" + Folder + "\nby a new one?\n\n" +
                "The old one cannot be brought back. The extender has to be removed in Media Center and paired again, on every PC.",
                Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.OK) return;
            Run(delegate {
                Make();
                // Belongs to the old identity; with it the extender would think that it is still paired
                File.Delete(Path.Combine(Folder, "host.ini"));
                Install();
                ChangeCheck();
            });
        }

        private void OnUndo(object sender, EventArgs e)
        {
            Run(delegate {
                List<string> names = HostSetup.InstalledAuthorities();
                if (MessageBox.Show(this, "This PC will no longer trust:\n\n" + (names.Count > 0 ? string.Join("\n", names.ToArray()) : "(none)") +
                    (Provisioner.CanRestore() ? "\n\nThe original Mcx2Prov.exe comes back." : "") + "\n\nExtenders that use them stop working with this PC. The files on the SD card stay.",
                    Text, MessageBoxButtons.OKCancel, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.OK) return;
                Log("Removed " + HostSetup.Uninstall() + " certificates and revocation lists.");
                if (Provisioner.CanRestore()) {
                    string warning = Provisioner.Restore();
                    if (warning != null) Log("Warning: the rights of the file were not put back: " + warning);
                    Log("The original Mcx2Prov.exe is back.");
                }
            });
        }

        private void Make()
        {
            Log("Making a new identity...");
            Update();
            Identity.Create(Identity.DefaultName).Save(Folder);
            Log("Saved in " + Folder + ". device.key is secret: do not give it to anybody.");
        }

        private void Install()
        {
            HostSetup.Install(Folder);
            Log("The certificate authority and its revocation list are installed.");
            string problem = HostSetup.Check(Folder);
            if (problem != null) {
                Log("ERROR: Windows does not accept the extender's certificate: " + problem);
                return;
            }
            Log("Windows accepts the extender's certificate, and knows that it is not revoked.");
            if (!HostSetup.HasMediaCenter()) Log("Windows Media Center was not found on this PC.");
        }

        private void Run(MethodInvoker work)
        {
            Cursor = Cursors.WaitCursor;
            try {
                work();
            } catch (Exception e) {
                Log("ERROR: " + e.Message);
            }
            Cursor = Cursors.Default;
            ShowState();
        }
    }
}
