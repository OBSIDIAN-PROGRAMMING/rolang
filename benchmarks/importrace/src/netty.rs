use std::net::Ipv4Addr;
use std::str::FromStr;

fn parse_ipv4(s: &str) -> i64 {
    u32::from(Ipv4Addr::from_str(s).unwrap()) as i64
}
fn cidr_prefix(s: &str) -> i64 {
    s.split('/').nth(1).map(|p| p.parse().unwrap()).unwrap_or(32)
}
fn in_subnet(ip: &str, cidr: &str) -> bool {
    let addr = u32::from(Ipv4Addr::from_str(ip).unwrap());
    let mut it = cidr.splitn(2, '/');
    let base = u32::from(Ipv4Addr::from_str(it.next().unwrap()).unwrap());
    let pref: u32 = it.next().map(|p| p.parse().unwrap()).unwrap_or(32);
    let mask = if pref == 0 { 0 } else { u32::MAX << (32 - pref) };
    (addr & mask) == (base & mask)
}
fn is_private(ip: &str) -> bool {
    let v = u32::from(Ipv4Addr::from_str(ip).unwrap());
    let a = v >> 24;
    a == 10
        || a == 127
        || (v >> 20) == 0xAC1
        || (v >> 16) == 0xC0A8
        || (v >> 16) == 0xA9FE
        || (v >> 22) == 0x64
}
fn main() {
    let mut t: i64 = 0;
    for _ in 0..20000 {
        t += parse_ipv4("10.20.30.40");
        t += cidr_prefix("192.168.1.0/24");
        if in_subnet("10.9.8.7", "10.0.0.0/8") {
            t += 1;
        }
        if is_private("172.16.5.4") {
            t += 2;
        }
    }
    println!("t={}", t);
}
