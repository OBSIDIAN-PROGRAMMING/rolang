fn work(x: i64) -> i64 { let mut s: i64=0; for i in 0..x { s += i%7; } s }
fn main(){
  let mut s: i64 = 0;
  std::thread::scope(|sc| {
    let mut hs = Vec::new();
    for _ in 0..8 { hs.push(sc.spawn(|| work(30000000))); }
    for h in hs { s += h.join().unwrap(); }
  });
  println!("s={}", s);
}
