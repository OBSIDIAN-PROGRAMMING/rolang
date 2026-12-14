use std::io::Read;
fn main(){
  let mut t: i64 = 0; let mut v: i64 = 0;
  for _ in 0..1000000 {
    let mut b = [0u8;16];
    let mut f = std::fs::File::open("/dev/urandom").unwrap();
    f.read_exact(&mut b).unwrap();
    b[6]=(b[6]&0x0f)|0x40; b[8]=(b[8]&0x3f)|0x80;
    let s = format!("{:02x}{:02x}{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
      b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8],b[9],b[10],b[11],b[12],b[13],b[14],b[15]);
    if s.as_bytes()[14]==b'4' { t+=1; }
    let c=s.as_bytes()[19]; if c==b'8'||c==b'9'||c==b'a'||c==b'b' { v+=1; }
    t += s.len() as i64;
  }
  println!("t={} v={}", t, v);
}
