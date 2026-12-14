fn main(){
  let mut n: i64 = 0;
  let mut s: i64 = 0;
  loop {
    let raw = 777 + (n % 251);
    s += raw;
    n += 1;
    if n >= 20000000 { break; }
  }
  println!("s={} n={}", s, n);
}
