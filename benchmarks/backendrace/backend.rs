// backend.rs -- the BackendRace service in Rust (std only, raw TcpListener).
// Same routes as backend.c. Usage: ./backend_rs <port>
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::thread;

fn send_reply(s: &mut TcpStream, ct: &str, body: &[u8], keep: bool) -> bool {
    let head = format!(
        "HTTP/1.1 200 OK\r\nContent-Type: {}\r\nContent-Length: {}\r\nConnection: {}\r\n\r\n",
        ct,
        body.len(),
        if keep { "keep-alive" } else { "close" }
    );
    s.write_all(head.as_bytes()).is_ok() && (body.is_empty() || s.write_all(body).is_ok())
}

struct Conn {
    stream: TcpStream,
    buf: [u8; 16384],
    pos: usize,
    len: usize,
}

impl Conn {
    fn fill(&mut self) -> bool {
        if self.pos > 0 {
            self.buf.copy_within(self.pos..self.len, 0);
            self.len -= self.pos;
            self.pos = 0;
        }
        if self.len >= self.buf.len() {
            return false;
        }
        match self.stream.read(&mut self.buf[self.len..]) {
            Ok(0) => false,
            Ok(n) => {
                self.len += n;
                true
            }
            Err(_) => false,
        }
    }
    fn line(&mut self, out: &mut Vec<u8>) -> bool {
        out.clear();
        loop {
            while self.pos < self.len {
                let ch = self.buf[self.pos];
                self.pos += 1;
                if ch == b'\n' {
                    if out.last() == Some(&b'\r') {
                        out.pop();
                    }
                    return true;
                }
                out.push(ch);
                if out.len() > 8192 {
                    return false;
                }
            }
            if !self.fill() {
                return false;
            }
        }
    }
}

fn worker(mut stream: TcpStream) {
    let _ = stream.set_nodelay(true);
    let mut c = Conn {
        stream,
        buf: [0; 16384],
        pos: 0,
        len: 0,
    };
    let mut line: Vec<u8> = Vec::new();
    let mut hline: Vec<u8> = Vec::new();
    'outer: loop {
        if !c.line(&mut line) {
            break;
        }
        let mut clen: usize = 0;
        let mut keep = true;
        loop {
            if !c.line(&mut hline) {
                break 'outer;
            }
            if hline.is_empty() {
                break;
            }
            let h = String::from_utf8_lossy(&hline).to_lowercase();
            if let Some(v) = h.strip_prefix("content-length:") {
                clen = v.trim().parse().unwrap_or(0);
            }
            if h.starts_with("connection:") && h.contains("close") {
                keep = false;
            }
        }
        let mut body: Vec<u8> = Vec::new();
        if clen > 0 {
            body.resize(clen, 0);
            let mut got = 0;
            while got < clen {
                if c.pos >= c.len && !c.fill() {
                    break 'outer;
                }
                let avail = c.len - c.pos;
                let want = clen - got;
                let take = avail.min(want);
                body[got..got + take].copy_from_slice(&c.buf[c.pos..c.pos + take]);
                c.pos += take;
                got += take;
            }
        }
        let text = String::from_utf8_lossy(&line).to_string();
        let mut parts = text.split_whitespace();
        let method = parts.next().unwrap_or("");
        let mut target = parts.next().unwrap_or("").to_string();
        if let Some(q) = target.find('?') {
            target.truncate(q);
        }
        let ok = if method == "GET" && target == "/health" {
            send_reply(&mut c.stream, "application/json", b"{\"status\":\"ok\"}", keep)
        } else if method == "GET" && target == "/fast" {
            send_reply(&mut c.stream, "text/plain", b"ok", keep)
        } else if method == "GET"
            && target.starts_with("/users/")
            && !target[7..].is_empty()
            && !target[7..].contains('/')
        {
            let id = &target[7..];
            let b = format!("{{\"id\":\"{}\",\"name\":\"user-{}\"}}", id, id);
            send_reply(&mut c.stream, "application/json", b.as_bytes(), keep)
        } else if method == "POST" && target == "/echo" {
            send_reply(&mut c.stream, "application/json", &body, keep)
        } else {
            send_reply(
                &mut c.stream,
                "application/json",
                b"{\"error\":\"not found\"}",
                keep,
            )
        };
        if !ok || !keep {
            break;
        }
    }
}

fn main() {
    let port: u16 = std::env::args()
        .nth(1)
        .and_then(|a| a.parse().ok())
        .unwrap_or(18081);
    let listener = TcpListener::bind(("0.0.0.0", port)).expect("bind");
    for stream in listener.incoming() {
        if let Ok(s) = stream {
            thread::spawn(move || worker(s));
        }
    }
}
