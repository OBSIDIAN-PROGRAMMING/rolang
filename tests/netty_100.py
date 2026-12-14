#!/usr/bin/env python3
"""The netty import, 100 different programs, all must pass (SPEC 10.35).

Each case is a unique RoLang program exercising one netty feature or
edge case. Every case is run three ways:
  rostudio run --json   (the IDE path, via ROSTUDIO_ROLANG)
  rolang run            (direct interpreter)
  rolang compile + run  (the native twin, stdout and exit code must match)

Deterministic fixtures (pcap captures) are written per case; tests that
need a listening service start one in the program itself on loopback.
Interface and gateway facts are asserted by shape, not by exact value,
because they differ per machine.

Run from the repo root: python3 tests/netty_100.py
"""
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RL = os.environ.get("ROLANG_BIN") or os.path.join(ROOT, "rolang")
RS = os.environ.get("ROSTUDIO_BIN") or shutil.which("rostudio") or os.path.expanduser("~/.local/bin/rostudio")
WORK = tempfile.mkdtemp(prefix="netty_100_", dir="/tmp/opencode")

CASES = []


def case(name, src, exit_code=0, out=None, contains=(), err_contains=(),
         no_compile=False, files=None):
    CASES.append(dict(name=name, src=src, exit=exit_code, out=out,
                      contains=list(contains), err_contains=list(err_contains),
                      no_compile=no_compile, files=files or {}))


def P(body, imports=("netty", "quickprt")):
    head = "".join(f"rolang::import::<{i}>\n" for i in imports)
    return head + "stack->main() {\n" + body + "\n  }\n}\n"


# ---------------------------------------------------------------- pcap fixtures
def _ip4(src, dst, proto, payload):
    hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), 1, 0, 64, proto, 0,
                      bytes(map(int, src.split("."))), bytes(map(int, dst.split("."))))
    s = 0
    for i in range(0, len(hdr), 2):
        s += (hdr[i] << 8) + (hdr[i + 1] if i + 1 < len(hdr) else 0)
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    c = (~s) & 0xFFFF
    return hdr[:10] + struct.pack("!H", c) + hdr[12:] + payload


def _tcp(sp, dp, data=b""):
    return struct.pack("!HHIIBBHHH", sp, dp, 1, 0, 0x50, 0x02, 65535, 0, 0) + data


def _udp(sp, dp, data=b""):
    return struct.pack("!HHHH", sp, dp, 8 + len(data), 0) + data


def _eth(payload, ethertype=0x0800):
    return bytes.fromhex("001122334455") + bytes.fromhex("66778899aabb") + struct.pack("!H", ethertype) + payload


BASIC = [
    _eth(_ip4("10.0.0.1", "10.0.0.2", 6, _tcp(12345, 80))),
    _eth(_ip4("10.0.0.2", "10.0.0.1", 6, _tcp(80, 12345))),
    _eth(_ip4("10.0.0.3", "10.0.0.4", 17, _udp(5353, 53, b"hi"))),
    _eth(_ip4("10.0.0.5", "10.0.0.6", 1, bytes.fromhex("0800000000010001"))),
]


def _pcap(packets, linktype=1, magic=0xa1b2c3d4, endian="<", nano=False):
    frac_magic = 0xa1b23c4d if nano else 0xa1b2c3d4
    out = struct.pack(endian + "IHHiIII", frac_magic, 2, 4, 0, 0, 65535, linktype)
    for i, p in enumerate(packets):
        out += struct.pack(endian + "IIII", 1000 + i, (500000000 if nano else 500000) * i, len(p), len(p)) + p
    return out


def pcap_files():
    v6 = _eth(b"\x60\x00\x00\x00" + struct.pack("!HBB", 8, 17, 64) + bytes(16) +
              b"\x20\x01\x0d\xb8" + bytes(12) + _udp(9999, 53, b"v6"), 0x86DD)
    arp = _eth(struct.pack("!HHBBH6s4s6s4s", 1, 0x0800, 6, 4, 1,
                           bytes.fromhex("001122334455"), bytes([10, 0, 0, 1]),
                           bytes(6), bytes([10, 0, 0, 2])), 0x0806)
    return {
        "basic.pcap": _pcap(BASIC),
        "swap.pcap": _pcap(BASIC, endian=">"),
        "nano.pcap": _pcap(BASIC, nano=True),
        "raw.pcap": _pcap([_ip4("10.0.0.9", "10.0.0.10", 17, _udp(4000, 4001, b"raw"))], linktype=101),
        "v6.pcap": _pcap([v6]),
        "arp.pcap": _pcap([arp]),
        "empty.pcap": _pcap([]),
        "bad.pcap": b"this is not a pcap file at all",
        "trunc.pcap": _pcap(BASIC[:1])[:-10],
    }


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


# ================================================================ interfaces & system
case("iface-list-up", P(
    '    let ifs := network_interfaces();\n'
    '    prt_("n={} has_lo={}", ifs.len >= 1, ifs.contains("lo"));'),
    out="n=true has_lo=true\n")
case("iface-list-all", P(
    '    let ifs := all_interfaces();\n'
    '    prt_("has_lo={}", ifs.contains("lo"));'),
    out="has_lo=true\n")
case("iface-addresses-lo", P(
    '    let a := interface_addresses("lo");\n'
    '    prt_("{} {}", a.contains("127.0.0.1"), a.contains("::1"));'),
    out="true true\n")
case("iface-mac-lo", P(
    '    let m := interface_mac("lo");\n'
    '    prt_("len={} colons={}", m.len == 17, m.contains(":"));'),
    out="len=true colons=true\n")
case("iface-up-lo", P(
    '    prt_("{} {}", interface_up("lo"), interface_up("nope0"));'),
    out="true false\n")
case("iface-missing-range", P(
    '    prt_("before");\n'
    '    let a := interface_addresses("nope0");\n'
    '    prt_("never {}", a);'),
    exit_code=5, contains=["before"], err_contains=["no network interface named"])
case("gateway-shape", P(
    '    let gw := default_gateway();\n'
    '    prt_("nonempty={}", gw.len > 0);'),
    out="nonempty=true\n")
case("gateway-stmt", P(
    '    netty default gateway as gw;\n'
    '    prt_("nonempty={}", gw.len > 0);'),
    out="nonempty=true\n")
case("bytes-sane", P(
    '    let tx := bytes_sent();\n'
    '    let rx := bytes_received();\n'
    '    prt_("sane={}", tx >= 0 && rx >= 0);'),
    out="sane=true\n")
case("connections-array", P(
    '    let c := connections();\n'
    '    let mut shaped := true;\n'
    '    for line in c {\n'
    '        if !line.contains(" -> ") {\n'
    '            shaped = false;\n'
    '          }\n'
    '        }\n'
    '      }\n'
    '    }\n'
    '    prt_("shaped={}", shaped);'),
    out="shaped=true\n")
case("connections-stmt", P(
    '    netty connections as c;\n'
    '    prt_("array={}", c.len >= 0);'),
    out="array=true\n")
case("bytes-stmt", P(
    '    netty bytes sent as tx;\n'
    '    netty bytes received as rx;\n'
    '    prt_("sane={}", tx >= 0 && rx >= 0);'),
    out="sane=true\n")

# ================================================================ addresses and subnets
case("parse-ipv4", P(
    '    prt_("{} {}", parse_ipv4("10.1.2.3"), ip_to_int("255.255.255.255"));'),
    out="167838211 4294967295\n")
case("int-to-ip", P(
    '    prt_("{} {}", int_to_ip(3232235777), int_to_ip(0));'),
    out="192.168.1.1 0.0.0.0\n")
case("int-to-ip-range", P(
    '    prt_("before");\n'
    '    let x := int_to_ip(4294967296);\n'
    '    prt_("never {}", x);'),
    exit_code=5, contains=["before"], err_contains=["between 0 and 4294967295"])
case("parse-bad-ip", P(
    '    let x := parse_ipv4("10.0.0.999");\n'
    '    prt_("never {}", x);'),
    exit_code=6, err_contains=["could not parse '10.0.0.999'"])
case("ip-version", P(
    '    prt_("{} {} {}", ip_version("10.0.0.1"), ip_version("2001:db8::1"), ip_version("nope"));'),
    out="4 6 0\n")
case("is-ip", P(
    '    prt_("{} {} {}", is_ip("192.168.0.1"), is_ip("::1"), is_ip("1.2.3"));'),
    out="true true false\n")
case("private-addresses", P(
    '    prt_("{} {} {} {}", ip_is_private("10.0.0.1"), ip_is_private("8.8.8.8"),\n'
    '         ip_is_private("127.0.0.1"), ip_is_private("fe80::1"));'),
    out="true false true true\n")
case("loopback-addresses", P(
    '    prt_("{} {} {}", is_loopback("127.0.0.1"), is_loopback("8.8.8.8"), is_loopback("::1"));'),
    out="true false true\n")
case("multicast-addresses", P(
    '    prt_("{} {}", is_multicast("224.0.0.1"), is_multicast("10.0.0.1"));'),
    out="true false\n")
case("cidr-network", P(
    '    prt_("{} {}", cidr_network("192.168.1.130/25"), cidr_network("10.9.9.9"));'),
    out="192.168.1.128 10.9.9.9\n")
case("cidr-broadcast", P(
    '    prt_("{} {}", cidr_broadcast("192.168.1.130/25"), cidr_broadcast("10.0.0.0/8"));'),
    out="192.168.1.255 10.255.255.255\n")
case("cidr-prefix-count", P(
    '    prt_("{} {} {} {}", cidr_prefix("192.168.1.130/25"), cidr_count("192.168.1.130/25"),\n'
    '         cidr_prefix("10.0.0.1"), cidr_count("10.0.0.1"));'),
    out="25 128 32 1\n")
case("hostmask", P(
    '    prt_("{} {} {}", hostmask("192.168.1.0/24"), hostmask("10.0.0.0/8"), hostmask("2001:db8::/32"));'),
    out="0.0.0.255 0.255.255.255 ::ffff:ffff:ffff:ffff:ffff:ffff\n")
case("subnet-yes", P(
    '    prt_("{} {}", in_subnet("192.168.1.5", "192.168.1.0/24"), in_subnet("10.1.2.3", "10.0.0.0/8"));'),
    out="true true\n")
case("subnet-no", P(
    '    prt_("{} {}", in_subnet("192.168.2.5", "192.168.1.0/24"), in_subnet("11.0.0.1", "10.0.0.0/8"));'),
    out="false false\n")
case("subnet-v6", P(
    '    prt_("{} {}", in_subnet("2001:db8::5", "2001:db8::/32"), in_subnet("2001:db9::5", "2001:db8::/32"));'),
    out="true false\n")
case("subnet-family-mismatch", P(
    '    prt_("{}", in_subnet("10.0.0.1", "::/0"));'),
    out="false\n")
case("cidr-bad-text", P(
    '    let x := cidr_network("not-an-address");\n'
    '    prt_("never {}", x);'),
    exit_code=6, err_contains=["could not parse 'not-an-address'"])
case("cidr-v6-count-range", P(
    '    prt_("before");\n'
    '    let x := cidr_count("2001:db8::/32");\n'
    '    prt_("never {}", x);'),
    exit_code=5, contains=["before"], err_contains=["too many addresses"])

# ================================================================ DNS, probes, parallel
case("resolve-localhost", P(
    '    let a := resolve("localhost");\n'
    '    prt_("has_v4={}", a.contains("127.0.0.1"));'),
    out="has_v4=true\n")
case("resolve-failure", P(
    '    let a := resolve("invalid.invalid");\n'
    '    prt_("never {}", a);'),
    exit_code=8, err_contains=["could not resolve"])
case("reverse-name", P(
    '    prt_("{}", reverse_name("127.0.0.1"));'),
    out="localhost\n")
case("reverse-name-bad", P(
    '    let n := reverse_name("not-an-ip");\n'
    '    prt_("never {}", n);'),
    exit_code=6, err_contains=["is not an IP address"])
case("port-closed", P(
    '    prt_("{} {}", port_open("127.0.0.1", 1), can_connect("127.0.0.1", 1, 1));'),
    out="false false\n")
case("local-ip-shape", P(
    '    prt_("nonempty={}", local_ip().len > 0);'),
    out="nonempty=true\n")
case("open-ports-stmt", P(
    '    netty open ports on "127.0.0.1" 1..10 as ports;\n'
    '    prt_("empty={}", ports.len == 0);'),
    out="empty=true\n")
case("probe-parallel-stmt", P(
    '    netty probe "127.0.0.1" 1..10 in parallel as ports;\n'
    '    prt_("empty={}", ports.len == 0);'),
    out="empty=true\n")
case("scan-parallel-fn", P(
    '    let ports := scan_parallel("127.0.0.1", 1, 10, 4);\n'
    '    prt_("empty={}", ports.len == 0);'),
    out="empty=true\n")
PORT_A = free_port()
case("port-open-open", (
    'rolang::import::<netty>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n'
    'make event ready;\n'
    'build-> srv(port: i64) -> i64 {\n'
    '    set_server(sprint("127.0.0.1:{}", port)) {\n'
    '        signal ready;\n'
    '        accept;\n'
    '        close;\n'
    '      }\n'
    '    }\n'
    '    return 0;\n'
    '  }\n}\n'
    'stack->main() {\n'
    f'    start thread srv({PORT_A}) as job;\n'
    '    wait for signal ready;\n'
    f'    prt_("open={{}}", port_open("127.0.0.1", {PORT_A}));\n'
    '    wait for job;\n'
    '  }\n}\n'),
    out="open=true\n")
PORT_B = free_port()
case("banner-http", (
    'rolang::import::<backend>\nrolang::import::<netty>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\nrolang::import::<time>\nrolang::import::<quickprt>\n'
    'build-> ping() -> void {\n    reply_text(200, "pong");\n  }\n}\n'
    'build-> serve(app: i64, port: i64) -> i64 {\n    serve_requests(app, port, 1);\n    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    let app = create_backend();\n'
    '    on_get(app, "/ping", ping);\n'
    '    on_get(app, "/", ping);\n'
    f'    start thread serve(app, {PORT_B}) as job;\n'
    '    let mut up := false;\n'
    '    for i in 0..50 {\n'
    f'        probe "127.0.0.1:{PORT_B}" as now_up;\n'
    '        if now_up { up = true; break; }}\n'
    '        sleep for 100 milliseconds;\n'
    '      }\n'
    '    }\n'
    f'    netty banner from "127.0.0.1" port {PORT_B} as text;\n'
    '    prt_("up={} http={}", up, text.contains("200"));\n'
    '    wait for job;\n'
    '  }\n}\n'),
    out="up=true http=true\n")
case("nmap-scan-stmt", P(
    '    netty nmap scan "127.0.0.1" with "-p 1" as out;\n'
    '    prt_("has_port={} closed={}", out.contains("1/tcp"), out.contains("closed"));'),
    out="has_port=true closed=true\n")
case("nmap-scan-fn", P(
    '    let out := nmap_scan("127.0.0.1", "-p 1");\n'
    '    prt_("has_port={}", out.contains("1/tcp"));'),
    out="has_port=true\n")

# ================================================================ packet parsing and crafting
case("craft-udp-hex", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 40000, 53, "hi");\n'
    '    prt_("{}", h);'),
    out="4500001e001e0000401166af0a0000010a0000029c400035000ae6f86869\n")
case("craft-udp-summary", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 40000, 53, "hi");\n'
    '    prt_("{}", packet_summary(h));'),
    out="ipv4 udp 10.0.0.1:40000 -> 10.0.0.2:53 ttl=64 len=30\n")
case("craft-udp-fields", P(
    '    let h := craft_udp("192.168.1.10", "8.8.8.8", 5555, 53, "x");\n'
    '    prt_("{} {} {} {} {}", packet_field(h, "src"), packet_field(h, "dst"),\n'
    '         packet_field(h, "sport"), packet_field(h, "dport"), packet_field(h, "proto"));'),
    out="192.168.1.10 8.8.8.8 5555 53 udp\n")
case("craft-icmp-summary", P(
    '    let h := craft_icmp("10.0.0.1", "10.0.0.2", 7, 1, "ping");\n'
    '    prt_("{}", packet_summary(h));'),
    out="ipv4 icmp 10.0.0.1 -> 10.0.0.2 ttl=64 len=32\n")
case("craft-icmp-version-ttl", P(
    '    let h := craft_icmp("10.0.0.1", "10.0.0.2", 7, 1, "ping");\n'
    '    prt_("{} {} {}", packet_field(h, "version"), packet_field(h, "ttl"), packet_field(h, "len"));'),
    out="4 64 32\n")
case("packet-field-protocol-word", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 1, 2, "");\n'
    '    prt_("{}", packet_field(h, "protocol"));'),
    out="udp\n")
case("packet-field-unknown", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 1, 2, "");\n'
    '    let v := packet_field(h, "bogus");\n'
    '    prt_("never {}", v);'),
    exit_code=5, err_contains=["unknown packet field"])
case("packet-summary-bad-hex", P(
    '    let s := packet_summary("zzz");\n'
    '    prt_("never {}", s);'),
    exit_code=6, err_contains=["could not read the packet"])
case("packet-summary-not-ip", P(
    '    let s := packet_summary("deadbeef");\n'
    '    prt_("never {}", s);'),
    exit_code=6, err_contains=["not an IPv4 or IPv6 packet"])
case("packet-ethernet-frame", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 1000, 2000, "eth");\n'
    '    let frame := "00112233445566778899aabb0800" + h;\n'
    '    prt_("{}", packet_summary(frame));'),
    out="ipv4 udp 10.0.0.1:1000 -> 10.0.0.2:2000 ttl=64 len=31\n")
case("hex-roundtrip", P(
    '    let h := hex_of("Otter Harbor");\n'
    '    prt_("{} {}", h, text_of(h));'),
    out="4f7474657220486172626f72 Otter Harbor\n")
case("hex-with-separators", P(
    '    prt_("{}", text_of("0x4f 74:74-65 72"));'),
    out="Otter\n")
case("hex-odd-length", P(
    '    let t := text_of("abc");\n'
    '    prt_("never {}", t);'),
    exit_code=6, err_contains=["text_of needs hex bytes"])
case("hex-non-hex", P(
    '    let t := text_of("zz");\n'
    '    prt_("never {}", t);'),
    exit_code=6, err_contains=["text_of needs hex bytes"])
case("craft-udp-bad-address", P(
    '    let h := craft_udp("nope", "10.0.0.2", 1, 2, "");\n'
    '    prt_("never {}", h);'),
    exit_code=6, err_contains=["needs IPv4 source and destination"])
case("craft-udp-bad-port", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 70000, 2, "");\n'
    '    prt_("never {}", h);'),
    exit_code=5, err_contains=["ports must be between 0 and 65535"])

# ================================================================ capture decoding
F = pcap_files()
BASIC_LINES = [
    "1 tcp 10.0.0.1:12345 -> 10.0.0.2:80 len=54",
    "2 tcp 10.0.0.2:80 -> 10.0.0.1:12345 len=54",
    "3 udp 10.0.0.3:5353 -> 10.0.0.4:53 len=44",
    "4 icmp 10.0.0.5 -> 10.0.0.6 len=42",
]
case("capture-packets", P(
    '    prt_("{}", capture_packets("basic.pcap"));'),
    files=F, out="4\n")
case("capture-bytes", P(
    '    prt_("{}", capture_bytes("basic.pcap"));'),
    files=F, out="194\n")
case("capture-duration", P(
    '    prt_("{}", capture_duration("basic.pcap"));'),
    files=F, out="4.5\n")
case("capture-protocols", P(
    '    prt_("{}", capture_protocols("basic.pcap"));'),
    files=F, out="[icmp 1, tcp 2, udp 1]\n")
case("capture-empty", P(
    '    prt_("{} {}", capture_packets("empty.pcap"), capture_protocols("empty.pcap"));'),
    files=F, out="0 []\n")
case("capture-lines", P(
    '    let lines := packets_of_capture("basic.pcap");\n'
    '    for ln in lines { prt_("{}", ln); }\n'
    '    }'),
    files=F, out="\n".join(BASIC_LINES) + "\n")
case("capture-lines-filter-tcp", P(
    '    let lines := packets_of_capture("basic.pcap");\n'
    '    netty packets of capture "basic.pcap" matching "tcp" as tcp_lines;\n'
    '    prt_("all={} tcp={}", lines.len, tcp_lines.len);\n'
    '    for ln in tcp_lines { prt_("{}", ln); }\n'
    '    }'),
    files=F, out="all=4 tcp=2\n" + "\n".join(BASIC_LINES[:2]) + "\n")
case("capture-matching-udp", P(
    '    netty packets of capture "basic.pcap" matching "udp" as lines;\n'
    '    prt_("{}", lines);'),
    files=F, out="[3 udp 10.0.0.3:5353 -> 10.0.0.4:53 len=44]\n")
case("capture-matching-arp", P(
    '    netty packets of capture "arp.pcap" matching "arp" as lines;\n'
    '    prt_("n={}", lines.len);'),
    files=F, out="n=1\n")
case("capture-analyze", P(
    '    let r := analyze_capture("basic.pcap");\n'
    '    for ln in r { prt_("{}", ln); }\n'
    '    }'),
    files=F, out="packets 4\nbytes 194\nduration 4.500000\ntcp 2\nudp 1\nicmp 1\n")
case("capture-analyze-stmt", P(
    '    netty analyze capture "basic.pcap" as r;\n'
    '    prt_("{}", r.contains("packets 4"));'),
    files=F, out="true\n")
case("capture-inspect-stmt", P(
    '    netty inspect capture "basic.pcap" as s;\n'
    '    prt_("{}", s);'),
    files=F, out="[icmp 1, tcp 2, udp 1]\n")
case("capture-stmt", P(
    '    netty packets of capture "basic.pcap" as lines;\n'
    '    prt_("{}", lines.len);'),
    files=F, out="4\n")
case("capture-raw-linktype", P(
    '    let lines := packets_of_capture("raw.pcap");\n'
    '    prt_("{}", lines);'),
    files=F, out="[1 udp 10.0.0.9:4000 -> 10.0.0.10:4001 len=31]\n")
case("capture-nano-timestamps", P(
    '    prt_("{} {}", capture_packets("nano.pcap"), capture_duration("nano.pcap"));'),
    files=F, out="4 4.5\n")
case("capture-swapped-magic", P(
    '    prt_("{} {}", capture_packets("swap.pcap"), capture_bytes("swap.pcap"));'),
    files=F, out="4 194\n")
case("capture-v6", P(
    '    prt_("{}", capture_protocols("v6.pcap"));'),
    files=F, out="[udp 1]\n")
case("capture-missing-file", P(
    '    let n := capture_packets("nope.pcap");\n'
    '    prt_("never {}", n);'),
    exit_code=2, err_contains=["could not read capture 'nope.pcap'"])
case("capture-bad-magic", P(
    '    let n := capture_packets("bad.pcap");\n'
    '    prt_("never {}", n);'),
    files=F, exit_code=6, err_contains=["is not a pcap capture"])
case("capture-truncated", P(
    '    prt_("{}", capture_packets("trunc.pcap"));'),
    files=F, out="0\n")
case("capture-arp-only", P(
    '    prt_("{} {} {}", capture_protocols("arp.pcap"), capture_packets("arp.pcap"), capture_duration("arp.pcap"));'),
    files=F, out="[arp 1] 1 0\n")
case("capture-icmp-lines", P(
    '    let lines := packets_of_capture("basic.pcap");\n'
    '    netty packets of capture "basic.pcap" matching "icmp" as icmp_lines;\n'
    '    prt_("{} {}", lines.len, icmp_lines);'),
    files=F, out="4 [4 icmp 10.0.0.5 -> 10.0.0.6 len=42]\n")
case("capture-lines-before-error", P(
    '    prt_("before");\n'
    '    let lines := packets_of_capture("bad.pcap");\n'
    '    prt_("never {}", lines);'),
    files=F, exit_code=6, contains=["before"], err_contains=["is not a pcap capture"])

# ================================================================ English statement forms
case("subnet-stmt", P(
    '    netty in subnet "192.168.1.5" inside "192.168.1.0/24" as yes;\n'
    '    prt_("{}", yes);'),
    out="true\n")
case("addresses-stmt", P(
    '    netty addresses of "lo" as a;\n'
    '    prt_("{}", a.contains("127.0.0.1"));'),
    out="true\n")
case("mac-stmt", P(
    '    netty hardware address of "lo" as m;\n'
    '    prt_("{}", m.len == 17);'),
    out="true\n")
case("my-address-stmt", P(
    '    netty my address as me;\n'
    '    prt_("nonempty={}", me.len > 0);'),
    out="nonempty=true\n")
case("resolve-stmt", P(
    '    netty resolve "localhost" as a;\n'
    '    prt_("has_v4={}", a.contains("127.0.0.1"));'),
    out="has_v4=true\n")

# ================================================================ compatibility and errors
case("user-fn-resolve-wins", (
    'rolang::import::<quickprt>\n'
    'build-> resolve(h: string) -> [string] {\n'
    '    return ["shadowed " + h];\n'
    '  }\n}\n'
    'stack->main() {\n'
    '    prt_("{}", resolve("x"));\n'
    '  }\n}\n'),
    out="[shadowed x]\n")
case("user-fn-in-subnet-wins", (
    'rolang::import::<netty>\nrolang::import::<quickprt>\n'
    'build-> in_subnet(a: string, b: string) -> bool {\n'
    '    return a == b;\n'
    '  }\n}\n'
    'stack->main() {\n'
    '    prt_("{} {}", in_subnet("x", "x"), in_subnet("1.2.3.4", "10.0.0.0/8"));\n'
    '  }\n}\n'),
    out="true false\n")
case("no-import-builtin", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    prt_("{}", is_ip("10.0.0.1"));\n'
    '  }\n}\n'),
    exit_code=1, no_compile=True, err_contains=["needs the netty import"])
case("no-import-stmt", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    netty resolve "localhost" as a;\n'
    '    prt_("{}", a);\n'
    '  }\n}\n'),
    exit_code=1, no_compile=True, err_contains=["netty statements need the netty import"])
case("banner-port-type-error", P(
    '    netty banner from "127.0.0.1" port "80" as t;\n'
    '    prt_("{}", t);'),
    exit_code=4, no_compile=True, err_contains=["type mismatch"])
case("combined-tour", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 40000, 53, "hi");\n'
    '    let s := packet_summary(h);\n'
    '    let yes := in_subnet("192.168.1.5", "192.168.1.0/24");\n'
    '    let gw := default_gateway();\n'
    '    let me := local_ip();\n'
    '    let lines := packets_of_capture("basic.pcap");\n'
    '    let hex := hex_of("netty");\n'
    '    prt_("summary={}", s);\n'
    '    prt_("yes={} gw={} me={} lines={} hex={}", yes, gw.len > 0, me.len > 0, lines.len, hex);'),
    files=F,
    out="summary=ipv4 udp 10.0.0.1:40000 -> 10.0.0.2:53 ttl=64 len=30\n"
        "yes=true gw=true me=true lines=4 hex=6e65747479\n")


case("packet-ipv6-summary", P(
    '    let h := "600000000008114020010db800000000000000000000000120010db80000000000000000000000023039003500080000";\n'
    '    prt_("{}", packet_summary(h));'),
    out="ipv6 udp 2001:db8::1:12345 -> 2001:db8::2:53 ttl=64 len=48\n")
case("craft-udp-empty-payload", P(
    '    let h := craft_udp("10.0.0.1", "10.0.0.2", 1, 2, "");\n'
    '    prt_("{}", packet_summary(h));'),
    out="ipv4 udp 10.0.0.1:1 -> 10.0.0.2:2 ttl=64 len=28\n")
case("capture-filter-no-match", P(
    '    netty packets of capture "basic.pcap" matching "arp" as lines;\n'
    '    prt_("{}", lines);'),
    files=F, out="[]\n")
case("iface-addresses-sorted", P(
    '    let a := interface_addresses("lo");\n'
    '    let mut sorted := true;\n'
    '    for i in 1..a.len {\n'
    '        if a[i] < a[i - 1] {\n'
    '            sorted = false;\n'
    '          }\n'
    '        }\n'
    '      }\n'
    '    }\n'
    '    prt_("sorted={} unique={}", sorted, a.len == 2);'),
    out="sorted=true unique=true\n")
case("subnet-zero-prefix", P(
    '    prt_("{} {}", in_subnet("8.8.8.8", "0.0.0.0/0"), cidr_count("0.0.0.0/0"));'),
    out="true 4294967296\n")
case("hex-of-empty", P(
    '    let h := hex_of("");\n'
    '    prt_("[] {}", h.len);'),
    out="[] 0\n")


# ---------------------------------------------------------------- runner
def run(cmd, cwd, env=None, inp=None, timeout=180):
    e = dict(os.environ)
    e["ROLANG_GUI_HEADLESS"] = "1"
    e["ROLANG_AI_SIM"] = "1"
    if env:
        e.update(env)
    try:
        return subprocess.run(cmd, capture_output=True, text=True, cwd=cwd, env=e,
                              input=inp, timeout=timeout)
    except subprocess.TimeoutExpired as ex:
        # Report a timeout as a normal failed run instead of crashing.
        return subprocess.CompletedProcess(cmd, -99,
                                           (ex.stdout or b"").decode() if isinstance(ex.stdout, bytes) else (ex.stdout or ""),
                                           f"TIMEOUT after {timeout}s")


def main():
    if len(CASES) != 100:
        print(f"the suite must have exactly 100 cases, found {len(CASES)}")
        return 2
    failures = []
    for idx, c in enumerate(CASES, 1):
        d = os.path.join(WORK, f"{idx:03d}_{c['name']}")
        os.makedirs(d, exist_ok=True)
        for fname, content in c["files"].items():
            with open(os.path.join(d, fname), "wb") as fh:
                fh.write(content)
        main_path = os.path.join(d, "main.ro")
        with open(main_path, "w") as fh:
            fh.write(c["src"])
        problems = []
        rs = run([RS, "run", main_path, "--json"], d, env={"ROSTUDIO_ROLANG": RL})
        try:
            rj = json.loads(rs.stdout)
        except Exception:
            rj = {}
        if not rj:
            problems.append(f"rostudio returned no JSON: {rs.stdout[:200]!r} {rs.stderr[:200]!r}")
            rj = {"stdout": "", "stderr": "", "exitCode": rs.returncode}
        ide_out, ide_err, ide_exit = rj.get("stdout", ""), rj.get("stderr", ""), rj.get("exitCode")
        if ide_exit != c["exit"]:
            problems.append(f"rostudio exit {ide_exit} != {c['exit']}: {ide_err[:300]!r}")
        if c["out"] is not None and ide_out != c["out"]:
            problems.append(f"stdout mismatch:\n got={ide_out!r}\n want={c['out']!r}")
        for needle in c["contains"]:
            if needle not in ide_out:
                problems.append(f"stdout missing {needle!r}: {ide_out[:300]!r}")
        for needle in c["err_contains"]:
            if needle not in ide_err:
                problems.append(f"stderr missing {needle!r}: {ide_err[:300]!r}")
        direct = run([RL, "run", main_path], d)
        if direct.stdout != ide_out or direct.returncode != ide_exit:
            problems.append(f"direct rolang differs: exit {direct.returncode} vs {ide_exit}, "
                            f"stdout {direct.stdout[:200]!r}")
        if not c["no_compile"]:
            binary = os.path.join(d, "prog")
            cc = run([RL, "compile", main_path, "-o", binary], d)
            if cc.returncode != 0:
                problems.append(f"compile failed: {(cc.stdout + cc.stderr)[:400]}")
            else:
                nat = run([binary], d)
                if nat.stdout != ide_out or nat.returncode != ide_exit:
                    problems.append(f"native differs: exit {nat.returncode} vs {ide_exit}, "
                                    f"stdout {nat.stdout[:200]!r}")
        if problems:
            failures.append((c["name"], problems))
            print(f"FAIL {idx:03d} {c['name']}")
            for p in problems:
                print("   !", p.replace("\n", " | ")[:400])
        else:
            print(f"PASS {idx:03d} {c['name']}")
    print(f"\nnetty: {len(CASES) - len(failures)}/{len(CASES)} passed")
    if failures:
        print("failed:", ", ".join(n for n, _ in failures))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
