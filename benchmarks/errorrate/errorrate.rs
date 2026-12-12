// errorrate.rs -- combined-log error-rate analytics in Rust.
// lines() + hand quote/scan extraction + HashMap, own SHA-256.
// Same output as the other versions.
use std::collections::HashMap;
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
    total: i64,
    errors: i64,
    bytes: i64,
}

fn parse_num(b: &[u8]) -> Option<i64> {
    if b.is_empty() {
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
        .unwrap_or_else(|| "/tmp/opencode/combined.log".to_string());
    let file = match fs::File::open(&path) {
        Ok(f) => f,
        Err(e) => {
            eprintln!("cannot open {}: {}", path, e);
            exit(1);
        }
    };
    let reader = BufReader::new(file);
    let mut agg: HashMap<String, Agg> = HashMap::new();
    for line in reader.lines() {
        let line = match line {
            Ok(l) => l,
            Err(_) => continue,
        };
        let b = line.as_bytes();
        let q1 = match b.iter().position(|&c| c == b'"') {
            Some(v) => v,
            None => continue,
        };
        let sp1 = match b[q1 + 1..].iter().position(|&c| c == b' ') {
            Some(v) => q1 + 1 + v,
            None => continue,
        };
        let sp2 = match b[sp1 + 1..].iter().position(|&c| c == b' ') {
            Some(v) => sp1 + 1 + v,
            None => continue,
        };
        let q2 = match b[sp2 + 1..].iter().position(|&c| c == b'"') {
            Some(v) => sp2 + 1 + v,
            None => continue,
        };
        if sp2 <= sp1 + 1 || q2 + 2 >= b.len() {
            continue;
        }
        let mut pend = sp2;
        if let Some(qm) = b[sp1 + 1..sp2].iter().position(|&c| c == b'?') {
            pend = sp1 + 1 + qm;
        }
        let st_start = q2 + 2;
        let sp3 = match b[st_start..].iter().position(|&c| c == b' ') {
            Some(v) => st_start + v,
            None => continue,
        };
        let status = match parse_num(&b[st_start..sp3]) {
            Some(v) => v,
            None => continue,
        };
        let bend = b[sp3 + 1..]
            .iter()
            .position(|&c| c == b' ')
            .map(|v| sp3 + 1 + v)
            .filter(|&v| v < b.len())
            .unwrap_or(b.len());
        let byt = match parse_num(&b[sp3 + 1..bend]) {
            Some(v) => v,
            None => continue,
        };
        let ep = &line[sp1 + 1..pend];
        let a = agg.entry(ep.to_string()).or_default();
        a.total += 1;
        a.bytes += byt;
        if status >= 400 {
            a.errors += 1;
        }
    }
    let mut rows: Vec<(&String, &Agg)> = agg.iter().collect();
    rows.sort_by(|x, y| y.1.errors.cmp(&x.1.errors).then_with(|| x.0.cmp(y.0)));
    let mut out = String::new();
    for (k, a) in rows.iter().take(10) {
        out.push_str(&format!(
            "endpoint={} total={} errors={} bytes={}\n",
            k, a.total, a.errors, a.bytes
        ));
    }
    print!("{}", out);
    println!("sha256={}", sha256_hex(&out));
}
