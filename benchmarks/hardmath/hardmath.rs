fn fib(n: i64) -> i64 {
    if n < 2 {
        return n;
    }
    fib(n - 1) + fib(n - 2)
}

fn main() {
    let f = fib(34);

    let (w, h, max_iter): (i64, i64, i64) = (560, 560, 350);
    let mut total_iters: u64 = 0;
    let mut escaped: i64 = 0;
    for py in 0..h {
        let y = -1.5 + 3.0 * py as f64 / 559.0;
        for px in 0..w {
            let x = -2.0 + 3.0 * px as f64 / 559.0;
            let (mut zx, mut zy) = (0.0f64, 0.0f64);
            let mut iter: i64 = 0;
            while iter < max_iter && zx * zx + zy * zy <= 4.0 {
                let nx = zx * zx - zy * zy + x;
                zy = 2.0 * zx * zy + y;
                zx = nx;
                iter += 1;
            }
            total_iters += iter as u64;
            if iter < max_iter {
                escaped += 1;
            }
        }
    }

    const NB: usize = 240;
    const STEPS: i64 = 54;
    let mut xs = vec![0i64; NB];
    let mut ys = vec![0i64; NB];
    let mut vxs = vec![0i64; NB];
    let mut vys = vec![0i64; NB];
    let mut axs = vec![0i64; NB];
    let mut ays = vec![0i64; NB];
    let mut seed: u64 = 88172645463325252;
    for i in 0..NB {
        seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        xs[i] = ((seed >> 33) % 200000) as i64 - 100000;
        seed = seed.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        ys[i] = ((seed >> 33) % 200000) as i64 - 100000;
    }
    const G: i64 = 1000000000;
    const SOFT: i64 = 1000000000;
    for _step in 0..STEPS {
        for i in 0..NB {
            let (mut ax, mut ay): (i64, i64) = (0, 0);
            for j in 0..NB {
                if j == i {
                    continue;
                }
                let dx = xs[j] - xs[i];
                let dy = ys[j] - ys[i];
                let d2 = dx * dx + dy * dy + SOFT;
                ax += dx * G / d2;
                ay += dy * G / d2;
            }
            axs[i] = ax;
            ays[i] = ay;
        }
        for i in 0..NB {
            vxs[i] += axs[i];
            vys[i] += ays[i];
            xs[i] += vxs[i] / 1024;
            ys[i] += vys[i] / 1024;
        }
    }
    let mut total: u64 = 0;
    for i in 0..NB {
        total = total.wrapping_add((xs[i] as u64).wrapping_mul((i + 1) as u64))
            .wrapping_add((ys[i] as u64).wrapping_mul((131 * i + 7) as u64));
    }
    println!(
        "fib={} mandel_iters={} escaped={} nbody={}",
        f, total_iters, escaped, total
    );
}
