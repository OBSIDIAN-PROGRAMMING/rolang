package main

import "fmt"

func fib(n int64) int64 {
	if n < 2 {
		return n
	}
	return fib(n-1) + fib(n-2)
}

func main() {
	f := fib(34)

	W := int64(560)
	H := int64(560)
	MAX_ITER := int64(350)
	var total_iters uint64
	var escaped int64
	for py := int64(0); py < H; py++ {
		y := -1.5 + 3.0*float64(py)/559.0
		for px := int64(0); px < W; px++ {
			x := -2.0 + 3.0*float64(px)/559.0
			zx, zy := 0.0, 0.0
			var iter int64
			for iter < MAX_ITER && zx*zx+zy*zy <= 4.0 {
				nx := zx*zx - zy*zy + x
				zy = 2.0*zx*zy + y
				zx = nx
				iter++
			}
			total_iters += uint64(iter)
			if iter < MAX_ITER {
				escaped++
			}
		}
	}

	const NB = 240
	const STEPS = 54
	xs := make([]int64, NB)
	ys := make([]int64, NB)
	vxs := make([]int64, NB)
	vys := make([]int64, NB)
	axs := make([]int64, NB)
	ays := make([]int64, NB)
	seed := uint64(88172645463325252)
	for i := int64(0); i < NB; i++ {
		seed = seed*6364136223846793005 + 1442695040888963407
		xs[i] = int64((seed>>33)%200000) - 100000
		seed = seed*6364136223846793005 + 1442695040888963407
		ys[i] = int64((seed>>33)%200000) - 100000
	}
	const G = int64(1000000000)
	const SOFT = int64(1000000000)
	for step := int64(0); step < STEPS; step++ {
		for i := int64(0); i < NB; i++ {
			var ax, ay int64
			for j := int64(0); j < NB; j++ {
				if j == i {
					continue
				}
				dx := xs[j] - xs[i]
				dy := ys[j] - ys[i]
				d2 := dx*dx + dy*dy + SOFT
				ax += dx * G / d2
				ay += dy * G / d2
			}
			axs[i] = ax
			ays[i] = ay
		}
		for i := int64(0); i < NB; i++ {
			vxs[i] += axs[i]
			vys[i] += ays[i]
			xs[i] += vxs[i] / 1024
			ys[i] += vys[i] / 1024
		}
	}
	var total uint64
	for i := int64(0); i < NB; i++ {
		total += uint64(xs[i])*uint64(i+1) + uint64(ys[i])*uint64(131*i+7)
	}
	fmt.Printf("fib=%d mandel_iters=%d escaped=%d nbody=%d\n", f, total_iters, escaped, total)
}
