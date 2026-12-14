
#[link(name="z")]
extern "C" { fn compress2(dest:*mut u8, destlen:*mut u64, src:*const u8, srclen:u64, level:i32) -> i32;
             fn uncompress(dest:*mut u8, destlen:*mut u64, src:*const u8, srclen:u64) -> i32;
             fn compressBound(srclen:u64) -> u64; }
const B64: &[u8;64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
fn b64enc(inp:&[u8]) -> String {
  let mut out = String::with_capacity((inp.len()+2)/3*4);
  for ch in inp.chunks(3) {
    let b = [ch[0], *ch.get(1).unwrap_or(&0), *ch.get(2).unwrap_or(&0)];
    let v = ((b[0] as u32)<<16)|((b[1] as u32)<<8)|(b[2] as u32);
    out.push(B64[(v>>18) as usize & 63] as char);
    out.push(B64[(v>>12) as usize & 63] as char);
    out.push(if ch.len()>1 { B64[(v>>6) as usize & 63] as char } else { '=' });
    out.push(if ch.len()>2 { B64[v as usize & 63] as char } else { '=' });
  }
  out
}
fn b64val(c:u8) -> i32 {
  match c { b'A'..=b'Z'=>(c-b'A') as i32, b'a'..=b'z'=>(c-b'a'+26) as i32, b'0'..=b'9'=>(c-b'0'+52) as i32, b'+'=>62, b'/'=>63, _=>-1 }
}
fn b64dec(s:&str) -> Vec<u8> {
  let b = s.as_bytes(); let mut out = Vec::with_capacity(b.len()/4*3);
  for ch in b.chunks(4) {
    let a=b64val(ch[0]); let bb=b64val(ch[1]);
    let c=if ch[2]==b'=' {-1} else { b64val(ch[2]) };
    let d=if ch[3]==b'=' {-1} else { b64val(ch[3]) };
    let v=((a<<18)|(bb<<12)|((if c<0 {0} else {c})<<6)|(if d<0 {0} else {d})) as u32;
    out.push((v>>16) as u8); if c>=0 { out.push((v>>8) as u8); } if d>=0 { out.push(v as u8); }
  }
  out
}
fn main(){
  let mut msg: Vec<u8> = Vec::new();
  for _ in 0..200 { msg.extend_from_slice(b"hello hello hello, compressible world! "); }
  let cap = unsafe { compressBound(msg.len() as u64) };
  let mut packed = vec![0u8; cap as usize];
  let mut out = vec![0u8; msg.len()+64];
  let mut ok: i64 = 0; let mut t: i64 = 0;
  for _ in 0..8000 {
    let mut plen = cap;
    unsafe { compress2(packed.as_mut_ptr(), &mut plen, msg.as_ptr(), msg.len() as u64, 6); }
    let enc = b64enc(&packed[..plen as usize]);
    let raw = b64dec(&enc);
    let mut olen = (msg.len()+64) as u64;
    unsafe { uncompress(out.as_mut_ptr(), &mut olen, raw.as_ptr(), raw.len() as u64); }
    t += olen as i64;
    if olen as usize == msg.len() && out[..olen as usize] == msg[..] { ok+=1; }
  }
  println!("ok={} t={}", ok, t);
}
