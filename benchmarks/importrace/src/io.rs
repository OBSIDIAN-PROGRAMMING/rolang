fn main(){
  let path = std::env::args().nth(1).unwrap();
  let data = std::fs::read_to_string(&path).unwrap();
  let mut s: i64 = 0;
  for line in data.split('\n') {
    if line.is_empty() { continue; }
    let v: i64 = line.parse().unwrap_or(0);
    s += v;
  }
  println!("s={}", s);
}
