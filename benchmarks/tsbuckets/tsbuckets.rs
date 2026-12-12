// tsbuckets.rs -- per-host timestamp buckets in Rust.
// lines() + fixed-offset digit parsing + days-from-civil,
// own SHA-256. Same output as the other versions.
use std::env;
use std::fs;
use std::io::{BufRead, BufReader};
use std::process::exit;

fn sha256_hex(input: &str) -> String {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2,
    ];
    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab,
        0x5be0cd19,
    ];
    let mut data: Vec<u8> = input.as_bytes().to_vec();
    let bitlen = (input.len() as u64) * 8;
    data.push(0x80);
    while data.len() % 64 != 56 {
        data.push(0);
    }
    data.extend_from_slice(&bitlen.to_be_bytes());
    for chunk in data.chunks_exact(64) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([
                chunk[i * 4],
                chunk[i * 4 + 1],
                chunk[i * 4 + 2],
                chunk[i * 4 + 3],
            ]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16]
                .wrapping_add(s0)
                .wrapping_add(w[i - 7])
                .wrapping_add(s1);
        }
        let (mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh) =
            (h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ (!e & g);
            let t1 = hh
                .wrapping_add(s1)
                .wrapping_add(ch)
                .wrapping_add(K[i])
                .wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let mj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = s0.wrapping_add(mj);
            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(t1);
            d = c;
            c = b;
            b = a;
            a = t1.wrapping_add(t2);
        }
        h[0] = h[0].wrapping_add(a);
        h[1] = h[1].wrapping_add(b);
        h[2] = h[2].wrapping_add(c);
        h[3] = h[3].wrapping_add(d);
        h[4] = h[4].wrapping_add(e);
        h[5] = h[5].wrapping_add(f);
        h[6] = h[6].wrapping_add(g);
        h[7] = h[7].wrapping_add(hh);
    }
    let mut out = String::with_capacity(64);
    for v in h.iter() {
        out.push_str(&format!("{:08x}", v));
    }
    out
}

#[derive(Default)]
struct Agg {
    count: i64,
    sum: i64,
    first: i64,
    last: i64,
}

fn days_from_civil(y0: i64, m: i64, d: i64) -> i64 {
    let y = y0 - if m <= 2 { 1 } else { 0 };
    let era = if y >= 0 { y } else { y - 399 } / 400;
    let yoe = y - era * 400;
    let doy = (153 * (m + if m > 2 { -3 } else { 9 }) + 2) / 5 + d - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146097 + doe - 719468
}

fn parse2(b: &[u8]) -> Option<i64> {
    if b.len() != 2 || !b[0].is_ascii_digit() || !b[1].is_ascii_digit() {
        return None;
    }
    Some((b[0] - b'0') as i64 * 10 + (b[1] - b'0') as i64)
}

fn parse4(b: &[u8]) -> Option<i64> {
    if b.len() != 4 {
        return None;
    }
    let mut v: i64 = 0;
    for &c in b {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v * 10 + (c - b'0') as i64;
    }
    Some(v)
}

fn main() {
    let path = env::args()
        .nth(1)
        .unwrap_or_else(|| "/tmp/opencode/ts.log".to_string());
    let file = match fs::File::open(&path) {
        Ok(f) => f,
        Err(e) => {
            eprintln!("cannot open {}: {}", path, e);
            exit(1);
        }
    };
    let reader = BufReader::new(file);
    let mut agg: [Agg; 120] = std::array::from_fn(|_| Agg::default());
    for line in reader.lines() {
        let line = match line {
            Ok(l) => l,
            Err(_) => continue,
        };
        let mut it = line.split(' ');
        let host = match it.next() {
            Some(v) => v,
            None => continue,
        };
        let tss = match it.next() {
            Some(v) => v,
            None => continue,
        };
        let vss = match it.next() {
            Some(v) => v,
            None => continue,
        };
        if it.next().is_some() {
            continue;
        }
        let hid: usize = match host.strip_prefix("web-").and_then(|s| s.parse().ok()) {
            Some(v) if v < 120 => v,
            _ => continue,
        };
        let tb = tss.as_bytes();
        if tb.len() != 20
            || tb[4] != b'-'
            || tb[7] != b'-'
            || tb[10] != b'T'
            || tb[13] != b':'
            || tb[16] != b':'
            || tb[19] != b'Z'
        {
            continue;
        }
        let (yy, mo, dy, hh, mm, ss) = match (
            parse4(&tb[0..4]),
            parse2(&tb[5..7]),
            parse2(&tb[8..10]),
            parse2(&tb[11..13]),
            parse2(&tb[14..16]),
            parse2(&tb[17..19]),
        ) {
            (Some(a), Some(b), Some(c), Some(d), Some(e), Some(f)) => (a, b, c, d, e, f),
            _ => continue,
        };
        if mo < 1 || mo > 12 || dy < 1 || dy > 31 {
            continue;
        }
        if vss.is_empty() || !vss.bytes().all(|b| b.is_ascii_digit()) {
            continue;
        }
        let val: i64 = vss.parse().unwrap();
        let epoch = days_from_civil(yy, mo, dy) * 86400 + hh * 3600 + mm * 60 + ss;
        let a = &mut agg[hid];
        if a.count == 0 {
            a.first = epoch;
            a.last = epoch;
        }
        a.count += 1;
        a.sum += val;
        if epoch < a.first {
            a.first = epoch;
        }
        if epoch > a.last {
            a.last = epoch;
        }
    }
    let mut out = String::new();
    for (id, a) in agg.iter().enumerate() {
        if a.count == 0 {
            continue;
        }
        out.push_str(&format!(
            "host=web-{:02} count={} sum={} span={}\n",
            id,
            a.count,
            a.sum,
            a.last - a.first
        ));
    }
    print!("{}", out);
    println!("sha256={}", sha256_hex(&out));
}
