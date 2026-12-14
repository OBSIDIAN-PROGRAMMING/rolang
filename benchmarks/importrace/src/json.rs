fn main(){
  let mut arr: Vec<i64> = Vec::new();
  for i in 0..200i64 { arr.push(i*7%1000); }
  let mut parts: Vec<String> = Vec::with_capacity(30000);
  for _ in 0..30000 {
    let mut s = String::with_capacity(1024);
    s.push('[');
    for (i,v) in arr.iter().enumerate() { if i>0 { s.push(','); } s.push_str(&v.to_string()); }
    s.push(']');
    parts.push(s);
  }
  let mut t: i64 = 0;
  for p in &parts { t += p.len() as i64; }
  // parse 4th integer of parts[123]
  let text = &parts[123];
  let mut v: i64 = 0; let mut seen = 0; let mut cur: i64 = -1;
  for c in text.chars() {
    if c.is_ascii_digit() { cur = if cur<0 { c as i64 - 48 } else { cur*10 + (c as i64 - 48) }; }
    else if cur >= 0 { seen += 1; if seen==4 { v=cur; break; } cur = -1; }
  }
  if seen < 4 && cur >= 0 { v = cur; }
  println!("t={} v={}", t, v);
}
