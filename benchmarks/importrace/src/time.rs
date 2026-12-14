fn fmt_civil(mut secs: i64) -> String {
    let days = secs.div_euclid(86400);
    secs -= days*86400;
    let (h,m,s) = (secs/3600, (secs%3600)/60, secs%60);
    // civil from days (Howard Hinnant's algorithm)
    let z = days + 719468;
    let era = if z >= 0 { z } else { z - 146096 } / 146097;
    let doe = z - era*146097;
    let yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
    let y = yoe + era*400;
    let doy = doe - (365*yoe + yoe/4 - yoe/100);
    let mp = (5*doy + 2)/153;
    let d = doy - (153*mp+2)/5 + 1;
    let mo = if mp < 10 { mp+3 } else { mp-9 };
    let y = if mo <= 2 { y+1 } else { y };
    format!("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", y, mo, d, h, m, s)
}
fn main(){
  let mut parts: Vec<String> = Vec::with_capacity(800000);
  for _ in 0..800000 { parts.push(fmt_civil(1700000000)); }
  let mut t: i64 = 0;
  for p in &parts { t += p.len() as i64; }
  println!("t={}", t);
}
