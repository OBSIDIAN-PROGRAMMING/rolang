// matmul.go -- matrix multiplication in Go.
// Two 500x500 wrapping-uint64 matrices from an LCG, C = A x B in
// i-j-k order, prints the wrapping total plus the corners.
// Same output as the other versions.
package main

import "fmt"

func main() {
	const n = 500
	a := make([]uint64, n*n)
	b := make([]uint64, n*n)
	c := make([]uint64, n*n)
	state := uint64(88172645463325252)
	next := func() uint64 {
		state = state*6364136223846793005 + 1442695040888963407
		return (state / 8589934592) % 250
	}
	for i := range a {
		a[i] = next()
	}
	for i := range b {
		b[i] = next()
	}
	for i := 0; i < n; i++ {
		for j := 0; j < n; j++ {
			var s uint64
			for k := 0; k < n; k++ {
				s += a[i*n+k] * b[k*n+j]
			}
			c[i*n+j] = s
		}
	}
	var sum uint64
	for _, v := range c {
		sum += v
	}
	fmt.Printf("sum=%d c00=%d c01=%d c10=%d clast=%d\n", sum, c[0], c[1], c[n], c[n*n-1])
}
