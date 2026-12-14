fn main(){
  let mut s: i64 = 0;
  let mut pin27: i64 = 0;
  for _ in 0..1000000 {
    pin27 = 1;
    s += pin27;
    let cpu: f64 = 52.25;
    s += cpu as i64;
  }
  println!("s={}", s);
}
