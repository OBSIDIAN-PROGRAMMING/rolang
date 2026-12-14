fn main() {
    let mut total: i64 = 0;
    for i in 0..30_000_000i64 {
        let x = i % 1000;
        total += x * x;
    }
    println!("{}", total);
}
