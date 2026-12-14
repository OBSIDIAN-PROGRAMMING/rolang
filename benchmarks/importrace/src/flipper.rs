fn main(){
  let mut s: i64 = 0;
  for i in 0..500000i64 {
    let f = 433920000 + (i % 1000);
    s += f % 100000;
    s += 1;
  }
  println!("s={}", s);
}
