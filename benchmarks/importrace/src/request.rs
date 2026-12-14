use std::io::{Read,Write};
fn main(){
  let port = std::env::args().nth(1).unwrap();
  let mut t: i64 = 0;
  let mut stream = std::net::TcpStream::connect(format!("127.0.0.1:{}", port)).unwrap();
  for _ in 0..6000 {
    let req = b"GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: keep-alive\r\n\r\n";
    stream.write_all(req).unwrap();
    // read headers until \r\n\r\n, then Content-Length body bytes
    let mut buf: Vec<u8> = Vec::new();
    let mut chunk = [0u8;8192];
    let mut header_end: Option<usize> = None;
    let mut clen: usize = 0;
    while header_end.is_none() {
      let n = stream.read(&mut chunk).unwrap();
      if n==0 { break; }
      buf.extend_from_slice(&chunk[..n]);
      if let Some(pos) = buf.windows(4).position(|w| w==b"\r\n\r\n") {
        header_end = Some(pos+4);
        let head = String::from_utf8_lossy(&buf[..pos]).to_lowercase();
        for line in head.lines() {
          if let Some(v) = line.strip_prefix("content-length:") { clen = v.trim().parse().unwrap(); }
        }
      }
    }
    let he = header_end.unwrap();
    let mut body = buf.len() - he;
    while body < clen {
      let n = stream.read(&mut chunk).unwrap();
      if n==0 { break; }
      body += n;
    }
    t += clen as i64;
  }
  println!("t={}", t);
}
