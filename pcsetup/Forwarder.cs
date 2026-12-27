/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// Forwarder.cs - trial: passes the extender's RDP connection on to Media Center's listener
//
// Windows sends only 8 KB of an RDP connection before it waits for a confirmation, and the extender needs
// some 4 ms for one. This program runs on the Media Center PC and confirms the data at once; the
// way to the extender then has a normal TCP window. It does not look at the data.
//
//     PiMCXForward [-port N] [-to host] [-toport N]
//
// Without -to it connects to the address of this PC that the extender has used.
//
using System;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Threading;

[assembly: AssemblyTitle("PiMCXForward")]

static class Forwarder
{
    const int BUFFER = 256 * 1024;
    const int SIO_TCP_SET_ACK_FREQUENCY = unchecked((int)0x98000017);
    const int PEAK_MS = 250;

    static readonly object s_lock = new object();
    static int s_port = 3391, s_toPort = 3390, s_count;
    static string s_to;

    static void Log(string text)
    {
        lock (s_lock) Console.WriteLine("{0:HH:mm:ss} {1}", DateTime.Now, text);
    }

    static int Main(string[] args)
    {
        TcpListener listener;
        int i;

        try {
            for (i = 0; i < args.Length; i += 2) {
                if (args[i] == "-port") s_port = int.Parse(args[i + 1]);
                else if (args[i] == "-to") s_to = args[i + 1];
                else if (args[i] == "-toport") s_toPort = int.Parse(args[i + 1]);
                else throw new FormatException();
            }
        } catch (Exception) {
            Console.WriteLine("usage: PiMCXForward [-port N] [-to host] [-toport N]");
            return 2;
        }
        try {
            listener = new TcpListener(IPAddress.Any, s_port);
            listener.ExclusiveAddressUse = true;
            listener.Start();
        } catch (SocketException e) {
            Console.WriteLine("Cannot listen on port {0}: {1}", s_port, e.Message);
            return 1;
        }
        Log(string.Format("waiting on port {0}, passing on to {1} port {2}; Ctrl+C ends", s_port, s_to ?? "this PC", s_toPort));
        for (;;) {
            try {
                new Connection(listener.AcceptSocket(), ++s_count).Start();
            } catch (SocketException e) {
                Log(e.Message);
                Thread.Sleep(100);
            }
        }
    }

    class Connection
    {
        readonly Socket m_device;
        readonly int m_number;
        Socket m_pc;
        long m_down, m_up;
        double m_peak;
        int m_ended;

        public Connection(Socket device, int number)
        {
            m_device = device;
            m_number = number;
        }

        public void Start() { Run(Connect); }

        static void Run(ThreadStart work)
        {
            Thread t = new Thread(work);
            t.IsBackground = true;
            t.Start();
        }

        void Connect()
        {
            try {
                string to = s_to ?? ((IPEndPoint)m_device.LocalEndPoint).Address.ToString();

                Log(string.Format("{0}: connection from {1}", m_number, m_device.RemoteEndPoint));
                m_pc = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
                Prepare(m_device);
                Prepare(m_pc);
                // Confirm every segment: a late confirmation is what this program is there to avoid
                try {
                    m_pc.IOControl(SIO_TCP_SET_ACK_FREQUENCY, BitConverter.GetBytes(1), null);
                } catch (SocketException e) {
                    Log(string.Format("{0}: no setting for confirmations ({1})", m_number, e.ErrorCode));
                }
                m_pc.Connect(to, s_toPort);
            } catch (Exception e) {
                End("cannot connect to the PC: " + e.Message);
                return;
            }
            Run(delegate { Pump(m_device, m_pc, false); });
            Pump(m_pc, m_device, true);
        }

        static void Prepare(Socket s)
        {
            s.NoDelay = true;
            s.ReceiveBufferSize = s.SendBufferSize = BUFFER;
        }

        void Pump(Socket from, Socket to, bool down)
        {
            byte[] data = new byte[BUFFER];
            long bytes = 0, tick = Environment.TickCount;
            string why = down ? "closed by the PC" : "closed by the extender";
            int got, sent;

            try {
                while ((got = from.Receive(data)) > 0) {
                    for (sent = 0; sent < got; ) sent += to.Send(data, sent, got - sent, SocketFlags.None);
                    if (!down) {
                        m_up += got;
                        continue;
                    }
                    m_down += got;
                    bytes += got;
                    long ms = Environment.TickCount - tick;
                    if (ms < PEAK_MS) continue;
                    if (ms < 2 * PEAK_MS) m_peak = Math.Max(m_peak, bytes / 1048.576 / ms);
                    bytes = 0;
                    tick = Environment.TickCount;
                }
            } catch (SocketException e) {
                why = string.Format("error {0} {1}", e.ErrorCode, down ? "on the way to the extender" : "on the way to the PC");
            } catch (ObjectDisposedException) {
            }
            End(why);
        }

        // Closes both sides, so that the other one notices as well
        void End(string why)
        {
            if (Interlocked.Exchange(ref m_ended, 1) != 0) return;
            m_device.Close();
            if (m_pc != null) m_pc.Close();
            Log(string.Format("{0}: {1}; {2} KB to the extender, {3} KB from it, at most {4:0.0} MB/s", m_number, why,
                m_down / 1024, m_up / 1024, m_peak));
        }
    }
}
