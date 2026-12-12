// matmul.rs -- matrix multiplication in Rust.
// Two 500x500 wrapping-u64 matrices from an LCG, C = A x B in
// i-j-k order, prints the wrapping total plus the corners.
// Same output as the other versions.
fn main() {
    let n: usize = 500;
    let mut state: u64 = 88172645463325252;
    let mut next = move || {
        state = state
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (state / 8589934592) % 250
    };
    let mut a = vec![0u64; n * n];
    let mut b = vec![0u64; n * n];
    for v in a.iter_mut() {
        *v = next();
    }
    for v in b.iter_mut() {
        *v = next();
    }
    let mut c = vec![0u64; n * n];
    for i in 0..n {
        for j in 0..n {
            let mut s: u64 = 0;
            for k in 0..n {
                s = s.wrapping_add(a[i * n + k].wrapping_mul(b[k * n + j]));
            }
            c[i * n + j] = s;
        }
    }
    let mut sum: u64 = 0;
    for &v in &c {
        sum = sum.wrapping_add(v);
    }
    println!(
        "sum={} c00={} c01={} c10={} clast={}",
        sum,
        c[0],
        c[1],
        c[n],
        c[n * n - 1]
    );
}
