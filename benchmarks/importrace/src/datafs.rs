fn main() {
    let text = std::fs::read_to_string("/tmp/importrace_data.csv").unwrap();
    let (mut tot, mut usum, mut rows) = (0i64, 0i64, 0i64);
    for (i, line) in text.lines().enumerate() {
        if i == 0 { continue; }
        let p: Vec<&str> = line.split(',').collect();
        if p.len() < 3 { continue; }
        usum += p[1].trim().parse::<i64>().unwrap_or(0);
        tot += p[2].trim().parse::<i64>().unwrap_or(0);
        rows += 1;
    }
    let avg = if rows > 0 { usum as f64 / rows as f64 } else { 0.0 };
    println!("rows={} total={} avg2={:.2}", rows, tot, avg);
}
