// calendar.go -- weekday aggregation in Go.
// bufio.Scanner + time.Parse("2006-01-02") + grid aggregation.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"
)

var names = [7]string{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"}

func main() {
	path := "/tmp/opencode/calendar.log"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	var agg [7][2]int64
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		line := sc.Text()
		parts := strings.Split(line, " ")
		if len(parts) != 2 {
			continue
		}
		tm, err := time.Parse("2006-01-02", parts[0])
		if err != nil {
			continue
		}
		val, err := strconv.ParseInt(parts[1], 10, 64)
		if err != nil {
			continue
		}
		w := int(tm.Weekday())
		agg[w][0]++
		agg[w][1] += val
	}
	var out strings.Builder
	for i := 0; i < 7; i++ {
		fmt.Fprintf(&out, "day=%s count=%d sum=%d\n", names[i], agg[i][0], agg[i][1])
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
