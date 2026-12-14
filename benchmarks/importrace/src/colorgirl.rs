fn main(){
  let mut parts: Vec<String> = Vec::with_capacity(200000);
  for _ in 0..200000 { parts.push(format!("\x1b[31mred \x1b[44m on blue\x1b[0m and bright \x1b[93m")); }
  let mut t: i64 = 0;
  for p in &parts { t += p.len() as i64; }
  println!("t={}", t);
}
