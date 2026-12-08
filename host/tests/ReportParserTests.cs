using System;
using System.Collections.Generic;

namespace LoRaGaugeHost
{
    public static class ReportParserTests
    {
        // Captured gateway report for SEQ 240, with nodes 1, 3 and 4 present.
        private const string PartialNodes = "AA 55 00 56 00 F0 00 00 00 00 00 41 06 0A 07 32 00 00 FF FF FF FF FF FF 05 F4 07 48 00 00 06 01 07 41 00 00 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF A0 1B";
        // SEQ 241, nonzero timestamp and all 13 node slots missing.
        private const string NoNodes = "AA 55 00 56 00 F1 65 00 00 01 00 02 FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF FF ED 07";

        public static void Run()
        {
            byte[] first = ParseHex(PartialNodes);
            byte[] second = ParseHex(NoNodes);
            SplitHeaderAndFrames(first, second);
            BadCandidatesRecover(first);
        }

        private static void SplitHeaderAndFrames(byte[] first, byte[] second)
        {
            var parser = new ReportParser();
            var reports = new List<GatewayReport>();
            parser.Feed(new byte[] { 0x03, 0xAA, 0xAA }, 3, reports.Add);
            var joined = new List<byte>(first);
            joined.RemoveAt(0);
            joined.AddRange(second);
            joined.AddRange(first);

            byte[] buffer = joined.ToArray();
            parser.Feed(buffer, 7, reports.Add);
            Check(reports.Count == 0, "A partial frame must wait for the rest of its data.");

            byte[] remaining = joined.GetRange(7, joined.Count - 7).ToArray();
            parser.Feed(remaining, remaining.Length - first.Length, reports.Add);
            Check(reports.Count == 2 && parser.InvalidFrames == 0,
                "Decode both concatenated reports and ignore bytes past the actual read count.");

            GatewayReport report = reports[0];
            Check(report.Sequence == 240 && report.ElapsedTenths == 65 && report.UnixSeconds == 0,
                "Decode the captured report metadata.");
            Check(report.Nodes.Length == 13 && report.Nodes[1].Missing && report.Nodes[12].Missing,
                "Preserve missing slots and all 13 nodes.");
            Check(report.Nodes[0].Ai1 == 1546 && report.Nodes[0].Ai2 == 1842 &&
                report.Nodes[0].Di1 == 0 && report.Nodes[0].Di2 == 0 && !report.Nodes[3].Missing,
                "Preserve captured node measurements.");

            Check(reports[1].Sequence == 241 && reports[1].UnixSeconds == 0x65000001 &&
                Array.TrueForAll(reports[1].Nodes, node => node.Missing),
                "Decode a timestamp and an all-missing report.");
        }

        private static void BadCandidatesRecover(byte[] frame)
        {
            var parser = new ReportParser();
            var reports = new List<GatewayReport>();
            var input = new List<byte> { 0xAA, 0x55, 0x00, 0x57 };
            byte[] badCrc = (byte[])frame.Clone();
            badCrc[14] ^= 1;
            input.AddRange(badCrc);
            input.AddRange(new ArraySegment<byte>(frame, 0, 21));
            input.AddRange(frame);

            parser.Feed(input.ToArray(), input.Count, reports.Add);
            Check(reports.Count == 1 && reports[0].Sequence == 240 && parser.InvalidFrames == 3,
                "Reject an invalid length, bad CRC and truncated frame, then recover the next report.");
        }

        private static byte[] ParseHex(string hex)
        {
            return Array.ConvertAll(hex.Split(' '), value => Convert.ToByte(value, 16));
        }

        private static void Check(bool condition, string message)
        {
            if (!condition)
                throw new InvalidOperationException(message);
        }
    }
}
