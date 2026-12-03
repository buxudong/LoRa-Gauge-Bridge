using System;
using System.Collections.Generic;

namespace LoRaGaugeHost
{
    internal sealed class NodeSample
    {
        public bool Missing { get; private set; }
        public ushort Ai1 { get; private set; }
        public ushort Ai2 { get; private set; }
        public byte Di1 { get; private set; }
        public byte Di2 { get; private set; }

        public NodeSample(bool missing, ushort ai1, ushort ai2, byte di1, byte di2)
        {
            Missing = missing;
            Ai1 = ai1;
            Ai2 = ai2;
            Di1 = di1;
            Di2 = di2;
        }
    }

    internal sealed class GatewayReport
    {
        public ushort Sequence { get; private set; }
        public uint UnixSeconds { get; private set; }
        public ushort ElapsedTenths { get; private set; }
        public NodeSample[] Nodes { get; private set; }

        public GatewayReport(ushort sequence, uint unixSeconds, ushort elapsedTenths, NodeSample[] nodes)
        {
            Sequence = sequence;
            UnixSeconds = unixSeconds;
            ElapsedTenths = elapsedTenths;
            Nodes = nodes;
        }
    }

    internal sealed class ReportParser
    {
        private const int PayloadLength = 86;
        private const int FrameLength = 92;
        private const int NodeOffset = 12;
        private const int NodeLength = 6;
        private const int CrcOffset = FrameLength - 2;
        public const int NodeCount = 13;

        private readonly List<byte> pending = new List<byte>(FrameLength);
        public long InvalidFrames { get; private set; }

        public void Feed(byte[] data, int count, Action<GatewayReport> onReport)
        {
            for (int i = 0; i < count; i++)
            {
                pending.Add(data[i]);
                ParseAvailable(onReport);
            }
        }

        private void ParseAvailable(Action<GatewayReport> onReport)
        {
            while (pending.Count > 0)
            {
                AlignToHeader();
                if (pending.Count < 4)
                    return;

                if (ReadUInt16(2) == PayloadLength)
                {
                    if (pending.Count < FrameLength)
                        return;

                    ushort receivedCrc = (ushort)(pending[CrcOffset] | (pending[CrcOffset + 1] << 8));
                    if (ComputeCrc() == receivedCrc)
                    {
                        GatewayReport report = Decode();
                        pending.RemoveRange(0, FrameLength);
                        onReport(report);
                        return;
                    }
                }

                InvalidFrames++;
                // A truncated frame can already contain the start of the next report.
                pending.RemoveAt(0);
            }
        }

        private void AlignToHeader()
        {
            int offset = 0;
            while (offset + 1 < pending.Count && (pending[offset] != 0xAA || pending[offset + 1] != 0x55))
                offset++;

            if (offset + 1 == pending.Count && pending[offset] != 0xAA)
                offset++;

            pending.RemoveRange(0, offset);
        }

        private GatewayReport Decode()
        {
            var nodes = new NodeSample[NodeCount];
            for (int i = 0; i < nodes.Length; i++)
            {
                int offset = NodeOffset + i * NodeLength;
                ushort ai1 = ReadUInt16(offset);
                ushort ai2 = ReadUInt16(offset + 2);
                byte di1 = pending[offset + 4];
                byte di2 = pending[offset + 5];
                bool missing = ai1 == 0xFFFF && ai2 == 0xFFFF && di1 == 0xFF && di2 == 0xFF;
                nodes[i] = new NodeSample(missing, ai1, ai2, di1, di2);
            }

            uint timestamp = ((uint)ReadUInt16(6) << 16) | ReadUInt16(8);
            return new GatewayReport(ReadUInt16(4), timestamp, ReadUInt16(10), nodes);
        }

        private ushort ReadUInt16(int offset)
        {
            return (ushort)((pending[offset] << 8) | pending[offset + 1]);
        }

        private ushort ComputeCrc()
        {
            int crc = 0xFFFF;
            for (int i = 2; i < CrcOffset; i++)
            {
                crc ^= pending[i];
                for (int bit = 0; bit < 8; bit++)
                    crc = (crc >> 1) ^ ((crc & 1) == 1 ? 0xA001 : 0);
            }
            return (ushort)crc;
        }
    }
}
