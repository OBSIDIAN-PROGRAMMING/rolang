fn main(){
  let mut pins = [0i64;64];
  let mut analogv = [0i64;64];
  let mut s: i64 = 0;
  for _ in 0..2000000 {
    analogv[34]=3000;
    pins[2]=1;
    s+=analogv[34];
    pins[2]=0;
  }
  println!("s={}", s);
}
