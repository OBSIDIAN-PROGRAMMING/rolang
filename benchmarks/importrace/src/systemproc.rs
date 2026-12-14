fn main(){
  let mut t: i64 = 0;
  for i in 0..600000i64 {
    let joined = format!("/tmp/a/b/file{}.txt", i);
    let slash = joined.rfind('/').unwrap();
    t += (joined.len() + slash + (joined.len()-slash-1)) as i64;
  }
  println!("t={}", t);
}
