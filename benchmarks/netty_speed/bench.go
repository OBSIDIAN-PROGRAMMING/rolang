package main

import "fmt"

func main() {
	var total int64
	for i := int64(0); i < 30000000; i++ {
		x := i % 1000
		total += x * x
	}
	fmt.Println(total)
}
