use std::io::{Read,Write};
fn main(){
  let port = std::env::args().nth(1).unwrap();
  let ln = std::net::TcpListener::bind(format!("127.0.0.1:{}", port)).unwrap();
  let (mut c, _) = ln.accept().unwrap();
  let mut buf = [0u8;16384];
  loop {
    match c.read(&mut buf) {
      Ok(0) | Err(_) => break,
      Ok(n) => { if c.write_all(&buf[..n]).is_err() { break; } }
    }
  }
}
