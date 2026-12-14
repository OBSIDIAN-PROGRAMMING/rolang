fn main(){
  let mut parts: Vec<String> = Vec::with_capacity(300000);
  for i in 0..300000i64 { parts.push(format!("{:08}|{:x}|{:.2}|{}", i, i, i as f64*0.5, i)); }
  let mut t: i64 = 0;
  for p in &parts { t += p.len() as i64; }
  println!("t={}", t);
}
